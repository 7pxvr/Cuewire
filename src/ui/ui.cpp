#include "ui.hpp"
#include <algorithm>
#include <core/global/globals.hpp>
#include <cstdint>
#include <fancy.hpp>
#include <filesystem>
#include <helper/audio/linux/backend.hpp>
#include <helper/audio/linux/pipewire/pipewire.hpp>
#include <helper/audio/linux/pulseaudio/pulseaudio.hpp>
#include <helper/misc/misc.hpp>
#include <optional>
#include <random>
#include <set>
#include <unordered_map>
#include <unordered_set>
#if defined(SOUNDUX_UI_QT)
#include <QFileDialog>
#include <QString>
#endif

namespace Soundux::Objects
{
    static bool isInternalAudioApp(const std::string &app)
    {
        if (app.empty())
        {
            return false;
        }
        std::string lower;
        lower.reserve(app.size());
        for (unsigned char c : app)
        {
            lower.push_back(static_cast<char>(std::tolower(c)));
        }
        return lower.find("soundux") != std::string::npos || lower.find("cuewire") != std::string::npos;
    }

#if defined(__linux__)
    static bool inputSoundToActiveRecordingApps()
    {
        if (!Globals::gAudioBackend)
        {
            return false;
        }

        bool success = true;
        std::set<std::string> seenApps;
        for (const auto &app : Globals::gAudioBackend->getRecordingApps())
        {
            if (!app || isInternalAudioApp(app->application) || isInternalAudioApp(app->name) ||
                !seenApps.insert(app->application).second)
            {
                continue;
            }

            if (!Globals::gAudioBackend->inputSoundTo(app))
            {
                success = false;
            }
        }

        return success;
    }
#endif

    static bool isRemoteSound(const PlayingSound &sound,
                              const std::map<std::uint32_t, std::uint32_t> &groupedMap)
    {
        if (sound.isPreview)
        {
            return false;
        }
        return sound.isRemote || groupedMap.find(sound.id) != groupedMap.end();
    }

    bool Window::hasAnyUnpausedRemoteSound(std::optional<std::uint32_t> ignoreId) const
    {
        const auto groupedCopy = groupedSounds.copy();
        for (const auto &s : Globals::gAudio.getPlayingSounds())
        {
            if (ignoreId && s.id == *ignoreId)
            {
                continue;
            }
            if (!s.paused && isRemoteSound(s, groupedCopy))
            {
                return true;
            }
        }
        return false;
    }

    bool Window::hasAnyRemotePlayingSound() const
    {
        const auto groupedCopy = groupedSounds.copy();
        for (const auto &s : Globals::gAudio.getPlayingSounds())
        {
            if (isRemoteSound(s, groupedCopy))
            {
                return true;
            }
        }
        return false;
    }

    bool Window::hasAnyNonPreviewPlayingSound() const
    {
        for (const auto &s : Globals::gAudio.getPlayingSounds())
        {
            if (!s.isPreview)
            {
                return true;
            }
        }
        return false;
    }

    static void setPlaybackEffectsActive(Window &window, bool active)
    {
        if (active)
        {
            if (Globals::gSettings.muteDuringPlayback)
            {
#if defined(__linux__)
                if (Globals::gAudioBackend && !Globals::gAudioBackend->muteInput(true))
                {
                    window.onError(Enums::ErrorCode::FailedToMute);
                }
#elif defined(_WIN32)
                if (Globals::gWinSound && Globals::gWinSound->getMic() && !Globals::gWinSound->getMic()->mute(true))
                {
                    window.onError(Enums::ErrorCode::FailedToMute);
                }
#endif
            }
            if (!Globals::gSettings.pushToTalkKeys.empty())
            {
                Globals::gHotKeys.pressKeys(Globals::gSettings.pushToTalkKeys);
            }
        }
        else
        {
            if (!Globals::gSettings.pushToTalkKeys.empty())
            {
                Globals::gHotKeys.releaseKeys(Globals::gSettings.pushToTalkKeys);
            }
            if (Globals::gSettings.muteDuringPlayback)
            {
#if defined(__linux__)
                if (Globals::gAudioBackend && !Globals::gAudioBackend->muteInput(false))
                {
                    window.onError(Enums::ErrorCode::FailedToMute);
                }
#elif defined(_WIN32)
                if (Globals::gWinSound && Globals::gWinSound->getMic() && !Globals::gWinSound->getMic()->mute(false))
                {
                    window.onError(Enums::ErrorCode::FailedToMute);
                }
#endif
            }
        }
    }

