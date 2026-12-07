#if defined(__linux__)
#include "pulseaudio.hpp"
#include "../app_name.hpp"
#include "forward.hpp"
#include <algorithm>
#include <cctype>
#include <core/global/globals.hpp>
#include <cstring>
#include <exception>
#include <fancy.hpp>
#include <vector>

namespace Soundux::Objects
{
    static std::vector<std::string> appIdentifiers(pa_proplist *proplist)
    {
        std::vector<std::string> identifiers;
        for (const auto *property :
             {"application.id", "application.desktop", "application.icon_name", "flatpak.app.id"})
        {
            if (auto *identifier = PulseApi::proplist_gets(proplist, property); identifier)
            {
                identifiers.emplace_back(identifier);
            }
        }

        return identifiers;
    }

    bool PulseAudio::setup()
    {
        if (!PulseApi::setup())
        {
            return false;
        }

        std::lock_guard lock(operationMutex);
        mainloop = PulseApi::mainloop_new();
        if (!mainloop)
        {
            return false;
        }
        mainloopApi = PulseApi::mainloop_get_api(mainloop);
        context = PulseApi::context_new(mainloopApi, "soundux");
        if (!context)
        {
            PulseApi::mainloop_free(mainloop);
            mainloop = nullptr;
            mainloopApi = nullptr;
            return false;
        }

        auto data = std::make_pair(false, false);
        PulseApi::context_set_state_callback(
            context,
            [](pa_context *ctx, void *userData) {
                auto state = PulseApi::context_get_state(ctx);
                auto *dataPtr = reinterpret_cast<std::pair<bool, bool> *>(userData);

                if (!dataPtr)
                {
                    return;
                }

                if (state == PA_CONTEXT_FAILED || state == PA_CONTEXT_TERMINATED)
                {
                    Fancy::fancy.logTime().failure() << "Failed to connect to pulseaudio" << std::endl;
                    dataPtr->first = true;
                    dataPtr->second = false;
                }
                else if (state == PA_CONTEXT_READY)
                {
                    Fancy::fancy.logTime().message() << "PulseAudio is ready!" << std::endl;
                    dataPtr->first = true;
                    dataPtr->second = true;
                }
            },
            &data);

        if (PulseApi::context_connect(context, nullptr, pa_context_flags::PA_CONTEXT_NOFLAGS, nullptr) < 0)
        {
            PulseApi::context_set_state_callback(context, nullptr, nullptr);
            return false;
        }

        while (!data.first)
        {
            PulseApi::mainloop_iterate(mainloop, true, nullptr);
        }
        PulseApi::context_set_state_callback(context, nullptr, nullptr);

        if (!data.second)
        {
            return false;
        }

        unloadLeftOvers();
        fetchDefaultSource();

        return !(defaultSource.empty() || serverName.empty() || isRunningPipeWire());
    }
    bool PulseAudio::loadModules()
    {
        auto playbackApps = getPlaybackApps();
        auto recordingApps = getRecordingApps();

        await(PulseApi::context_load_module(
            context, "module-null-sink",
            "sink_name=soundux_sink rate=44100 sink_properties=device.description=soundux_sink",
            []([[maybe_unused]] pa_context *m, std::uint32_t id, void *userData) {
                if (static_cast<int>(id) < 0)
                {
                    Fancy::fancy.logTime().failure() << "Failed to load null sink" << std::endl;
                }
                else
                {
                    *reinterpret_cast<std::optional<std::uint32_t> *>(userData) = id;
                }
            },
            &nullSink));

        await(PulseApi::context_load_module(
            context, "module-loopback",
            ("rate=44100 source=" + defaultSource + " sink=soundux_sink sink_dont_move=true source_dont_move=true")
                .c_str(),
            []([[maybe_unused]] pa_context *m, std::uint32_t id, void *userData) {
                if (static_cast<int>(id) < 0)
                {
                    Fancy::fancy.logTime().failure() << "Failed to load loopback" << std::endl;
                }
                else
                {
                    *reinterpret_cast<std::optional<std::uint32_t> *>(userData) = id;
                }
            },
            &loopBack));

        await(PulseApi::context_load_module(
            context, "module-null-sink",
            "sink_name=soundux_sink_passthrough rate=44100 sink_properties=device.description=soundux_sink_passthrough",
            []([[maybe_unused]] pa_context *m, std::uint32_t id, void *userData) {
                if (static_cast<int>(id) < 0)
                {
                    Fancy::fancy.logTime().failure() << "Failed to load passthrough null sink" << std::endl;
                }
                else
                {
                    *reinterpret_cast<std::optional<std::uint32_t> *>(userData) = id;
                }
            },
            &passthrough));

        await(PulseApi::context_load_module(
            context, "module-loopback",
            "source=soundux_sink_passthrough.monitor sink=soundux_sink source_dont_move=true",
            []([[maybe_unused]] pa_context *m, std::uint32_t id, void *userData) {
                if (static_cast<int>(id) < 0)
                {
                    Fancy::fancy.logTime().failure() << "Failed to load passthrough sink" << std::endl;
                }
                else
                {
                    *reinterpret_cast<std::optional<std::uint32_t> *>(userData) = id;
                }
            },
            &passthroughSink));

        await(PulseApi::context_load_module(
            context, "module-loopback", "source=soundux_sink_passthrough.monitor source_dont_move=true",
            []([[maybe_unused]] pa_context *m, std::uint32_t id, void *userData) {
                if (static_cast<int>(id) < 0)
                {
                    Fancy::fancy.logTime().failure() << "Failed to load passthrough loopback" << std::endl;
                }
                else
                {
                    *reinterpret_cast<std::optional<std::uint32_t> *>(userData) = id;
                }
            },
            &passthroughLoopBack));

        fetchLoopBackSinkId();

        if (!nullSink || !loopBack || !loopBackSink || !passthrough || !passthroughSink || !passthroughLoopBack)
        {
            unloadLeftOvers();
            return false;
        }

        fixPlaybackApps(playbackApps);
        fixRecordingApps(recordingApps);

        return true;
    }
    void PulseAudio::destroy()
    {
        std::lock_guard lock(operationMutex);
        if (context && mainloop)
        {
            revertDefault();
            stopSoundInput();
            stopAllPassthrough();

            if (nullSink)
                await(PulseApi::context_unload_module(context, *nullSink, nullptr, nullptr));
            if (loopBack)
                await(PulseApi::context_unload_module(context, *loopBack, nullptr, nullptr));

            if (passthrough)
                await(PulseApi::context_unload_module(context, *passthrough, nullptr, nullptr));
            if (passthroughSink)
                await(PulseApi::context_unload_module(context, *passthroughSink, nullptr, nullptr));
            if (passthroughLoopBack)
                await(PulseApi::context_unload_module(context, *passthroughLoopBack, nullptr, nullptr));

            nullSink = std::nullopt;
            loopBack = std::nullopt;
            loopBackSink = std::nullopt;
            passthrough = std::nullopt;
            passthroughSink = std::nullopt;
            passthroughLoopBack = std::nullopt;

            PulseApi::context_set_state_callback(context, nullptr, nullptr);
            PulseApi::context_disconnect(context);
            PulseApi::context_unref(context);
            context = nullptr;
        }

        if (mainloop)
        {
            PulseApi::mainloop_free(mainloop);
            mainloop = nullptr;
            mainloopApi = nullptr;
        }
    }
    void PulseAudio::await(pa_operation *operation)
    {
        std::lock_guard lock(operationMutex);
        if (!operation)
        {
            return;
        }
        while (PulseApi::operation_get_state(operation) == PA_OPERATION_RUNNING)
        {
            PulseApi::mainloop_iterate(mainloop, true, nullptr);
        }
        PulseApi::operation_unref(operation);
    }
    void PulseAudio::fetchDefaultSource()
    {
        await(PulseApi::context_get_server_info(
            context,
            []([[maybe_unused]] pa_context *context, const pa_server_info *info, void *userData) {
                if (info)
                {
                    auto *thiz = reinterpret_cast<PulseAudio *>(userData);
                    thiz->defaultSource = info->default_source_name ? info->default_source_name : "";
                    thiz->serverName = info->server_name ? info->server_name : "";
                }
            },
            this));
    }
    void PulseAudio::fetchLoopBackSinkId()
    {
        loopBackSink = std::nullopt;
        auto data = std::make_pair(&loopBackSink, loopBack);

        await(PulseApi::context_get_sink_input_info_list(
            context,
            []([[maybe_unused]] pa_context *ctx, const pa_sink_input_info *info, [[maybe_unused]] int eol,
               void *userData) {
                auto pair = *reinterpret_cast<decltype(data) *>(userData);
                if (info && info->owner_module && pair.second && info->owner_module == *pair.second)
                {
                    *pair.first = info->index;
                }
            },
            &data));
    }
    void PulseAudio::unloadLeftOvers()
    {
        await(PulseApi::context_get_module_info_list(
            context,
            []([[maybe_unused]] pa_context *ctx, const pa_module_info *info, [[maybe_unused]] int eol, void *userData) {
                if (info && info->argument)
                {
                    if (std::string(info->argument).find("soundux") != std::string::npos)
                    {
                        auto *thiz = reinterpret_cast<PulseAudio *>(userData);
                        if (auto *op = PulseApi::context_unload_module(thiz->context, info->index, nullptr, nullptr))
                        {
                            PulseApi::operation_unref(op);
                        }
                        Fancy::fancy.logTime().success() << "Unloaded left over module " << info->index << std::endl;
                    }
                }
            },
            this));
    }
    std::vector<std::shared_ptr<PlaybackApp>> PulseAudio::getPlaybackApps()
    {
        std::lock_guard lock(operationMutex);
        std::vector<std::shared_ptr<PlaybackApp>> rtn;
        await(PulseApi::context_get_sink_input_info_list(
            context,
            []([[maybe_unused]] pa_context *ctx, const pa_sink_input_info *info, [[maybe_unused]] int eol,
               void *userData) {
                if (info && info->driver && std::strcmp(info->driver, "protocol-native.c") == 0)
                {
                    PulsePlaybackApp app;

                    app.id = info->index;
                    app.sink = info->sink;
                    auto *binary = PulseApi::proplist_gets(info->proplist, "application.process.binary");
                    auto *pidProp = PulseApi::proplist_gets(info->proplist, "application.process.id");
                    app.pid = 0;
                    if (pidProp)
                    {
                        try
                        {
                            app.pid = std::stoi(pidProp);
                        }
                        catch (const std::exception &)
                        {
                        }
                    }
                    auto identifiers = appIdentifiers(info->proplist);
                    auto *appNameProp = PulseApi::proplist_gets(info->proplist, "application.name");
                    auto *mediaNameProp = PulseApi::proplist_gets(info->proplist, "media.name");
                    app.name = LinuxAudioAppName::formatDisplayName(
                        app.pid, appNameProp ? appNameProp : "", binary ? binary : "",
                        mediaNameProp ? mediaNameProp : "", identifiers);
                    app.application = LinuxAudioAppName::identity(app.pid, binary ? binary : "", identifiers)
                                          .value_or(binary ? binary : app.name);
                    reinterpret_cast<decltype(rtn) *>(userData)->emplace_back(std::make_shared<PulsePlaybackApp>(app));
                }
            },
            &rtn));

        return rtn;
    }
    std::vector<std::shared_ptr<RecordingApp>> PulseAudio::getRecordingApps()
    {
        std::lock_guard lock(operationMutex);
        std::vector<std::shared_ptr<RecordingApp>> rtn;
        await(PulseApi::context_get_source_output_info_list(
            context,
            []([[maybe_unused]] pa_context *ctx, const pa_source_output_info *info, [[maybe_unused]] int eol,
               void *userData) {
                if (info && info->driver && std::strcmp(info->driver, "protocol-native.c") == 0)
                {
                    if (info->resample_method && std::strcmp(info->resample_method, "peaks") == 0)
                    {
                        return;
                    }

                    PulseRecordingApp app;

                    app.id = info->index;
                    app.source = info->source;
                    auto *binary = PulseApi::proplist_gets(info->proplist, "application.process.binary");
                    auto *pidProp = PulseApi::proplist_gets(info->proplist, "application.process.id");
                    app.pid = 0;
                    if (pidProp)
                    {
                        try
                        {
                            app.pid = std::stoi(pidProp);
                        }
                        catch (const std::exception &)
                        {
                        }
                    }
                    auto identifiers = appIdentifiers(info->proplist);
                    auto *appNameProp = PulseApi::proplist_gets(info->proplist, "application.name");
                    auto *mediaNameProp = PulseApi::proplist_gets(info->proplist, "media.name");
                    app.name = LinuxAudioAppName::formatDisplayName(
                        app.pid, appNameProp ? appNameProp : "", binary ? binary : "",
                        mediaNameProp ? mediaNameProp : "", identifiers);
                    app.application = LinuxAudioAppName::identity(app.pid, binary ? binary : "", identifiers)
                                          .value_or(binary ? binary : app.name);
                    reinterpret_cast<decltype(rtn) *>(userData)->emplace_back(std::make_shared<PulseRecordingApp>(app));
                }
            },
            &rtn));

        return rtn;
    }
    bool PulseAudio::useAsDefault()
    {
        std::lock_guard lock(operationMutex);
        if (!defaultSource.empty())
        {
            if (loopBack)
            {
                await(PulseApi::context_unload_module(context, *loopBack, nullptr, nullptr));
            }

            await(PulseApi::context_load_module(
                context, "module-loopback", ("rate=44100 source=" + defaultSource + " sink=soundux_sink").c_str(),
                []([[maybe_unused]] pa_context *m, std::uint32_t id, void *userData) {
                    if (id == PA_INVALID_INDEX)
                    {
                        Fancy::fancy.logTime().failure() << "Failed to load loopback" << std::endl;
                        *reinterpret_cast<std::optional<std::uint32_t> *>(userData) = std::nullopt;
                    }
                    else
                    {
                        *reinterpret_cast<std::optional<std::uint32_t> *>(userData) = id;
                    }
                },
                &loopBack));

            if (!loopBack)
            {
                return false;
            }
            fetchLoopBackSinkId();

            bool success = false;
            await(PulseApi::context_set_default_source(
                context, "soundux_sink.monitor",
                []([[maybe_unused]] pa_context *ctx, int success, void *userData) {
                    *reinterpret_cast<bool *>(userData) = success;
                },
                &success));

            if (!success)
            {
                Fancy::fancy.logTime().failure() << "Failed to set default source to soundux" << std::endl;
                return false;
            }
            return true;
        }

        Fancy::fancy.logTime().failure() << "Could not set default source because original default source is unknown"
                                         << std::endl;
        return false;
    }
    bool PulseAudio::revertDefault()
    {
        std::lock_guard lock(operationMutex);
        if (!defaultSource.empty() && loopBack)
        {
            await(PulseApi::context_unload_module(context, *loopBack, nullptr, nullptr));

            auto result = std::make_pair(&loopBack, false);

            await(PulseApi::context_load_module(
                context, "module-loopback",
                ("rate=44100 source=" + defaultSource + " sink=soundux_sink sink_dont_move=true source_dont_move=true")
                    .c_str(),
                []([[maybe_unused]] pa_context *m, std::uint32_t id, void *userData) {
                    auto *pair = reinterpret_cast<decltype(result) *>(userData);
                    if (id == PA_INVALID_INDEX)
                    {
                        *(pair->first) = std::nullopt;
                        pair->second = false;
                    }
                    else
                    {
                        *(pair->first) = id;
                        pair->second = true;
                    }
                },
                &result));

            if (!result.second)
            {
                Fancy::fancy.logTime().failure() << "Failed to load loopback" << std::endl;
                return false;
            }
            fetchLoopBackSinkId();

            bool success = false;
            await(PulseApi::context_set_default_source(
                context, defaultSource.c_str(),
                []([[maybe_unused]] pa_context *ctx, int success, void *userData) {
                    *reinterpret_cast<bool *>(userData) = success;
                },
                &success));

            if (!success)
            {
                Fancy::fancy.logTime().failure() << "Failed to reset default device" << std::endl;
                return false;
            }
        }

        return true;
    }
    bool PulseAudio::passthroughFrom(std::shared_ptr<PlaybackApp> app)
    {
        std::lock_guard lock(operationMutex);
        if (!app)
        {
            Fancy::fancy.logTime().warning() << "Tried to passthrough to non existant app" << std::endl;
            return false;
        }

        auto targetPulseApp = std::dynamic_pointer_cast<PulsePlaybackApp>(app);
        if (!targetPulseApp)
        {
            Fancy::fancy.logTime().warning() << "Supplied app was not a PulsePlaybackApp" << std::endl;
            return false;
        }

        if (movedPassthroughApplications.count(app->application))
        {
            Fancy::fancy.logTime().message()
                << "Ignoring sound passthrough request because requested app is already moved" << std::endl;
            return true;
        }

        for (const auto &playbackApp : getPlaybackApps())
        {
            auto pulsePlayback = std::dynamic_pointer_cast<PulsePlaybackApp>(playbackApp);
            if (!pulsePlayback)
            {
                continue;
            }

            if (playbackApp->application == app->application)
            {
                bool success = true;

                await(PulseApi::context_move_sink_input_by_name(
                    context, pulsePlayback->id, "soundux_sink_passthrough",
                    []([[maybe_unused]] pa_context *ctx, int success, void *userData) {
                        if (!success)
                        {
                            *reinterpret_cast<bool *>(userData) = false;
                        }
                    },
                    &success));

                if (!success)
                {
                    Fancy::fancy.logTime().warning()
                        << "Failed top move " << pulsePlayback->id << " to passthrough" << std::endl;
                    return false;
                }
            }
        }

        movedPassthroughApplications.emplace(app->application, targetPulseApp->sink);
        return true;
    }
    bool PulseAudio::stopAllPassthrough()
    {
        std::lock_guard lock(operationMutex);
        bool success = true;
        for (const auto &[movedAppBinary, originalSource] : movedPassthroughApplications)
        {
            for (const auto &app : getPlaybackApps())
            {
                auto pulseApp = std::dynamic_pointer_cast<PulsePlaybackApp>(app);
                if (!pulseApp)
                {
                    continue;
                }

                if (app->application == movedAppBinary)
                {
                    await(PulseApi::context_move_sink_input_by_index(
                        context, pulseApp->id, originalSource,
                        []([[maybe_unused]] pa_context *ctx, int success, void *userData) {
                            if (!success)
                            {
                                *reinterpret_cast<bool *>(userData) = false;
                            }
                        },
                        &success));
                }
            }
        }
        movedPassthroughApplications.clear();

        if (!success)
        {
            Fancy::fancy.logTime().warning() << "Failed to move back one or more applications" << std::endl;
        }

        return success;
    }
    bool PulseAudio::stopPassthrough(const std::string &app)
    {
        std::lock_guard lock(operationMutex);
        if (movedPassthroughApplications.find(app) != movedPassthroughApplications.end())
        {
            bool success = true;
            auto originalSource = movedPassthroughApplications.at(app);
            for (const auto &playbackApp : getPlaybackApps())
            {
                auto pulseApp = std::dynamic_pointer_cast<PulsePlaybackApp>(playbackApp);
                if (!pulseApp)
                {
                    continue;
                }

                if (playbackApp->application == app)
                {
                    await(PulseApi::context_move_sink_input_by_index(
                        context, pulseApp->id, originalSource,
                        []([[maybe_unused]] pa_context *ctx, int success, void *userData) {
                            if (!success)
                            {
                                *reinterpret_cast<bool *>(userData) = false;
                            }
                        },
                        &success));
                }
            }

            movedPassthroughApplications.erase(app);
            if (!success)
            {
                Fancy::fancy.logTime().warning() << "Failed to move back passthrough for " << app << std::endl;
            }
            return success;
        }

        Fancy::fancy.logTime().warning() << "Could not find moved application " << app << std::endl;
        return false;
    }
    bool PulseAudio::inputSoundTo(std::shared_ptr<RecordingApp> app)
    {
        std::lock_guard lock(operationMutex);
        if (!app)
        {
            Fancy::fancy.logTime().warning() << "Tried to input sound to non existant app" << std::endl;
            return false;
        }

        auto targetPulseRec = std::dynamic_pointer_cast<PulseRecordingApp>(app);
        if (!targetPulseRec)
        {
            Fancy::fancy.logTime().warning() << "Supplied app was not a PulseRecordingApp" << std::endl;
            return false;
        }

        if (movedApplications.find(app->application) != movedApplications.end())
        {
            return true;
        }

        for (const auto &recordingApp : getRecordingApps())
        {
            auto pulseApp = std::dynamic_pointer_cast<PulseRecordingApp>(recordingApp);
            if (!pulseApp)
            {
                continue;
            }

            if (pulseApp->application == app->application)
            {
                bool success = true;
                await(PulseApi::context_move_source_output_by_name(
                    context, pulseApp->id, "soundux_sink.monitor",
                    []([[maybe_unused]] pa_context *ctx, int success, void *userData) {
                        if (!success)
                        {
                            *reinterpret_cast<bool *>(userData) = false;
                        }
                    },
                    &success));

                if (!success)
                {
                    Fancy::fancy.logTime().warning() << "Failed to move " + pulseApp->application << "(" << pulseApp->id
                                                     << ") to soundux sink" << std::endl;
                }
            }
        }

        movedApplications.emplace(app->application, targetPulseRec->source);
        return true;
    }
    bool PulseAudio::stopSoundInput()
    {
        std::lock_guard lock(operationMutex);
        bool success = true;

        for (const auto &[movedAppBinary, originalSink] : movedApplications)
        {
            for (const auto &recordingApp : getRecordingApps())
            {
                auto pulseApp = std::dynamic_pointer_cast<PulseRecordingApp>(recordingApp);
                if (!pulseApp)
                {
                    continue;
                }
                if (pulseApp->application == movedAppBinary)
                {
                    await(PulseApi::context_move_source_output_by_index(
                        context, pulseApp->id, originalSink,
                        []([[maybe_unused]] pa_context *ctx, int success, void *userData) {
                            if (!success)
                            {
                                *reinterpret_cast<bool *>(userData) = false;
                            }
                        },
                        &success));

                    if (!success)
                    {
                        Fancy::fancy.logTime().warning() << "Failed to move " << pulseApp->name << "(" << pulseApp->id
                                                         << ") back to original source" << std::endl;
                        success = false;
                    }
                }
            }
        }
        movedApplications.clear();

        return success;
    }
    std::shared_ptr<PlaybackApp> PulseAudio::getPlaybackApp(const std::string &application)
    {
        for (auto app : getPlaybackApps())
        {
            if (app->application == application)
            {
                return app;
            }
        }

        return nullptr;
    }
    std::shared_ptr<RecordingApp> PulseAudio::getRecordingApp(const std::string &application)
    {
        for (auto app : getRecordingApps())
        {
            if (app->application == application)
            {
                return app;
            }
        }

        return nullptr;
    }

