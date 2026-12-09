#if defined(__linux__)
#include "pipewire.hpp"
#include "pipewire_helpers.hpp"
#include "../app_name.hpp"
#include "forward.hpp"
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <fancy.hpp>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>

namespace Soundux::Objects
{
    using namespace PipeWireHelpers;

    bool PipeWire::deleteLink(std::uint32_t id)
    {
        if (registry)
        {
            pw_registry_destroy(registry, id); // NOLINT
        }
        if (auto it = linkProxies.find(id); it != linkProxies.end())
        {
            if (it->second)
            {
                PipeWireApi::proxy_destroy(it->second);
            }
            linkProxies.erase(it);
        }
        sync();

        return true;
    }

    std::optional<int> PipeWire::linkPorts(std::uint32_t in, std::uint32_t out)
    {
        if (!core || disconnected)
        {
            return std::nullopt;
        }
        pw_properties *props = PipeWireApi::properties_new(nullptr, nullptr);

        PipeWireApi::properties_set(props, PW_KEY_APP_NAME, "soundux");
        PipeWireApi::properties_setf(props, PW_KEY_LINK_INPUT_PORT, "%u", in);
        PipeWireApi::properties_setf(props, PW_KEY_LINK_OUTPUT_PORT, "%u", out);

        auto *proxy = reinterpret_cast<pw_proxy *>(
            pw_core_create_object(core, "link-factory", PW_TYPE_INTERFACE_Link, PW_VERSION_LINK, &props->dict, 0));

        if (!proxy)
        {
            Fancy::fancy.logTime().warning() << "Failed to create link from " << in << " to " << out << std::endl;
            PipeWireApi::properties_free(props);
            return std::nullopt;
        }

        spa_hook listener{};
        std::optional<std::uint32_t> result;

        pw_proxy_events linkEvent = {};
        linkEvent.version = PW_VERSION_PROXY_EVENTS;
        linkEvent.bound = [](void *data, std::uint32_t id) {
            *reinterpret_cast<std::optional<std::uint32_t> *>(data) = id;
        };
        linkEvent.error = [](void *data, [[maybe_unused]] int a, [[maybe_unused]] int b, const char *message) {
            Fancy::fancy.logTime().warning()
                << "Failed to create link: " << (message ? message : "unknown") << std::endl;
            *reinterpret_cast<std::optional<std::uint32_t> *>(data) = std::nullopt;
        };

        PipeWireApi::proxy_add_listener(proxy, &listener, &linkEvent, &result);
        sync();

        spa_hook_remove(&listener);
        PipeWireApi::properties_free(props);

        if (result)
        {
            linkProxies[*result] = proxy;
        }
        else
        {
            PipeWireApi::proxy_destroy(proxy);
        }

        return result;
    }

    std::vector<std::shared_ptr<RecordingApp>> PipeWire::getRecordingApps()
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        sync();
        std::vector<std::shared_ptr<RecordingApp>> rtn;

        auto scopedNodes = nodes.scoped();
        auto scopedPorts = ports.scoped();
        for (const auto &[nodeId, node] : *scopedNodes)
        {
            const auto identity = appIdentity(node.pid, node.applicationBinary, node.applicationIdentifiers,
                                             node.rawName);
            if (!identity.empty() && !isInternalAppName(identity) && !isInternalAppName(node.name) &&
                !isInternalAppName(node.applicationBinary) && !isInternalAppName(node.rawName) &&
                isRecordingStream(node) && !node.isMonitor)
            {
                bool hasInput = false;
                for (const auto &port : nodePorts(*scopedNodes, *scopedPorts, nodeId))
                {
                    if (port.direction == SPA_DIRECTION_INPUT)
                    {
                        hasInput = true;
                        break;
                    }
                }

                if (hasInput)
                {
                    PipeWireRecordingApp app;
                    app.pid = node.pid;
                    app.nodeId = nodeId;
                    app.name = LinuxAudioAppName::formatDisplayName(node.pid, node.name, node.applicationBinary,
                                                                    node.mediaName, node.applicationIdentifiers);
                    if (app.name.empty())
                    {
                        app.name = identity;
                    }
                    app.application = identity;
                    rtn.emplace_back(std::make_shared<PipeWireRecordingApp>(app));
                }
            }
        }