    void Window::setup()
    {
        Globals::gHotKeys.init();
        for (auto &tab : Globals::gData.getTabs())
        {
            tab.sounds = getTabContent(tab);
            Globals::gData.setTab(tab.id, tab);
        }
    }
    Window::~Window()
    {
        Globals::gHotKeys.stop();
    }
    std::vector<Sound> Window::getTabContent(const Tab &tab) const
    {
#if defined(_WIN32)
        const auto path = Helpers::widen(tab.path);
#else
        const auto &path = tab.path;
#endif

        std::error_code ec;
        if (std::filesystem::exists(path, ec) && !ec)
        {
            std::vector<Sound> rtn;
            for (const auto &entry : std::filesystem::directory_iterator(path, ec))
            {
                std::filesystem::path file = entry;
                std::error_code linkEc;
                if (entry.is_symlink(linkEc) && !linkEc)
                {
                    auto target = std::filesystem::read_symlink(entry, linkEc);
                    if (linkEc)
                    {
                        continue;
                    }
                    file = std::move(target);
                    if (file.is_relative())
                    {
                        file = std::filesystem::weakly_canonical(path / file, linkEc);
                        if (linkEc)
                        {
                            continue;
                        }
                    }
                }
                std::error_code statEc;
                if (!std::filesystem::exists(file, statEc) || statEc)
                {
                    continue;
                }

                auto extension = file.extension().u8string();
                std::transform(extension.begin(), extension.end(), extension.begin(),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (extension != ".mp3" && extension != ".wav" && extension != ".flac" && extension != ".ogg")
                {
                    continue;
                }

                Sound sound;

                std::error_code ec;
                auto writeTime = std::filesystem::last_write_time(file, ec);
                if (!ec)
                {
                    sound.modifiedDate = writeTime.time_since_epoch().count();
                }
                else
                {
                    Fancy::fancy.logTime().warning() << "Failed to read lastWriteTime of " << file << std::endl;
                }

                sound.path = file.u8string();
#if defined(_WIN32)
                std::transform(sound.path.begin(), sound.path.end(), sound.path.begin(),
                               [](char c) { return c == '\\' ? '/' : c; });
#endif
                sound.name = file.stem().u8string();

                auto oldSound = std::find_if(tab.sounds.begin(), tab.sounds.end(),
                                             [&sound](const auto &item) { return item.path == sound.path; });

                if (oldSound != tab.sounds.end())
                {
                    sound.id = oldSound->id;
                    sound.hotkeys = oldSound->hotkeys;
                    sound.isFavorite = oldSound->isFavorite;
                    sound.localVolume = oldSound->localVolume;
                    sound.remoteVolume = oldSound->remoteVolume;
                    sound.startMs = oldSound->startMs;
                    sound.endMs = oldSound->endMs;
                    sound.loudnessDb = oldSound->loudnessDb;
                    if (oldSound->modifiedDate == sound.modifiedDate)
                    {
                        sound.durationMs = oldSound->durationMs;
                    }
                }
                else
                {
                    sound.id = ++Globals::gData.soundIdCounter;
                }

                rtn.emplace_back(sound);
            }

            auto toLowerName = [](const std::string &s) {
                std::string out = s;
                std::transform(out.begin(), out.end(), out.begin(),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                return out;
            };

            switch (tab.sortMode)
            {
            case Enums::SortMode::ModifiedDate_Descending:
                std::sort(rtn.begin(), rtn.end(), [](const auto &first, const auto &second) {
                    return first.modifiedDate > second.modifiedDate;
                });
                break;
            case Enums::SortMode::ModifiedDate_Ascending:
                std::sort(rtn.begin(), rtn.end(), [](const auto &first, const auto &second) {
                    return first.modifiedDate < second.modifiedDate;
                });
                break;
            case Enums::SortMode::Alphabetical_Descending:
                std::sort(rtn.begin(), rtn.end(), [&](const auto &first, const auto &second) {
                    return toLowerName(first.name) > toLowerName(second.name);
                });
                break;
            case Enums::SortMode::Alphabetical_Ascending:
                std::sort(rtn.begin(), rtn.end(), [&](const auto &first, const auto &second) {
                    return toLowerName(first.name) < toLowerName(second.name);
                });
                break;
            case Enums::SortMode::Custom: {
                std::unordered_map<std::string, std::size_t> oldIndexByPath;
                oldIndexByPath.reserve(tab.sounds.size());
                for (std::size_t i = 0; i < tab.sounds.size(); ++i)
                {
                    oldIndexByPath.emplace(tab.sounds[i].path, i);
                }
                std::stable_sort(rtn.begin(), rtn.end(), [&](const auto &first, const auto &second) {
                    const auto itA = oldIndexByPath.find(first.path);
                    const auto itB = oldIndexByPath.find(second.path);
                    if (itA != oldIndexByPath.end() && itB != oldIndexByPath.end())
                    {
                        return itA->second < itB->second;
                    }
                    if (itA != oldIndexByPath.end() || itB != oldIndexByPath.end())
                    {
                        return itA == oldIndexByPath.end();
                    }
                    return first.modifiedDate > second.modifiedDate;
                });
                break;
            }
            }

            return rtn;
        }

        Fancy::fancy.logTime().warning() << "Path " >> tab.path << " does not exist" << std::endl;
        return {};
    }
    std::vector<Tab> Window::addTabFromPath(const std::string &path)
    {
        std::error_code ec;
        if (std::filesystem::exists(path, ec) && !ec)
        {
            const auto &rootPath = path;
            std::vector<Tab> tabs;

            if (!Globals::gData.doesTabExist(rootPath))
            {
                Tab rootTab;
                rootTab.path = rootPath;
                rootTab.sounds = getTabContent(rootTab);
                rootTab.name = std::filesystem::path(rootPath).filename().u8string();

                tabs.emplace_back(Globals::gData.addTab(std::move(rootTab)));
            }

            for (const auto &entry : std::filesystem::directory_iterator(path, ec))
            {
                std::error_code dirEc;
                if (entry.is_directory(dirEc) && !dirEc)
                {
                    auto subPath = entry.path().u8string();
                    std::transform(subPath.begin(), subPath.end(), subPath.begin(),
                                   [](char c) { return c == '\\' ? '/' : c; });

                    const std::filesystem::path &subFolder(subPath);

                    if (!subFolder.empty() && !Globals::gData.doesTabExist(subPath))
                    {
                        Tab subFolderTab;
                        subFolderTab.path = subPath;
                        subFolderTab.sounds = getTabContent(subFolderTab);
                        subFolderTab.name = subFolder.filename().u8string();

                        if (!subFolderTab.sounds.empty())
                        {
                            tabs.emplace_back(Globals::gData.addTab(std::move(subFolderTab)));
                        }
                    }
                }
            }

            return tabs;
        }

        Fancy::fancy.logTime().warning() << "Selected Folder does not exist!" << std::endl;
        onError(Enums::ErrorCode::FolderDoesNotExist);
        return {};
    }

    std::vector<Tab> Window::addTab()
    {
#if defined(SOUNDUX_UI_QT)
        static std::string lastPath = std::getenv("HOME") ? std::getenv("HOME") : ""; // NOLINT
        auto selectedPath = QFileDialog::getExistingDirectory(
            nullptr, QStringLiteral("Add tab"), QString::fromStdString(lastPath), QFileDialog::ShowDirsOnly);
        if (!selectedPath.isEmpty())
        {
            const std::string path = selectedPath.toStdString();
            if (std::filesystem::exists(path))
            {
                lastPath = std::filesystem::path(path).parent_path().string();
            }
            return addTabFromPath(path);
        }
#endif
        return {};
    }
    bool Window::isGroupedRemoteSound(std::uint32_t playingId)
    {
        auto scoped = groupedSounds.scoped();
        for (const auto &[local, remote] : *scoped)
        {
            if (remote == playingId)
            {
                return true;
            }
        }
        return false;
    }

    std::optional<PlayingSound> Window::playSound(const std::uint32_t &id)
    {
        return playSound(id, std::nullopt);
    }

#if defined(__linux__)
    std::optional<PlayingSound> Window::playSound(const std::uint32_t &id,
                                                  std::optional<Enums::PlaybackMode> modeOverride)
    {
        auto sound = Globals::gData.getSound(id);
        if (sound)
        {
            if (!Globals::gSettings.allowOverlapping)
            {
                stopSounds(true, false);
            }

            if (Globals::gSettings.normalizeVolume && !sound->get().loudnessDb)
            {
                const std::string soundPath = sound->get().path;
                Globals::gQueue.push_unique(0x4C4F5544ULL ^ static_cast<std::uintptr_t>(id), [id, soundPath] {
                    if (auto db = Globals::gAudio.analyzeLoudnessDb(soundPath))
                    {
                        if (auto s = Globals::gData.getSound(id))
                        {
                            s->get().loudnessDb = db;
                            Globals::gAudio.updatePlayingVolumes(id);
                        }
                    }
                });
            }

            const auto mode = modeOverride.value_or(Globals::gSettings.playbackMode);

            if (mode == Enums::PlaybackMode::LocalOnly)
            {
                auto playingSound = Globals::gAudio.play(*sound);
                if (playingSound)
                {
                    if (modeOverride && *modeOverride == Enums::PlaybackMode::LocalOnly &&
                        Globals::gSettings.playbackMode != Enums::PlaybackMode::LocalOnly)
                    {
                        localPreviewOverrideIds->insert(playingSound->id);
                    }
                    return *playingSound;
                }
                Fancy::fancy.logTime().failure() << "Failed to play sound " << id << std::endl;
                onError(Enums::ErrorCode::FailedToPlay);
                return std::nullopt;
            }

            auto routeRemoteOutputs = [this](std::uint32_t stopOnFailureId) -> bool {
                if (Globals::gSettings.useAsDefaultDevice && Globals::gAudioBackend)
                {
                    if (!inputSoundToActiveRecordingApps())
                    {
                        onError(Enums::ErrorCode::FailedToMoveToSink);
                    }
                    return true;
                }
                if (Globals::gSettings.outputs.empty())
                {
                    return true;
                }
                if (Globals::gAudioBackend)
                {
                    bool moveSuccess = false;
                    for (const auto &outputApp : Globals::gSettings.outputs)
                    {
                        if (Globals::gAudioBackend->inputSoundTo(Globals::gAudioBackend->getRecordingApp(outputApp)))
                        {
                            moveSuccess = true;
                        }
                    }

                    if (!moveSuccess)
                    {
                        stopSound(stopOnFailureId);
                        onError(Enums::ErrorCode::FailedToMoveToSink);
                        return false;
                    }
                }
                return true;
            };

            auto playOnNullSink = [&sound]() -> std::optional<PlayingSound> {
                auto sink = Globals::gAudio.ensureNullSink();
                if (!sink)
                {
                    return std::nullopt;
                }
                if (auto played = Globals::gAudio.play(*sound, sink))
                {
                    return played;
                }
                Globals::gAudio.setup();
                sink = Globals::gAudio.getNullSink();
                if (!sink)
                {
                    return std::nullopt;
                }
                return Globals::gAudio.play(*sound, sink);
            };

            if (mode == Enums::PlaybackMode::RemoteOnly)
            {
                auto sink = Globals::gAudio.ensureNullSink();
                if (!sink)
                {
                    Fancy::fancy.logTime().failure() << "Failed to play remote sound " << id
                                                     << ": virtual sink unavailable" << std::endl;
                    onError(Enums::ErrorCode::FailedToPlay);
                    return std::nullopt;
                }
                auto remotePlayingSound = playOnNullSink();
                if (remotePlayingSound)
                {
                    if (!routeRemoteOutputs(remotePlayingSound->id))
                    {
                        return std::nullopt;
                    }
                    setPlaybackEffectsActive(*this, true);
                    return *remotePlayingSound;
                }
                Fancy::fancy.logTime().failure() << "Failed to play sound " << id << std::endl;
                onError(Enums::ErrorCode::FailedToPlay);
                return std::nullopt;
            }

            if (!Globals::gAudio.ensureNullSink())
            {
                Fancy::fancy.logTime().warning() << "Virtual sink unavailable; playing sound " << id
                                                 << " locally only" << std::endl;
                auto playingSound = Globals::gAudio.play(*sound);
                if (playingSound)
                {
                    return *playingSound;
                }
                Fancy::fancy.logTime().failure() << "Failed to play sound " << id << std::endl;
                onError(Enums::ErrorCode::FailedToPlay);
                return std::nullopt;
            }

            auto playingSound = Globals::gAudio.play(*sound);
            auto remotePlayingSound = playOnNullSink();

            if (playingSound && remotePlayingSound)
            {
                groupedSounds->insert({playingSound->id, remotePlayingSound->id});
                ignoredRemoteIds->insert(remotePlayingSound->id);
                if (!routeRemoteOutputs(playingSound->id))
                {
                    return std::nullopt;
                }
                setPlaybackEffectsActive(*this, true);
                return *playingSound;
            }

            if (playingSound)
            {
                Globals::gAudio.stop(playingSound->id);
            }
            if (remotePlayingSound)
            {
                Globals::gAudio.stop(remotePlayingSound->id);
            }
        }
        else
        {
            Fancy::fancy.logTime().failure() << "Sound " << id << " not found" << std::endl;
            onError(Enums::ErrorCode::SoundNotFound);
            return std::nullopt;
        }

        Fancy::fancy.logTime().failure() << "Failed to play sound " << id << std::endl;
        onError(Enums::ErrorCode::FailedToPlay);
        return std::nullopt;
    }
#else
    std::optional<PlayingSound> Window::playSound(const std::uint32_t &id,
                                                  std::optional<Enums::PlaybackMode> modeOverride)
    {
        auto sound = Globals::gData.getSound(id);
        if (sound)
        {
            if (!Globals::gSettings.allowOverlapping)
            {
                stopSounds(true, false);
            }

            if (Globals::gSettings.normalizeVolume && !sound->get().loudnessDb)
            {
                const std::string soundPath = sound->get().path;
                Globals::gQueue.push_unique(0x4C4F5544ULL ^ static_cast<std::uintptr_t>(id), [id, soundPath] {
                    if (auto db = Globals::gAudio.analyzeLoudnessDb(soundPath))
                    {
                        if (auto s = Globals::gData.getSound(id))
                        {
                            s->get().loudnessDb = db;
                            Globals::gAudio.updatePlayingVolumes(id);
                        }
                    }
                });
            }

            const auto mode = modeOverride.value_or(Globals::gSettings.playbackMode);
            if (mode == Enums::PlaybackMode::LocalOnly)
            {
                auto playingSound = Globals::gAudio.play(*sound);
                if (playingSound)
                {
                    if (modeOverride && *modeOverride == Enums::PlaybackMode::LocalOnly &&
                        Globals::gSettings.playbackMode != Enums::PlaybackMode::LocalOnly)
                    {
                        localPreviewOverrideIds->insert(playingSound->id);
                    }
                    return *playingSound;
                }
                Fancy::fancy.logTime().failure() << "Failed to play sound " << id << std::endl;
                onError(Enums::ErrorCode::FailedToPlay);
                return std::nullopt;
            }

            std::optional<AudioDevice> playbackDevice;
            if (!Globals::gSettings.outputs.empty())
            {
                playbackDevice = Globals::gAudio.getAudioDevice(Globals::gSettings.outputs.front());
            }

            if (mode == Enums::PlaybackMode::RemoteOnly)
            {
                if (playbackDevice && !playbackDevice->isDefault)
                {
                    auto remotePlayingSound = Globals::gAudio.play(*sound, playbackDevice);
                    if (remotePlayingSound)
                    {
                        setPlaybackEffectsActive(*this, true);
                        return *remotePlayingSound;
                    }
                }
                Fancy::fancy.logTime().failure() << "Failed to play sound " << id << std::endl;
                onError(Enums::ErrorCode::FailedToPlay);
                return std::nullopt;
            }

            auto playingSound = Globals::gAudio.play(*sound);
            if (playbackDevice && !playbackDevice->isDefault)
            {
                auto remotePlayingSound = Globals::gAudio.play(*sound, playbackDevice);
                if (playingSound && remotePlayingSound)
                {
                    groupedSounds->insert({playingSound->id, remotePlayingSound->id});
                    ignoredRemoteIds->insert(remotePlayingSound->id);
                    setPlaybackEffectsActive(*this, true);
                    return *playingSound;
                }

                if (playingSound)
                    Globals::gAudio.stop(playingSound->id);

                if (remotePlayingSound)
                    Globals::gAudio.stop(remotePlayingSound->id);

                Fancy::fancy.logTime().failure() << "Failed to play sound " << id << std::endl;
                onError(Enums::ErrorCode::FailedToPlay);
                return std::nullopt;
            }

            if (playingSound)
            {
                return *playingSound;
            }

            Fancy::fancy.logTime().failure() << "Failed to play sound " << id << std::endl;
            onError(Enums::ErrorCode::FailedToPlay);
            return std::nullopt;
        }

        Fancy::fancy.logTime().failure() << "Sound " << id << " not found" << std::endl;
        onError(Enums::ErrorCode::SoundNotFound);
        return std::nullopt;
    }
#endif
    static std::optional<std::uint32_t> findRemoteSoundId(
        sxl::var_guard<std::map<std::uint32_t, std::uint32_t>> &groupedSounds, std::uint32_t id)
    {
        auto scoped = groupedSounds.scoped();
        if (auto it = scoped->find(id); it != scoped->end())
        {
            return it->second;
        }
        return std::nullopt;
    }

    std::optional<PlayingSound> Window::pauseSound(const std::uint32_t &id)
    {
        auto remoteSoundId = findRemoteSoundId(groupedSounds, id);
        auto playingSound = Globals::gAudio.pause(id);
        if (remoteSoundId)
        {
            Globals::gAudio.pause(*remoteSoundId);
        }

        if (playingSound)
        {
            if (!hasAnyUnpausedRemoteSound())
            {
                setPlaybackEffectsActive(*this, false);
            }
            return *playingSound;
        }

        Fancy::fancy.logTime().warning() << "Failed to pause sound " << id << std::endl;
        onError(Enums::ErrorCode::FailedToPause);
        return std::nullopt;
    }
    std::optional<PlayingSound> Window::resumeSound(const std::uint32_t &id)
    {
        const bool wasAllPaused = !hasAnyUnpausedRemoteSound();
        auto remoteSoundId = findRemoteSoundId(groupedSounds, id);
        auto playingSound = Globals::gAudio.resume(id);
        if (remoteSoundId)
        {
            Globals::gAudio.resume(*remoteSoundId);
        }

        if (playingSound)
        {
            const bool isRemote = !playingSound->playbackDevice.isDefault || remoteSoundId.has_value();
            if (wasAllPaused && isRemote && !playingSound->isPreview)
            {
                setPlaybackEffectsActive(*this, true);
            }
            return *playingSound;
        }

        Fancy::fancy.logTime().warning() << "Failed to resume sound " << id << std::endl;
        onError(Enums::ErrorCode::FailedToResume);
        return std::nullopt;
    }
    std::optional<PlayingSound> Window::seekSound(const std::uint32_t &id, std::uint64_t seekTo)
    {
        auto remoteSoundId = findRemoteSoundId(groupedSounds, id);
        auto playingSound = Globals::gAudio.seek(id, seekTo);
        if (remoteSoundId)
        {
            Globals::gAudio.seek(*remoteSoundId, seekTo);
        }

        if (playingSound)
        {
            return *playingSound;
        }

        Fancy::fancy.logTime().warning() << "Failed to seek sound " << id << " to " << seekTo << std::endl;
        onError(Enums::ErrorCode::FailedToSeek);
        return std::nullopt;
    }
    std::optional<PlayingSound> Window::repeatSound(const std::uint32_t &id, bool shouldRepeat)
    {
        auto remoteSoundId = findRemoteSoundId(groupedSounds, id);
        auto playingSound = Globals::gAudio.repeat(id, shouldRepeat);
        if (remoteSoundId)
        {
            Globals::gAudio.repeat(*remoteSoundId, shouldRepeat);
        }

        if (playingSound)
        {
            return *playingSound;
        }

        Fancy::fancy.logTime().failure() << "Failed to set repeat-state of sound " << id << " to " << shouldRepeat
                                         << std::endl;
        onError(Enums::ErrorCode::FailedToRepeat);
        return std::nullopt;
    }
    std::vector<Tab> Window::removeTab(const std::uint32_t &id)
    {
        Globals::gData.removeTabById(id);
#if defined(__linux__)
        Globals::gHotKeys.refreshWaylandGlobalShortcuts();
#endif
        return Globals::gData.getTabs();
    }
    bool Window::stopSound(const std::uint32_t &id)
    {
        localPreviewOverrideIds->erase(id);
        auto remoteSoundId = findRemoteSoundId(groupedSounds, id);
        auto status = Globals::gAudio.stop(id);
        if (remoteSoundId)
        {
            Globals::gAudio.stop(*remoteSoundId);
            groupedSounds->erase(id);
            ignoredRemoteIds->erase(*remoteSoundId);
        }

        if (!hasAnyNonPreviewPlayingSound())
        {
            onAllSoundsFinished();
        }
        else
        {
            if (!hasAnyUnpausedRemoteSound())
            {
                setPlaybackEffectsActive(*this, false);
            }
#if defined(__linux__)
            if (!hasAnyRemotePlayingSound() && Globals::gAudioBackend &&
                Globals::gAudioBackend->currentlyPassedThrough().empty())
            {
                Globals::gAudioBackend->stopSoundInput();
            }
#endif
        }

        return status;
    }
    void Window::stopSounds([[maybe_unused]] bool sync, bool includePassthrough)
    {
        Globals::gAudio.stopAll();

        groupedSounds->clear();
        ignoredRemoteIds->clear();
        localPreviewOverrideIds->clear();

#if defined(__linux__)
        if (Globals::gAudioBackend)
        {
            if ((includePassthrough || Globals::gAudioBackend->currentlyPassedThrough().empty()) &&
                !Globals::gAudioBackend->stopSoundInput())
            {
                onError(Enums::ErrorCode::FailedToMoveBack);
            }
            if (includePassthrough && !Globals::gAudioBackend->stopAllPassthrough())
            {
                onError(Enums::ErrorCode::FailedToMoveBackPassthrough);
            }
        }
#endif
        onAllSoundsFinished();
    }
    std::optional<Sound> Window::setCustomLocalVolume(const std::uint32_t &id, const std::optional<int> &localVolume)
    {
        auto sound = Globals::gData.getSound(id);
        if (sound)
        {
            sound->get().localVolume = localVolume;
            Globals::gAudio.updatePlayingVolumes(sound->get().id);
            return *sound;
        }

        Fancy::fancy.logTime().failure() << "Failed to set custom local volume for sound " << id
                                         << ", sound does not exist" << std::endl;
        onError(Enums::ErrorCode::FailedToSetCustomVolume);
        return std::nullopt;
    }
    std::optional<Sound> Window::setCustomRemoteVolume(const std::uint32_t &id, const std::optional<int> &remoteVolume)
    {
        auto sound = Globals::gData.getSound(id);
        if (sound)
        {
            sound->get().remoteVolume = remoteVolume;
            Globals::gAudio.updatePlayingVolumes(sound->get().id);
            return *sound;
        }

        Fancy::fancy.logTime().failure() << "Failed to set custom remote volume for sound " << id
                                         << ", sound does not exist" << std::endl;
        onError(Enums::ErrorCode::FailedToSetCustomVolume);
        return std::nullopt;
    }
    Settings Window::changeSettings(Settings settings)
    {
        auto oldSettings = Globals::gSettings;
        std::set<std::string> seenOutputs;
        settings.outputs.erase(
            std::remove_if(settings.outputs.begin(), settings.outputs.end(),
                           [&](const auto &output) { return output.empty() || !seenOutputs.insert(output).second; }),
            settings.outputs.end());

        std::set<std::string> seenDisabled;
        settings.disabledApplications.erase(
            std::remove_if(settings.disabledApplications.begin(), settings.disabledApplications.end(),
                           [&](const auto &application) {
                               return application.empty() || !seenDisabled.insert(application).second;
                           }),
            settings.disabledApplications.end());

        if (!settings.allowMultipleOutputs && settings.outputs.size() > 1)
        {
            Fancy::fancy.logTime().warning() << "Allow Multiple Outputs is off but got multiple output apps, "
                                                "falling back to first output in list"
                                             << std::endl;

            settings.outputs = {settings.outputs.front()};
        }

        if (settings.rememberApplications)
        {
            if (settings.disabledApplications.empty() && !oldSettings.disabledApplications.empty())
            {
                settings.disabledApplications = oldSettings.disabledApplications;
            }

            if (!settings.useAsDefaultDevice && !oldSettings.useAsDefaultDevice &&
                settings.outputs != oldSettings.outputs)
            {
                for (const auto &oldOutput : oldSettings.outputs)
                {
                    if (std::find(settings.outputs.begin(), settings.outputs.end(), oldOutput) ==
                            settings.outputs.end() &&
                        std::find(settings.disabledApplications.begin(), settings.disabledApplications.end(),
                                  oldOutput) == settings.disabledApplications.end())
                    {
                        settings.disabledApplications.emplace_back(oldOutput);
                    }
                }

                settings.disabledApplications.erase(
                    std::remove_if(settings.disabledApplications.begin(), settings.disabledApplications.end(),
                                   [&](const auto &application) {
                                       return std::find(settings.outputs.begin(), settings.outputs.end(),
                                                        application) != settings.outputs.end();
                                   }),
                    settings.disabledApplications.end());
            }

            if (settings.rememberedApplications.empty() && !oldSettings.rememberedApplications.empty())
            {
                settings.rememberedApplications = oldSettings.rememberedApplications;
            }

#if defined(__linux__)
            if (Globals::gAudioBackend &&
                (settings.outputs != oldSettings.outputs ||
                 settings.rememberApplications != oldSettings.rememberApplications))
            {
                for (const auto &output : settings.outputs)
                {
                    if (auto app = Globals::gAudioBackend->getRecordingApp(output))
                    {
                        settings.rememberedApplications[app->application] = app->name;
                    }
                    else if (settings.rememberedApplications.find(output) == settings.rememberedApplications.end())
                    {
                        settings.rememberedApplications[output] = output;
                    }
                }
            }
#endif
        }
        if (!settings.rememberApplications)
        {
            settings.disabledApplications.clear();
            settings.rememberedApplications.clear();
        }
        Globals::gSettings = settings;

        if ((settings.localVolume != oldSettings.localVolume || settings.remoteVolume != oldSettings.remoteVolume ||
             settings.localMuted != oldSettings.localMuted || settings.remoteMuted != oldSettings.remoteMuted ||
             settings.normalizeVolume != oldSettings.normalizeVolume ||
             settings.normalizeTargetDb != oldSettings.normalizeTargetDb))
        {
            Globals::gAudio.updatePlayingVolumes();
        }

#if defined(__linux__)
        if (settings.audioBackend != oldSettings.audioBackend)
        {
            stopSounds(true);

            if (Globals::gAudioBackend)
            {
                Globals::gAudioBackend->destroy();
            }

            Globals::gAudioBackend = AudioBackend::createInstance(settings.audioBackend);
            Globals::gAudio.setup();
            if (Globals::gAudioBackend && settings.useAsDefaultDevice && !Globals::gAudioBackend->useAsDefault())
            {
                onError(Enums::ErrorCode::FailedToSetDefaultSource);
            }
        }
        if (Globals::gAudioBackend)
        {
            if (hasAnyUnpausedRemoteSound())
            {
                if (settings.muteDuringPlayback && !oldSettings.muteDuringPlayback)
                {
                    if (!Globals::gAudioBackend->muteInput(true))
                    {
                        onError(Enums::ErrorCode::FailedToMute);
                    }
                }
                else if (!settings.muteDuringPlayback && oldSettings.muteDuringPlayback)
                {
                    if (!Globals::gAudioBackend->muteInput(false))
                    {
                        onError(Enums::ErrorCode::FailedToMute);
                    }
                }
            }
            if (!settings.useAsDefaultDevice && oldSettings.useAsDefaultDevice)
            {
                if (!Globals::gAudioBackend->stopSoundInput())
                {
                    onError(Enums::ErrorCode::FailedToMoveBack);
                }
                if (!Globals::gAudioBackend->revertDefault())
                {
                    onError(Enums::ErrorCode::FailedToRevertDefaultSource);
                }
            }
            else if (settings.useAsDefaultDevice && !oldSettings.useAsDefaultDevice)
            {
                settings.outputs.clear();
                Globals::gSettings.outputs.clear();
                if (!Globals::gAudioBackend->stopSoundInput())
                {
                    onError(Enums::ErrorCode::FailedToMoveBack);
                }
                if (!Globals::gAudioBackend->useAsDefault())
                {
                    onError(Enums::ErrorCode::FailedToSetDefaultSource);
                }
                const bool hasActiveRemoteRoute =
                    hasAnyRemotePlayingSound() || !Globals::gAudioBackend->currentlyPassedThrough().empty();
                if (hasActiveRemoteRoute && !inputSoundToActiveRecordingApps())
                {
                    onError(Enums::ErrorCode::FailedToMoveToSink);
                }
            }
            if (!settings.useAsDefaultDevice && settings.outputs != oldSettings.outputs)
            {
                if (!Globals::gAudioBackend->stopSoundInput())
                {
                    onError(Enums::ErrorCode::FailedToMoveBack);
                }

                const bool hasActiveRemoteRoute =
                    hasAnyRemotePlayingSound() || !Globals::gAudioBackend->currentlyPassedThrough().empty();
                for (const auto &outputApp : settings.outputs)
                {
                    if (!settings.outputs.empty() && hasActiveRemoteRoute)
                    {
                        if (!Globals::gAudioBackend->inputSoundTo(Globals::gAudioBackend->getRecordingApp(outputApp)))
                        {
                            onError(Enums::ErrorCode::FailedToMoveToSink);
                        }
                    }
                }
            }
        }
#elif defined(_WIN32)
        if (Globals::gWinSound)
        {
            if (hasAnyUnpausedRemoteSound())
            {
                if (settings.muteDuringPlayback && !oldSettings.muteDuringPlayback)
                {
                    if (Globals::gWinSound->getMic())
                    {
                        if (!Globals::gWinSound->getMic()->mute(true))
                        {
                            onError(Enums::ErrorCode::FailedToMute);
                        }
                    }
                }
                else if (!settings.muteDuringPlayback && oldSettings.muteDuringPlayback)
                {
                    if (Globals::gWinSound->getMic())
                    {
                        if (!Globals::gWinSound->getMic()->mute(false))
                        {
                            onError(Enums::ErrorCode::FailedToMute);
                        }
                    }
                }
            }
        }
#endif
#if defined(__linux__)
        if (settings.stopHotkey != oldSettings.stopHotkey || settings.randomHotkey != oldSettings.randomHotkey)
        {
            Globals::gHotKeys.refreshWaylandGlobalShortcuts();
        }
#endif
        return Globals::gSettings;
    }
    void Window::onHotKeyReceived([[maybe_unused]] const std::vector<int> &keys)
    {
        Globals::gHotKeys.shouldNotify(false);
    }
    std::optional<Tab> Window::refreshTab(const std::uint32_t &id)
    {
        auto tab = Globals::gData.getTab(id);
        if (tab)
        {
            tab->sounds = getTabContent(*tab);
            auto newTab = Globals::gData.setTab(id, *tab);
            if (newTab)
            {
#if defined(__linux__)
                Globals::gHotKeys.refreshWaylandGlobalShortcuts();
#endif
                return newTab;
            }
        }
        Fancy::fancy.logTime().failure() << "Failed to refresh tab " << id << " tab does not exist" << std::endl;
        onError(Enums::ErrorCode::TabDoesNotExist);
        return std::nullopt;
    }
    std::optional<Tab> Window::setSortMode(const std::uint32_t &id, Enums::SortMode sortMode)
    {
        auto tab = Globals::gData.getTab(id);
        if (tab)
        {
            tab->sortMode = sortMode;
            tab->sounds = getTabContent(*tab);
            auto newTab = Globals::gData.setTab(id, *tab);
            if (newTab)
            {
#if defined(__linux__)
                Globals::gHotKeys.refreshWaylandGlobalShortcuts();
#endif
                return newTab;
            }
        }

        Fancy::fancy.logTime().failure() << "Failed to change sortMode for tab " << id << " tab does not exist"
                                         << std::endl;
        onError(Enums::ErrorCode::TabDoesNotExist);
        return std::nullopt;
    }
    std::optional<Tab> Window::reorderTabSounds(const std::uint32_t &tabId,
                                                const std::vector<std::uint32_t> &orderedIds)
    {
        auto tab = Globals::gData.getTab(tabId);
        if (tab)
        {
            std::unordered_map<std::uint32_t, std::size_t> indexById;
            indexById.reserve(tab->sounds.size());
            for (std::size_t i = 0; i < tab->sounds.size(); ++i)
            {
                indexById.emplace(tab->sounds[i].id, i);
            }

            std::vector<Sound> reordered;
            reordered.reserve(tab->sounds.size());
            std::unordered_set<std::uint32_t> placed;
            placed.reserve(orderedIds.size());

            for (const auto id : orderedIds)
            {
                const auto it = indexById.find(id);
                if (it != indexById.end() && placed.insert(id).second)
                {
                    reordered.emplace_back(tab->sounds[it->second]);
                }
            }
            for (const auto &s : tab->sounds)
            {
                if (placed.find(s.id) == placed.end())
                {
                    reordered.emplace_back(s);
                }
            }

            tab->sounds = std::move(reordered);
            tab->sortMode = Enums::SortMode::Custom;
            auto newTab = Globals::gData.setTab(tabId, *tab);
            if (newTab)
            {
#if defined(__linux__)
                Globals::gHotKeys.refreshWaylandGlobalShortcuts();
#endif
                return newTab;
            }
        }

        Fancy::fancy.logTime().failure() << "Failed to reorder sounds for tab " << tabId << " tab does not exist"
                                         << std::endl;
        onError(Enums::ErrorCode::TabDoesNotExist);
        return std::nullopt;
    }
    std::optional<Sound> Window::setHotkey(const std::uint32_t &id, const std::vector<int> &hotkeys)
    {
        auto sound = Globals::gData.getSound(id);
        if (sound)
        {
            sound->get().hotkeys = hotkeys;
#if defined(__linux__)
            Globals::gHotKeys.refreshWaylandGlobalShortcuts();
#endif
            return sound->get();
        }
        Fancy::fancy.logTime().failure() << "Failed to set hotkey for sound " << id << ", sound does not exist"
                                         << std::endl;
        onError(Enums::ErrorCode::FailedToSetHotkey);
        return std::nullopt;
    }
    std::vector<Tab> Window::changeTabOrder(const std::vector<int> &newOrder)
    {
        std::vector<Tab> newTabs;
        newTabs.reserve(newOrder.size());

        for (auto tabId : newOrder)
        {
            if (auto tab = Globals::gData.getTab(tabId))
            {
                newTabs.emplace_back(std::move(*tab));
            }
        }
        Globals::gData.setTabs(newTabs);
        return Globals::gData.getTabs();
    }
#if defined(__linux__)
    std::vector<std::shared_ptr<IconRecordingApp>> Window::getOutputs()
    {
        //* The frontend only uses the stream name and should only show multiple streams that belong to one application
        //* once. The backend (gPulse.getRecordingStreams()) will work with multiple instances, so we need to filter out
        //* duplicates here.

        std::vector<std::shared_ptr<IconRecordingApp>> uniqueStreams;

        if (Globals::gAudioBackend)
        {
            auto streams = Globals::gAudioBackend->getRecordingApps();
            for (auto &stream : streams)
            {
                if (!stream || isInternalAudioApp(stream->application) || isInternalAudioApp(stream->name))
                {
                    continue;
                }

                auto item = std::find_if(std::begin(uniqueStreams), std::end(uniqueStreams), [&](const auto &_stream) {
                    return stream->application == _stream->application;
                });
                if (item == std::end(uniqueStreams))
                {
                    auto iconStream = std::make_shared<IconRecordingApp>(*stream);
                    if (Globals::gSettings.rememberApplications)
                    {
                        Globals::gSettings.rememberedApplications[iconStream->application] = iconStream->name;
                    }
                    if (Globals::gIcons)
                    {
                        int pid = 0;
                        if (auto pulseApp = std::dynamic_pointer_cast<PulseRecordingApp>(stream); pulseApp)
                        {
                            pid = static_cast<int>(pulseApp->pid);
                        }
                        else if (auto pipeWireApp = std::dynamic_pointer_cast<PipeWireRecordingApp>(stream);
                                 pipeWireApp)
                        {
                            pid = static_cast<int>(pipeWireApp->pid);
                        }

                        if (auto icon = Soundux::Globals::gIcons->getIconForApp(pid, iconStream->application,
                                                                                iconStream->name))
                        {
                            iconStream->appIcon = *icon;
                        }
                    }

                    uniqueStreams.emplace_back(iconStream);
                }
            }
        }

        if (Globals::gSettings.rememberApplications)
        {
            for (const auto &application : Globals::gSettings.outputs)
            {
                auto item = std::find_if(std::begin(uniqueStreams), std::end(uniqueStreams),
                                         [&](const auto &_stream) { return application == _stream->application; });
                if (item != std::end(uniqueStreams))
                {
                    continue;
                }

                RecordingApp remembered;
                remembered.application = application;
                if (auto rememberedName = Globals::gSettings.rememberedApplications.find(application);
                    rememberedName != Globals::gSettings.rememberedApplications.end())
                {
                    remembered.name = rememberedName->second;
                }
                else
                {
                    remembered.name = application;
                }

                auto iconStream = std::make_shared<IconRecordingApp>(remembered);
                iconStream->isActive = false;
                if (Globals::gIcons)
                {
                    if (auto icon = Soundux::Globals::gIcons->getIconForApp(0, iconStream->application,
                                                                            iconStream->name))
                    {
                        iconStream->appIcon = *icon;
                    }
                }
                uniqueStreams.emplace_back(iconStream);
            }
        }

        return uniqueStreams;
    }
    std::vector<std::shared_ptr<IconPlaybackApp>> Window::getPlayback()
    {
        std::vector<std::shared_ptr<IconPlaybackApp>> uniqueStreams;

        if (Globals::gAudioBackend)
        {
            auto streams = Globals::gAudioBackend->getPlaybackApps();

            for (auto &stream : streams)
            {
                if (!stream || isInternalAudioApp(stream->application) || isInternalAudioApp(stream->name))
                {
                    continue;
                }

                auto item = std::find_if(std::begin(uniqueStreams), std::end(uniqueStreams), [&](const auto &_stream) {
                    return stream->application == _stream->application;
                });
                if (item == std::end(uniqueStreams))
                {
                    auto iconStream = std::make_shared<IconPlaybackApp>(*stream);

                    if (Globals::gIcons)
                    {
                        int pid = 0;
                        if (auto pulseApp = std::dynamic_pointer_cast<PulsePlaybackApp>(stream); pulseApp)
                        {
                            pid = static_cast<int>(pulseApp->pid);
                        }
                        else if (auto pipeWireApp = std::dynamic_pointer_cast<PipeWirePlaybackApp>(stream); pipeWireApp)
                        {
                            pid = static_cast<int>(pipeWireApp->pid);
                        }

                        if (auto icon = Soundux::Globals::gIcons->getIconForApp(pid, iconStream->application,
                                                                                iconStream->name))
                        {
                            iconStream->appIcon = *icon;
                        }
                    }

                    uniqueStreams.emplace_back(iconStream);
                }
            }
        }

        return uniqueStreams;
    }
    bool Window::startPassthrough(const std::string &name)
    {
        if (!Globals::gAudioBackend)
        {
            return false;
        }

        bool success = false;
        if (Globals::gSettings.useAsDefaultDevice)
        {
            success = true;
            if (!inputSoundToActiveRecordingApps())
            {
                onError(Enums::ErrorCode::FailedToMoveToSink);
                success = false;
            }
            if (success && !Globals::gAudioBackend->passthroughFrom(Globals::gAudioBackend->getPlaybackApp(name)))
            {
                success = false;
            }
        }
        else if (!Globals::gSettings.outputs.empty())
        {
            bool anyInputLinked = false;
            for (const auto &outputApp : Globals::gSettings.outputs)
            {
                if (Globals::gAudioBackend->inputSoundTo(Globals::gAudioBackend->getRecordingApp(outputApp)))
                {
                    anyInputLinked = true;
                }
                else
                {
                    onError(Enums::ErrorCode::FailedToMoveToSink);
                }
            }

            if (anyInputLinked &&
                Globals::gAudioBackend->passthroughFrom(Globals::gAudioBackend->getPlaybackApp(name)))
            {
                success = true;
            }
        }

        if (!success)
        {
            if (!hasAnyRemotePlayingSound() && Globals::gAudioBackend->currentlyPassedThrough().empty())
            {
                Globals::gAudioBackend->stopSoundInput();
            }
            onError(Enums::ErrorCode::FailedToStartPassthrough);
        }

        return success;
    }
    void Window::stopPassthrough(const std::string &name)
    {
        if (Globals::gAudioBackend)
        {
            if (!Globals::gAudioBackend->stopPassthrough(name))
            {
                onError(Enums::ErrorCode::FailedToMoveBackPassthrough);
            }

            if (!hasAnyRemotePlayingSound() && Globals::gAudioBackend->currentlyPassedThrough().empty())
            {
                if (!Globals::gAudioBackend->stopSoundInput())
                {
                    onError(Enums::ErrorCode::FailedToMoveBack);
                }
            }
        }
    }
#else
    std::vector<AudioDevice> Window::getOutputs()
    {
        return Globals::gAudio.getAudioDevices();
    }
#endif
    void Window::onSoundFinished(const PlayingSound &sound)
    {
        bool wasRemote = false;
        {
            auto ignored = ignoredRemoteIds.scoped();
            if (auto it = ignored->find(sound.id); it != ignored->end())
            {
                ignored->erase(it);
                wasRemote = true;
            }
        }
        if (!wasRemote)
        {
            wasRemote = isGroupedRemoteSound(sound.id);
        }

        {
            auto scoped = groupedSounds.scoped();
            if (auto it = scoped->find(sound.id); it != scoped->end())
            {
                scoped->erase(it);
            }
            else if (wasRemote)
            {
                for (auto it = scoped->begin(); it != scoped->end(); ++it)
                {
                    if (it->second == sound.id)
                    {
                        scoped->erase(it);
                        break;
                    }
                }
            }
        }

        if (!sound.isPreview)
        {
            if (!hasAnyNonPreviewPlayingSound())
            {
                onAllSoundsFinished();
            }
            else
            {
                if (!hasAnyUnpausedRemoteSound())
                {
                    setPlaybackEffectsActive(*this, false);
                }
#if defined(__linux__)
                if (!hasAnyRemotePlayingSound() && Globals::gAudioBackend &&
                    Globals::gAudioBackend->currentlyPassedThrough().empty())
                {
                    Globals::gAudioBackend->stopSoundInput();
                }
#endif
            }
        }

        bool wasLocalPreviewOverride = false;
        {
            auto scopedPreview = localPreviewOverrideIds.scoped();
            wasLocalPreviewOverride = (scopedPreview->erase(sound.id) > 0);
        }

        if (!sound.isPreview && !wasLocalPreviewOverride && !wasRemote &&
            Globals::gSettings.sequenceMode != Enums::SequenceMode::Single)
        {
            std::vector<Sound> list;
            if (Globals::gData.isOnFavorites)
            {
                list = Globals::gData.getFavorites();
            }
            else
            {
                for (const auto &tab : Globals::gData.getTabs())
                {
                    auto found = std::find_if(tab.sounds.begin(), tab.sounds.end(),
                                              [&](const Sound &s) { return s.id == sound.sound.id; });
                    if (found != tab.sounds.end())
                    {
                        list = tab.sounds;
                        break;
                    }
                }
            }

            if (!list.empty())
            {
                auto it = std::find_if(list.begin(), list.end(),
                                       [&](const Sound &s) { return s.id == sound.sound.id; });
                if (it != list.end())
                {
                    const auto idx = static_cast<std::size_t>(std::distance(list.begin(), it));
                    std::optional<std::uint32_t> nextId;
                    if (Globals::gSettings.sequenceMode == Enums::SequenceMode::PlayNext)
                    {
                        if (idx + 1 < list.size())
                        {
                            nextId = list[idx + 1].id;
                        }
                    }
                    else if (Globals::gSettings.sequenceMode == Enums::SequenceMode::LoopTab)
                    {
                        nextId = list[(idx + 1) % list.size()].id;
                    }

                    if (nextId)
                    {
                        schedulePlaySound(*nextId);
                    }
                }
            }
        }
    }
    void Window::schedulePlaySound(std::uint32_t soundId)
    {
        Globals::gQueue.push_unique(soundId, [soundId] {
            if (Globals::gGui)
            {
                if (auto pSound = Globals::gGui->playSound(soundId))
                {
                    Globals::gGui->onSoundPlayed(*pSound);
                }
            }
        });
    }
    void Window::onAllSoundsFinished()
    {
        if (!Globals::gSettings.pushToTalkKeys.empty())
        {
            Globals::gHotKeys.releaseKeys(Globals::gSettings.pushToTalkKeys);
        }

#if defined(__linux__)
        if (Globals::gAudioBackend)
        {
            if (Globals::gSettings.muteDuringPlayback)
            {
                if (!Globals::gAudioBackend->muteInput(false))
                {
                    onError(Enums::ErrorCode::FailedToMute);
                }
            }
            if (Globals::gAudioBackend->currentlyPassedThrough().empty())
            {
                if (!Globals::gAudioBackend->stopSoundInput())
                {
                    onError(Enums::ErrorCode::FailedToMoveBack);
                }
            }
        }
#elif defined(_WIN32)
        if (Globals::gSettings.muteDuringPlayback)
        {
            if (Globals::gWinSound && Globals::gWinSound->getMic())
            {
                if (!Globals::gWinSound->getMic()->mute(false))
                {
                    onError(Enums::ErrorCode::FailedToMute);
                }
            }
        }
#endif
    }
    void Window::onSoundPlayed(const PlayingSound &sound)
    {
        if (sound.isPreview)
        {
            return;
        }
        const auto groupedCopy = groupedSounds.copy();
        if (!isRemoteSound(sound, groupedCopy))
        {
            return;
        }
        if (!Globals::gSettings.pushToTalkKeys.empty())
        {
            Globals::gHotKeys.pressKeys(Globals::gSettings.pushToTalkKeys);
        }
    }
    void Window::setIsOnFavorites(bool state)
    {
        Globals::gData.isOnFavorites = state;
    }
    bool Window::deleteSound(const std::uint32_t &id)
    {
        auto sound = Globals::gData.getSound(id);
        if (sound)
        {
            if (!Helpers::deleteFile(sound->get().path, Globals::gSettings.deleteToTrash))
            {
                onError(Enums::ErrorCode::FailedToDelete);
                return false;
            }
            return true;
        }

        Fancy::fancy.logTime().failure() << "Sound " << id << " not found" << std::endl;
        onError(Enums::ErrorCode::SoundNotFound);
        return false;
    }
    std::optional<PlayingSound> Window::playRandomSound()
    {
        std::vector<Sound> pool;
        if (Globals::gData.isOnFavorites)
        {
            pool = Globals::gData.getFavorites();
        }
        else if (auto tab = Globals::gData.getTab(Globals::gSettings.selectedTab))
        {
            pool = tab->sounds;
        }

        if (pool.empty())
        {
            return std::nullopt;
        }

        static std::uint32_t lastRandomId = 0;
        std::size_t chosen = 0;
        if (pool.size() > 1)
        {
            static std::mt19937 rng{std::random_device{}()};
            std::uniform_int_distribution<std::size_t> dist(0, pool.size() - 1);
            for (int attempt = 0; attempt < 5; ++attempt)
            {
                chosen = dist(rng);
                if (pool[chosen].id != lastRandomId)
                {
                    break;
                }
            }
        }

        lastRandomId = pool[chosen].id;
        return playSound(lastRandomId);
    }

    bool Window::renameSound(std::uint32_t id, const std::string &newBaseName)
    {
        if (newBaseName.empty() || newBaseName == "." || newBaseName == ".." ||
            newBaseName.find('/') != std::string::npos || newBaseName.find('\\') != std::string::npos)
        {
            return false;
        }

        auto sound = Globals::gData.getSound(id);
        if (!sound)
        {
            return false;
        }

        const std::filesystem::path oldPath(sound->get().path);
        const std::filesystem::path newPath =
            oldPath.parent_path() / (newBaseName + oldPath.extension().u8string());

        if (newPath == oldPath)
        {
            return true;
        }

        std::error_code ec;
        if (std::filesystem::exists(newPath, ec) || ec)
        {
            return false;
        }

        std::filesystem::rename(oldPath, newPath, ec);
        if (ec)
        {
            Fancy::fancy.logTime().failure()
                << "Failed to rename " << oldPath << " to " << newPath << ": " << ec.message() << std::endl;
            return false;
        }

        sound->get().name = newBaseName;
        sound->get().path = newPath.u8string();
        return true;
    }

    std::optional<std::uint32_t> Window::transferSoundToTab(std::uint32_t soundId, std::uint32_t targetTabId,
                                                            bool copyOnly)
    {
        auto soundOpt = Globals::gData.getSound(soundId);
        auto targetTab = Globals::gData.getTab(targetTabId);
        if (!soundOpt || !targetTab)
        {
            return std::nullopt;
        }

        const Sound snapshot = soundOpt->get();
        std::optional<std::uint32_t> sourceTabId;
        for (const auto &t : Globals::gData.getTabs())
        {
            if (std::any_of(t.sounds.begin(), t.sounds.end(), [&](const Sound &s) { return s.id == soundId; }))
            {
                sourceTabId = t.id;
                break;
            }
        }

        if (!copyOnly && sourceTabId && *sourceTabId == targetTabId)
        {
            return std::nullopt;
        }

        const std::filesystem::path srcPath(snapshot.path);
        const std::filesystem::path destDir(targetTab->path);
        std::error_code ec;
        if (!std::filesystem::exists(srcPath, ec) || ec || !std::filesystem::is_directory(destDir, ec) || ec)
        {
            return std::nullopt;
        }

        const std::string stem = srcPath.stem().u8string();
        const std::string ext = srcPath.extension().u8string();
        std::filesystem::path destPath = destDir / (stem + ext);
        for (int n = 2; n < 10000 && std::filesystem::exists(destPath, ec); ++n)
        {
            destPath = destDir / (stem + " (" + std::to_string(n) + ")" + ext);
        }

        ec.clear();
        if (copyOnly)
        {
            std::filesystem::copy_file(srcPath, destPath, ec);
            if (ec)
            {
                Fancy::fancy.logTime().failure()
                    << "Failed to copy " << srcPath << " to " << destPath << ": " << ec.message() << std::endl;
                return std::nullopt;
            }
        }
        else
        {
            std::filesystem::rename(srcPath, destPath, ec);
            if (ec)
            {
                // Cross-filesystem move fallback: copy then remove original
                ec.clear();
                std::filesystem::copy_file(srcPath, destPath, ec);
                if (ec)
                {
                    Fancy::fancy.logTime().failure()
                        << "Failed to move " << srcPath << " to " << destPath << ": " << ec.message() << std::endl;
                    return std::nullopt;
                }
                std::error_code rmEc;
                if (!std::filesystem::remove(srcPath, rmEc) || rmEc)
                {
                    std::error_code cleanEc;
                    std::filesystem::remove(destPath, cleanEc);
                    Fancy::fancy.logTime().failure()
                        << "Failed to remove source after cross-device move: " << srcPath << std::endl;
                    return std::nullopt;
                }
            }
        }

        if (!copyOnly && sourceTabId)
        {
            refreshTab(*sourceTabId);
        }
        refreshTab(targetTabId);

        std::optional<std::uint32_t> newId;
        if (auto refreshedTarget = Globals::gData.getTab(targetTabId))
        {
            const std::string destStr = destPath.u8string();
            for (const auto &s : refreshedTarget->sounds)
            {
                std::error_code eqEc;
                if (s.path == destStr || std::filesystem::equivalent(s.path, destPath, eqEc))
                {
                    newId = s.id;
                    break;
                }
            }
        }

        if (newId)
        {
            if (auto newSound = Globals::gData.getSound(*newId))
            {
                newSound->get().localVolume = snapshot.localVolume;
                newSound->get().remoteVolume = snapshot.remoteVolume;
                newSound->get().startMs = snapshot.startMs;
                newSound->get().endMs = snapshot.endMs;
                newSound->get().loudnessDb = snapshot.loudnessDb;
                if (!copyOnly)
                {
                    newSound->get().hotkeys = snapshot.hotkeys;
                    if (snapshot.isFavorite)
                    {
                        Globals::gData.markFavorite(*newId, true);
                    }
                    if (!snapshot.hotkeys.empty())
                    {
                        Globals::gHotKeys.refreshWaylandGlobalShortcuts();
                    }
                }
            }
        }

        return newId;
    }

    bool Window::setSoundTrim(std::uint32_t id, std::optional<std::uint64_t> startMs, std::optional<std::uint64_t> endMs)
    {
        auto sound = Globals::gData.getSound(id);
        if (!sound)
        {
            return false;
        }

        if (startMs && *startMs == 0)
        {
            startMs = std::nullopt;
        }
        if (endMs && *endMs == 0)
        {
            endMs = std::nullopt;
        }
        if (endMs && startMs && *endMs <= *startMs)
        {
            return false;
        }

        sound->get().startMs = startMs;
        sound->get().endMs = endMs;
        return true;
    }

    bool Window::toggleSoundPlayback()
    {
        const auto playing = Globals::gAudio.getPlayingSounds();
        std::set<std::uint32_t> remoteIds;
        for (const auto &[local, remote] : groupedSounds.copy())
        {
            remoteIds.insert(remote);
        }

        bool shouldPause = false;
        for (const auto &sound : playing)
        {
            if (sound.isPreview || remoteIds.find(sound.id) != remoteIds.end())
            {
                continue;
            }
            if (!sound.paused)
            {
                shouldPause = true;
                break;
            }
        }

        for (const auto &sound : playing)
        {
            if (sound.isPreview || remoteIds.find(sound.id) != remoteIds.end())
            {
                continue;
            }

            if (shouldPause)
            {
                pauseSound(sound.id);
            }
            else
            {
                resumeSound(sound.id);
            }
        }

        return shouldPause;
    }
#if defined(__linux__)
    IconRecordingApp::IconRecordingApp(const RecordingApp &base)
    {
        name = base.name;
        application = base.application;
    }
    IconPlaybackApp::IconPlaybackApp(const PlaybackApp &base)
    {
        name = base.name;
        application = base.application;
    }
#endif
} // namespace Soundux::Objects