    void PulseAudio::fixPlaybackApps(const std::vector<std::shared_ptr<PlaybackApp>> &originalPlayback)
    {
        for (const auto &playbackApp : getPlaybackApps())
        {
            auto pulsePlaybackApp = std::dynamic_pointer_cast<PulsePlaybackApp>(playbackApp);
            if (!pulsePlaybackApp)
            {
                continue;
            }
            auto originalPlaybackApp =
                std::find_if(originalPlayback.begin(), originalPlayback.end(), [&pulsePlaybackApp](const auto &o) {
                    auto orig = std::dynamic_pointer_cast<PulsePlaybackApp>(o);
                    return orig && pulsePlaybackApp->id == orig->id;
                });

            if (originalPlaybackApp != originalPlayback.end())
            {
                auto *pulseOriginal = dynamic_cast<PulsePlaybackApp *>(originalPlaybackApp->get());
                if (pulseOriginal && pulseOriginal->sink != pulsePlaybackApp->sink)
                {
                    await(PulseApi::context_move_sink_input_by_index(context, pulsePlaybackApp->id, pulseOriginal->sink,
                                                                     nullptr, nullptr));
                    Fancy::fancy.logTime().success()
                        << "Recovered " << pulsePlaybackApp->id << " from soundux passthrough" << std::endl;
                }
            }
        }
    }
    void PulseAudio::fixRecordingApps(const std::vector<std::shared_ptr<RecordingApp>> &originalRecording)
    {
        for (const auto &recordingApp : getRecordingApps())
        {
            auto pulseRecordingApp = std::dynamic_pointer_cast<PulseRecordingApp>(recordingApp);
            if (!pulseRecordingApp)
            {
                continue;
            }
            auto originalRecordingApp =
                std::find_if(originalRecording.begin(), originalRecording.end(), [&pulseRecordingApp](const auto &o) {
                    auto orig = std::dynamic_pointer_cast<PulseRecordingApp>(o);
                    return orig && pulseRecordingApp->id == orig->id;
                });

            if (originalRecordingApp != originalRecording.end())
            {
                auto *pulseOriginal = dynamic_cast<PulseRecordingApp *>(originalRecordingApp->get());
                if (pulseOriginal && pulseOriginal->source != pulseRecordingApp->source)
                {
                    await(PulseApi::context_move_source_output_by_index(context, pulseRecordingApp->id,
                                                                        pulseOriginal->source, nullptr, nullptr));
                    Fancy::fancy.logTime().success()
                        << "Recovered " << pulseRecordingApp->id << " from soundux sink" << std::endl;
                }
            }
        }
    }
    bool PulseAudio::muteInput(bool state)
    {
        std::lock_guard lock(operationMutex);
        if (!loopBackSink || !context)
        {
            return false;
        }
        bool success = false;

        await(PulseApi::context_set_sink_input_mute(
            context, *loopBackSink, state,
            +[]([[maybe_unused]] pa_context *ctx, int success, void *userData) {
                *reinterpret_cast<bool *>(userData) = success;
            },
            &success));

        if (!success)
        {
            Fancy::fancy.logTime().failure() << "Failed to mute loopback sink" << std::endl;
        }

        return success;
    }

