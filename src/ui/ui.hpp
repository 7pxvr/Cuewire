#pragma once
#include <core/objects/settings.hpp>
#include <helper/audio/audio.hpp>
#if defined(__linux__)
#include <helper/audio/linux/backend.hpp>
#endif
#include <atomic>
#include <functional>
#include <cstdint>
#include <queue>
#include <set>
#include <string>
#include <var_guard.hpp>

namespace Soundux
{
    namespace Objects
    {
#if defined(__linux__)
        struct IconRecordingApp : public RecordingApp
        {
            std::string appIcon;
            bool isActive = true;
            IconRecordingApp(const RecordingApp &);
            ~IconRecordingApp() override = default;
        };
        struct IconPlaybackApp : public PlaybackApp
        {
            std::string appIcon;
            IconPlaybackApp(const PlaybackApp &);
            ~IconPlaybackApp() override = default;
        };
#endif

        class Window
        {
            friend class Hotkeys;

          protected:
            sxl::var_guard<std::map<std::uint32_t, std::uint32_t>> groupedSounds;
            sxl::var_guard<std::set<std::uint32_t>> ignoredRemoteIds;
            sxl::var_guard<std::set<std::uint32_t>> localPreviewOverrideIds;

            struct
            {
                std::string exit;
                std::string hide;
                std::string show;
                std::string settings;
                std::string tabHotkeys;
                std::string muteDuringPlayback;
            } translations;

          protected:
            virtual void onAllSoundsFinished();
            virtual void schedulePlaySound(std::uint32_t soundId);
            bool isGroupedRemoteSound(std::uint32_t playingId);
            bool hasAnyUnpausedRemoteSound(std::optional<std::uint32_t> ignoreId = std::nullopt) const;
            bool hasAnyRemotePlayingSound() const;
            bool hasAnyNonPreviewPlayingSound() const;

          protected:
            virtual std::vector<Sound> getTabContent(const Tab &) const;

#if defined(__linux__)
            virtual std::vector<std::shared_ptr<IconRecordingApp>> getOutputs();
            virtual std::vector<std::shared_ptr<IconPlaybackApp>> getPlayback();
#else
            virtual std::vector<AudioDevice> getOutputs();
#endif

          protected:
            virtual void setIsOnFavorites(bool);
            virtual Settings changeSettings(Settings);
            virtual bool deleteSound(const std::uint32_t &);

#if defined(__linux__)
            void stopPassthrough(const std::string &);
            virtual bool startPassthrough(const std::string &);
#endif

          protected:
            virtual std::vector<Tab> addTab();
            virtual std::vector<Tab> addTabFromPath(const std::string &);
            virtual std::vector<Tab> removeTab(const std::uint32_t &);
            virtual std::optional<Tab> refreshTab(const std::uint32_t &);
            virtual std::vector<Tab> changeTabOrder(const std::vector<int> &);
            virtual std::optional<Tab> setSortMode(const std::uint32_t &, Enums::SortMode);
            virtual std::optional<Tab> reorderTabSounds(const std::uint32_t &tabId,
                                                        const std::vector<std::uint32_t> &orderedIds);

          protected:
            virtual bool toggleSoundPlayback();
            virtual void stopSounds(bool sync = false, bool includePassthrough = true);
            virtual bool stopSound(const std::uint32_t &);

          protected:
            virtual std::optional<PlayingSound> playSound(const std::uint32_t &);
            virtual std::optional<PlayingSound> playSound(const std::uint32_t &,
                                                          std::optional<Enums::PlaybackMode> modeOverride);
            virtual std::optional<PlayingSound> playRandomSound();
            virtual std::optional<PlayingSound> pauseSound(const std::uint32_t &);
            virtual std::optional<PlayingSound> resumeSound(const std::uint32_t &);
            virtual std::optional<PlayingSound> repeatSound(const std::uint32_t &, bool);
            virtual std::optional<PlayingSound> seekSound(const std::uint32_t &, std::uint64_t);

            virtual std::optional<Sound> setHotkey(const std::uint32_t &, const std::vector<int> &);
            virtual std::optional<Sound> setCustomLocalVolume(const std::uint32_t &, const std::optional<int> &);
            virtual std::optional<Sound> setCustomRemoteVolume(const std::uint32_t &, const std::optional<int> &);
            virtual bool renameSound(std::uint32_t id, const std::string &newBaseName);
            virtual std::optional<std::uint32_t> transferSoundToTab(std::uint32_t soundId, std::uint32_t targetTabId,
                                                                    bool copyOnly);
            virtual bool setSoundTrim(std::uint32_t id, std::optional<std::uint64_t> startMs,
                                      std::optional<std::uint64_t> endMs);

          public:
            virtual ~Window();
            virtual void setup();
            virtual void show() = 0;
            virtual void mainLoop() = 0;

            virtual void onAdminRequired() = 0;
            virtual void onSettingsChanged() = 0;
            virtual void onSwitchOnConnectDetected(bool) = 0;
            virtual void invokeOnMainThread(std::function<void()> fn)
            {
                if (fn)
                {
                    fn();
                }
            }
            virtual void onSoundPlayed(const PlayingSound &);
            virtual void onError(const Enums::ErrorCode &) = 0;
            virtual void onSoundFinished(const PlayingSound &);
            virtual void onHotKeyReceived(const std::vector<int> &);
            virtual void onSoundProgressed(const PlayingSound &) = 0;
            virtual void onDownloadProgressed(float, const std::string &) = 0;
        };
    } // namespace Objects
} // namespace Soundux