        return rtn;
    }

    std::vector<std::shared_ptr<PlaybackApp>> PipeWire::getPlaybackApps()
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        sync();
        std::vector<std::shared_ptr<PlaybackApp>> rtn;

        auto scopedNodes = nodes.scoped();
        auto scopedPorts = ports.scoped();
        for (const auto &[nodeId, node] : *scopedNodes)
        {
            const auto identity = appIdentity(node.pid, node.applicationBinary, node.applicationIdentifiers,
                                             node.rawName);
            if (!identity.empty() && !isInternalAppName(identity) && !isInternalAppName(node.name) &&
                !isInternalAppName(node.applicationBinary) && !isInternalAppName(node.rawName) &&
                isPlaybackStream(node) && !node.isMonitor)
            {
                bool hasOutput = false;
                for (const auto &port : nodePorts(*scopedNodes, *scopedPorts, nodeId))
                {
                    if (port.direction == SPA_DIRECTION_OUTPUT)
                    {
                        hasOutput = true;
                        break;
                    }
                }

                if (hasOutput)
                {
                    PipeWirePlaybackApp app;
                    app.pid = node.pid;
                    app.nodeId = nodeId;
                    app.name = LinuxAudioAppName::formatDisplayName(node.pid, node.name, node.applicationBinary,
                                                                    node.mediaName, node.applicationIdentifiers);
                    if (app.name.empty())
                    {
                        app.name = identity;
                    }
                    app.application = identity;
                    rtn.emplace_back(std::make_shared<PipeWirePlaybackApp>(app));
                }
            }
        }

        return rtn;
    }

    std::shared_ptr<PlaybackApp> PipeWire::getPlaybackApp(const std::string &app)
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        sync();
        auto scopedNodes = nodes.scoped();
        for (const auto &[nodeId, node] : *scopedNodes)
        {
            const auto identity = appIdentity(node.pid, node.applicationBinary, node.applicationIdentifiers,
                                             node.rawName);
            if (!isPlaybackStream(node) || node.isMonitor || isInternalAppName(identity) ||
                isInternalAppName(node.name) || isInternalAppName(node.applicationBinary) ||
                isInternalAppName(node.rawName))
            {
                continue;
            }
            const bool binaryMatches =
                !LinuxAudioAppName::isRuntimeName(app) && node.applicationBinary == app;
            if (identity == app || binaryMatches)
            {
                PipeWirePlaybackApp app;
                app.pid = node.pid;
                app.nodeId = nodeId;
                app.name = LinuxAudioAppName::formatDisplayName(node.pid, node.name, node.applicationBinary,
                                                                node.mediaName, node.applicationIdentifiers);
                app.application = identity;
                return std::make_shared<PipeWirePlaybackApp>(app);
            }
        }

        return nullptr;
    }

    std::shared_ptr<RecordingApp> PipeWire::getRecordingApp(const std::string &app)
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        sync();
        auto scopedNodes = nodes.scoped();
        for (const auto &[nodeId, node] : *scopedNodes)
        {
            const auto identity = appIdentity(node.pid, node.applicationBinary, node.applicationIdentifiers,
                                             node.rawName);
            if (!isRecordingStream(node) || node.isMonitor || isInternalAppName(identity) ||
                isInternalAppName(node.name) || isInternalAppName(node.applicationBinary) ||
                isInternalAppName(node.rawName))
            {
                continue;
            }
            const bool binaryMatches =
                !LinuxAudioAppName::isRuntimeName(app) && node.applicationBinary == app;
            if (identity == app || binaryMatches)
            {
                PipeWireRecordingApp app;
                app.pid = node.pid;
                app.nodeId = nodeId;
                app.name = LinuxAudioAppName::formatDisplayName(node.pid, node.name, node.applicationBinary,
                                                                node.mediaName, node.applicationIdentifiers);
                app.application = identity;
                return std::make_shared<PipeWireRecordingApp>(app);
            }
        }

        return nullptr;
    }

    bool PipeWire::useAsDefault()
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        usingSounduxAsDefaultSource = true;
        return true;
    }

    bool PipeWire::revertDefault()
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        usingSounduxAsDefaultSource = false;
        if (metadata && !defaultMicrophoneBeforeSoundux.empty())
        {
            auto value = nlohmann::json({{"name", defaultMicrophoneBeforeSoundux}}).dump();
            pw_metadata_set_property(metadata, 0, "default.audio.source", "Spa:String:JSON", value.c_str());
            defaultMicrophone = defaultMicrophoneBeforeSoundux;
            defaultMicrophoneBeforeSoundux.clear();
            sync();
        }
        return true;
    }

    bool PipeWire::muteInput(bool state)
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        if (!registry || !core || disconnected)
        {
            return false;
        }
        const std::string targetMic =
            (!state && !mutedMicrophoneName.empty()) ? mutedMicrophoneName : defaultMicrophone;
        if (targetMic.empty())
        {
            return false;
        }
        auto copy = nodes.copy();
        for (const auto &node : copy)
        {
            if (node.second.rawName == targetMic)
            {
                auto *boundNode =
                    reinterpret_cast<pw_node *>(pw_registry_bind(registry, node.second.id, PW_TYPE_INTERFACE_Node,
                                                                 PW_VERSION_NODE, 0));

                if (boundNode)
                {
                    char buffer[1024];
                    spa_pod_builder b;
                    spa_pod_builder_init(&b, buffer, sizeof(buffer));

                    spa_pod_frame f[1];
                    spa_pod *param{};

                    spa_pod_builder_push_object(&b, &f[0], SPA_TYPE_OBJECT_Props, SPA_PARAM_Props);
                    spa_pod_builder_add(&b, SPA_PROP_mute, SPA_POD_Bool(state), 0);

                    param = static_cast<spa_pod *>(spa_pod_builder_pop(&b, &f[0]));
                    if (pw_node_set_param(boundNode, SPA_PARAM_Props, 0, param) < 0) // NOLINT
                    {
                        PipeWireApi::proxy_destroy(reinterpret_cast<pw_proxy *>(boundNode));
                        return false;
                    }

                    PipeWireApi::proxy_destroy(reinterpret_cast<pw_proxy *>(boundNode));
                    sync();
                    if (state)
                    {
                        mutedMicrophoneName = targetMic;
                    }
                    else
                    {
                        mutedMicrophoneName.clear();
                    }

                    return true;
                }

                break;
            }
        }

        return false;
    }

    bool PipeWire::inputSoundTo(std::shared_ptr<RecordingApp> app)
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        if (!app)
        {
            Fancy::fancy.logTime().warning() << "Invalid app" << std::endl;
            return false;
        }
        if (isInternalAppName(app->application) || isInternalAppName(app->name))
        {
            return false;
        }
        auto pipeWireApp = std::dynamic_pointer_cast<PipeWireRecordingApp>(app);
        if (!pipeWireApp)
        {
            Fancy::fancy.logTime().warning() << "Supplied app was not a Recording App" << std::endl;
            return false;
        }

        sync();
        auto nodes = this->nodes.copy();
        auto ports = this->ports.copy();

        std::set<std::pair<std::uint32_t, std::uint32_t>> desiredLinks;
        for (const auto &[nodeId, node] : nodes)
        {
            const auto identity = appIdentity(node.pid, node.applicationBinary, node.applicationIdentifiers,
                                             node.rawName);
            if (!isRecordingStream(node) || node.isMonitor || isInternalAppName(identity) ||
                isInternalAppName(node.name) || isInternalAppName(node.applicationBinary) ||
                isInternalAppName(node.rawName))
            {
                continue;
            }
            const bool binaryMatches =
                !LinuxAudioAppName::isRuntimeName(app->application) && node.applicationBinary == app->application;
            if (identity != app->application && !binaryMatches)
                continue;

            for (const auto &[portId, port] : ports)
            {
                if (port.direction == SPA_DIRECTION_OUTPUT && isNullSinkPort(port, nodes))
                {
                    for (const auto &nodePort : nodePorts(nodes, ports, nodeId))
                    {
                        if (nodePort.direction == SPA_DIRECTION_INPUT)
                        {
                            if (nodePort.side == Side::UNDEFINED || port.side == Side::UNDEFINED)
                                continue;

                            if (nodePort.side == port.side || nodePort.side == Side::MONO || port.side == Side::MONO)
                            {
                                desiredLinks.emplace(nodePort.id, portId);
                            }
                        }
                    }
                }
            }
        }

        auto &existingLinks = soundInputLinks[app->application];
        for (auto it = existingLinks.begin(); it != existingLinks.end();)
        {
            if (!desiredLinks.count(it->first))
            {
                deleteLink(it->second);
                it = existingLinks.erase(it);
            }
            else
            {
                ++it;
            }
        }

        bool success = false;
        for (const auto &pair : desiredLinks)
        {
            if (existingLinks.count(pair))
            {
                success = true;
                continue;
            }

            if (auto link = linkPorts(pair.first, pair.second))
            {
                success = true;
                existingLinks.emplace(pair, *link);
            }
        }

        if (!success)
        {
            Fancy::fancy.logTime().warning() << "Could not find ports for app " << app->application << std::endl;
            soundInputLinks.erase(app->application);
        }

        return success;
    }

    bool PipeWire::stopSoundInput()
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        for (const auto &[appBinary, links] : soundInputLinks)
        {
            for (const auto &[pair, linkId] : links)
            {
                deleteLink(linkId);
            }
        }
        soundInputLinks.clear();

        return true;
    }

    bool PipeWire::linkPlaybackAppToPorts(const std::string &appId,
                                          const std::vector<std::pair<std::uint32_t, Port>> &targetInputs,
                                          std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> &linkMap)
    {
        if (appId.empty() || targetInputs.empty() || isInternalAppName(appId))
        {
            return false;
        }

        auto nodesSnapshot = this->nodes.copy();
        auto portsSnapshot = this->ports.copy();

        bool anyLinked = false;
        for (const auto &[nodeId, node] : nodesSnapshot)
        {
            const auto identity = appIdentity(node.pid, node.applicationBinary, node.applicationIdentifiers,
                                             node.rawName);
            if (!isPlaybackStream(node) || node.isMonitor || isInternalAppName(identity) ||
                isInternalAppName(node.name) || isInternalAppName(node.applicationBinary) ||
                isInternalAppName(node.rawName))
            {
                continue;
            }
            const bool binaryMatches = !LinuxAudioAppName::isRuntimeName(appId) && node.applicationBinary == appId;
            if (identity != appId && !binaryMatches)
            {
                continue;
            }

            for (const auto &[inPortId, inPort] : targetInputs)
            {
                for (const auto &nodePort : nodePorts(nodesSnapshot, portsSnapshot, nodeId))
                {
                    if (nodePort.direction != SPA_DIRECTION_OUTPUT || nodePort.side == Side::UNDEFINED ||
                        inPort.side == Side::UNDEFINED)
                    {
                        continue;
                    }
                    if (nodePort.side == inPort.side || nodePort.side == Side::MONO || inPort.side == Side::MONO)
                    {
                        const std::pair<std::uint32_t, std::uint32_t> key{inPortId, nodePort.id};
                        if (linkMap.count(key))
                        {
                            anyLinked = true;
                            continue;
                        }
                        if (auto link = linkPorts(inPortId, nodePort.id))
                        {
                            anyLinked = true;
                            linkMap.emplace(key, *link);
                        }
                    }
                }
            }
        }

        return anyLinked;
    }

    bool PipeWire::passthroughFrom(std::shared_ptr<PlaybackApp> app)
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        if (!app)
        {
            Fancy::fancy.logTime().warning() << "Invalid app" << std::endl;
            return false;
        }
        if (isInternalAppName(app->application) || isInternalAppName(app->name))
        {
            return false;
        }

        auto pipeWireApp = std::dynamic_pointer_cast<PipeWirePlaybackApp>(app);
        if (!pipeWireApp)
        {
            Fancy::fancy.logTime().warning() << "Supplied app was not a Playback App" << std::endl;
            return false;
        }

        if (passthroughEntries.count(app->application))
        {
            syncActiveRoutes();
            if (!passthroughEntries.at(app->application).links.empty())
            {
                return true;
            }
            stopPassthrough(app->application);
        }

        PassthroughEntry entry;
        entry.gainNodeName = "soundux_pt_" + std::to_string(++passthroughNodeSeq);
        createPassthroughGainNode(entry.gainNodeName, entry.gainNodeProxy, entry.gainNodeId);
        std::vector<std::pair<std::uint32_t, Port>> gainInputs;
        std::vector<std::pair<std::uint32_t, Port>> gainOutputs;
        if (entry.gainNodeProxy && entry.gainNodeId != 0)
        {
            for (int attempt = 0; attempt < 30; ++attempt)
            {
                sync();
                gainInputs.clear();
                gainOutputs.clear();
                auto snapshot = this->ports.copy();
                for (const auto &[portId, port] : snapshot)
                {
                    if (port.parentNode == entry.gainNodeId ||
                        port.portAlias.find(entry.gainNodeName) != std::string::npos)
                    {
                        if (port.direction == SPA_DIRECTION_INPUT)
                        {
                            gainInputs.emplace_back(portId, port);
                        }
                        else if (port.direction == SPA_DIRECTION_OUTPUT)
                        {
                            gainOutputs.emplace_back(portId, port);
                        }
                    }
                }
                if (gainInputs.size() >= 2 && gainOutputs.size() >= 2)
                {
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }

        bool success = false;
        if (!gainInputs.empty() && !gainOutputs.empty())
        {
            success = linkPlaybackAppToPorts(app->application, gainInputs, entry.links);

            if (success)
            {
                bool gainToSinkLinked = false;
                auto nodesSnapshot = this->nodes.copy();
                auto ports = this->ports.copy();
                for (const auto &[sinkInId, sinkInPort] : ports)
                {
                    if (sinkInPort.direction != SPA_DIRECTION_INPUT || !isNullSinkPort(sinkInPort, nodesSnapshot) ||
                        sinkInPort.side == Side::UNDEFINED)
                    {
                        continue;
                    }
                    for (const auto &[gainOutId, gainOutPort] : gainOutputs)
                    {
                        if (gainOutPort.side == sinkInPort.side || gainOutPort.side == Side::MONO)
                        {
                            if (auto link = linkPorts(sinkInId, gainOutId))
                            {
                                entry.links.emplace(std::make_pair(sinkInId, gainOutId), *link);
                                gainToSinkLinked = true;
                            }
                        }
                    }
                }
                success = gainToSinkLinked;
            }
        }

        // Fall back to direct app -> soundux_sink links if the gain node could not be wired
        if (!success)
        {
            for (const auto &[pair, linkId] : entry.links)
            {
                deleteLink(linkId);
            }
            entry.links.clear();
            if (entry.gainNodeProxy)
            {
                PipeWireApi::proxy_destroy(entry.gainNodeProxy);
                entry.gainNodeProxy = nullptr;
                entry.gainNodeId = 0;
                entry.gainNodeName.clear();
            }

            std::vector<std::pair<std::uint32_t, Port>> sinkInputs;
            auto nodesSnapshot = this->nodes.copy();
            auto ports = this->ports.copy();
            for (const auto &[portId, port] : ports)
            {
                if (port.direction == SPA_DIRECTION_INPUT && isNullSinkPort(port, nodesSnapshot))
                {
                    sinkInputs.emplace_back(portId, port);
                }
            }
            success = linkPlaybackAppToPorts(app->application, sinkInputs, entry.links);
        }

        if (success)
        {
            if (entry.gainNodeProxy)
            {
                applyPassthroughProps(entry);
            }
            passthroughEntries.emplace(app->application, std::move(entry));
        }
        else
        {
            for (const auto &[pair, linkId] : entry.links)
            {
                deleteLink(linkId);
            }
            if (entry.gainNodeProxy)
            {
                PipeWireApi::proxy_destroy(entry.gainNodeProxy);
            }
            Fancy::fancy.logTime().warning() << "Could not find ports for app " << app->application << std::endl;
        }

        return success;
    }

    bool PipeWire::setPassthroughVolume(const std::string &app, float volume)
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        auto it = passthroughEntries.find(app);
        if (it == passthroughEntries.end())
        {
            return false;
        }
        it->second.volume = std::clamp(volume, 0.0f, 1.0f);
        return applyPassthroughProps(it->second);
    }

    bool PipeWire::setPassthroughMuted(const std::string &app, bool muted)
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        auto it = passthroughEntries.find(app);
        if (it == passthroughEntries.end())
        {
            return false;
        }
        it->second.muted = muted;
        return applyPassthroughProps(it->second);
    }

    std::set<std::string> PipeWire::currentlyInputApps()
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        std::set<std::string> rtn;
        for (const auto &[app, links] : soundInputLinks)
        {
            rtn.emplace(app);
        }

        return rtn;
    }
    std::set<std::string> PipeWire::currentlyPassedThrough()
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        std::set<std::string> rtn;
        for (const auto &[app, entry] : passthroughEntries)
        {
            rtn.emplace(app);
        }

        return rtn;
    }

    bool PipeWire::stopPassthrough(const std::string &app)
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        if (auto it = passthroughEntries.find(app); it != passthroughEntries.end())
        {
            for (const auto &[pair, id] : it->second.links)
            {
                deleteLink(id);
            }
            if (it->second.gainNodeProxy)
            {
                PipeWireApi::proxy_destroy(it->second.gainNodeProxy);
            }

            passthroughEntries.erase(it);
            sync();
        }
        else
        {
            Fancy::fancy.logTime().warning() << "Could not find links for application " << app << std::endl;
        }

        return true;
    }

    bool PipeWire::stopAllPassthrough()
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        for (const auto &[appBinary, entry] : passthroughEntries)
        {
            for (const auto &[pair, id] : entry.links)
            {
                deleteLink(id);
            }
            if (entry.gainNodeProxy)
            {
                PipeWireApi::proxy_destroy(entry.gainNodeProxy);
            }
        }

        passthroughEntries.clear();
        sync();
        return true;
    }

    std::optional<std::string> PipeWire::startAppCapture(std::shared_ptr<PlaybackApp> app)
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        stopAppCapture();

        if (!app || !core || isInternalAppName(app->application) || isInternalAppName(app->name))
        {
            return std::nullopt;
        }

        const std::string sinkName = "soundux_rec_" + std::to_string(++appCaptureNodeSeq);
        if (!createAppCaptureSink(sinkName, appCapture.sinkProxy, appCapture.sinkNodeId))
        {
            appCapture = {};
            return std::nullopt;
        }
        appCapture.appId = app->application;
        appCapture.sinkName = sinkName;

        std::vector<std::pair<std::uint32_t, Port>> sinkInputs;
        std::size_t sinkOutputs = 0;
        for (int attempt = 0; attempt < 30; ++attempt)
        {
            sync();
            sinkInputs.clear();
            sinkOutputs = 0;
            auto snapshot = this->ports.copy();
            for (const auto &[portId, port] : snapshot)
            {
                if (port.parentNode == appCapture.sinkNodeId || port.portAlias.find(sinkName) != std::string::npos)
                {
                    if (port.direction == SPA_DIRECTION_INPUT)
                    {
                        sinkInputs.emplace_back(portId, port);
                    }
                    else if (port.direction == SPA_DIRECTION_OUTPUT)
                    {
                        ++sinkOutputs;
                    }
                }
            }
            if (sinkInputs.size() >= 2 && sinkOutputs >= 2)
            {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        const bool success = linkPlaybackAppToPorts(app->application, sinkInputs, appCapture.links);
        if (!success)
        {
            Fancy::fancy.logTime().warning()
                << "Could not find output ports to capture for application " << app->application << std::endl;
            stopAppCapture();
            return std::nullopt;
        }

        sync();
        return sinkName + ".monitor";
    }

    void PipeWire::syncActiveRoutes()
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        if (disconnected || !core || (passthroughEntries.empty() && appCapture.appId.empty()))
        {
            return;
        }

        auto nodesSnapshot = this->nodes.copy();
        auto snapshot = this->ports.copy();
        for (auto &[appId, entry] : passthroughEntries)
        {
            std::vector<std::pair<std::uint32_t, Port>> targetInputs;
            if (entry.gainNodeId == 0 && entry.gainNodeName.empty())
            {
                for (const auto &[portId, port] : snapshot)
                {
                    if (port.direction == SPA_DIRECTION_INPUT && isNullSinkPort(port, nodesSnapshot))
                    {
                        targetInputs.emplace_back(portId, port);
                    }
                }
            }
            else
            {
                for (const auto &[portId, port] : snapshot)
                {
                    if (port.direction == SPA_DIRECTION_INPUT &&
                        (port.parentNode == entry.gainNodeId ||
                         port.portAlias.find(entry.gainNodeName) != std::string::npos))
                    {
                        targetInputs.emplace_back(portId, port);
                    }
                }
            }
            linkPlaybackAppToPorts(appId, targetInputs, entry.links);
        }

        if (!appCapture.appId.empty() && appCapture.sinkNodeId != 0)
        {
            std::vector<std::pair<std::uint32_t, Port>> sinkInputs;
            for (const auto &[portId, port] : snapshot)
            {
                if (port.direction == SPA_DIRECTION_INPUT &&
                    (port.parentNode == appCapture.sinkNodeId ||
                     port.portAlias.find(appCapture.sinkName) != std::string::npos))
                {
                    sinkInputs.emplace_back(portId, port);
                }
            }
            linkPlaybackAppToPorts(appCapture.appId, sinkInputs, appCapture.links);
        }
    }

    void PipeWire::stopAppCapture()
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        const bool hadResources =
            !appCapture.links.empty() || appCapture.sinkProxy != nullptr || !appCapture.sinkName.empty();

        for (const auto &[pair, linkId] : appCapture.links)
        {
            deleteLink(linkId);
        }

        if (appCapture.sinkProxy)
        {
            PipeWireApi::proxy_destroy(appCapture.sinkProxy);
            appCapture.sinkProxy = nullptr;
        }
        appCapture = {};

        if (hadResources)
        {
            sync();
        }
    }
} // namespace Soundux::Objects
#endif