    bool PulseAudio::switchOnConnectPresent()
    {
        std::lock_guard lock(operationMutex);
        bool isPresent = false;
        await(PulseApi::context_get_module_info_list(
            context,
            []([[maybe_unused]] pa_context *ctx, const pa_module_info *info, [[maybe_unused]] int eol, void *userData) {
                if (info && info->name)
                {
                    if (std::string(info->name).find("switch-on-connect") != std::string::npos)
                    {
                        *reinterpret_cast<bool *>(userData) = true;
                        Fancy::fancy.logTime().warning() << "Switch on connect found: " << info->index << std::endl;
                    }
                }
            },
            &isPresent));

        if (isPresent)
        {
            if (Globals::gGui)
            {
                Globals::gGui->onSwitchOnConnectDetected(true);
            }
        }

        return isPresent;
    }

    void PulseAudio::unloadSwitchOnConnect()
    {
        std::lock_guard lock(operationMutex);
        await(PulseApi::context_get_module_info_list(
            context,
            []([[maybe_unused]] pa_context *ctx, const pa_module_info *info, [[maybe_unused]] int eol,
               [[maybe_unused]] void *userData) {
                if (info && info->name)
                {
                    if (std::string(info->name).find("switch-on-connect") != std::string::npos)
                    {
                        Fancy::fancy.logTime().message() << "Unloading: " << info->index << std::endl;
                        if (auto *op = PulseApi::context_unload_module(ctx, info->index, nullptr, nullptr))
                        {
                            PulseApi::operation_unref(op);
                        }

                        if (Globals::gGui)
                        {
                            Globals::gGui->onSwitchOnConnectDetected(false);
                        }
                    }
                }
            },
            nullptr));
    }
    bool PulseAudio::isRunningPipeWire()
    {
        //* The stuff we do here does is broken on pipewire-pulse, use the native backend instead.
        if (serverName.find("PipeWire") != std::string::npos)
        {
            Fancy::fancy.logTime().message()
                << "Detected PipeWire-Pulse, please use the native pipewire backend" << std::endl;
            return true;
        }

        return false;
    }

    std::set<std::string> PulseAudio::currentlyInputApps()
    {
        std::lock_guard lock(operationMutex);
        std::set<std::string> rtn;
        for (const auto &[app, original] : movedApplications)
        {
            rtn.emplace(app);
        }

        return rtn;
    }
    std::set<std::string> PulseAudio::currentlyPassedThrough()
    {
        std::lock_guard lock(operationMutex);
        std::set<std::string> rtn;
        for (const auto &[app, original] : movedPassthroughApplications)
        {
            rtn.emplace(app);
        }

        return rtn;
    }
} // namespace Soundux::Objects
#endif
