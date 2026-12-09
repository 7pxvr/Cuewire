#pragma once
#if defined(__linux__)
#include <core/enums/enums.hpp>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace Soundux
{
    namespace Objects
    {
        struct RecordingApp
        {
            std::string name;
            std::string application;

            virtual ~RecordingApp() = default;
        };
        struct PlaybackApp
        {
            std::string name;
            std::string application;

            virtual ~PlaybackApp() = default;
        };

        class AudioBackend
        {
          protected:
            virtual bool setup() = 0;
            AudioBackend() = default;

          public:
            static std::shared_ptr<AudioBackend> createInstance(Enums::BackendType, bool allowFallback = true);

          public:
            virtual void destroy() = 0;
            virtual bool useAsDefault() = 0;
            virtual bool revertDefault() = 0;
            virtual bool muteInput(bool) = 0;

            virtual std::set<std::string> currentlyInputApps() = 0;
            virtual std::set<std::string> currentlyPassedThrough() = 0;

            virtual bool stopAllPassthrough() = 0;
            virtual bool stopPassthrough(const std::string &) = 0;
            virtual bool passthroughFrom(std::shared_ptr<PlaybackApp>) = 0;
            virtual bool setPassthroughVolume([[maybe_unused]] const std::string &app,
                                              [[maybe_unused]] float volume)
            {
                return false;
            }
            virtual bool setPassthroughMuted([[maybe_unused]] const std::string &app, [[maybe_unused]] bool muted)
            {
                return false;
            }
            virtual bool supportsPassthroughGain() const
            {
                return false;
            }
            virtual bool supportsAppCapture() const
            {
                return false;
            }
            virtual std::optional<std::string> startAppCapture([[maybe_unused]] std::shared_ptr<PlaybackApp> app)
            {
                return std::nullopt;
            }
            virtual void stopAppCapture() {}

            virtual bool stopSoundInput() = 0;
            virtual bool inputSoundTo(std::shared_ptr<RecordingApp>) = 0;

            virtual std::shared_ptr<PlaybackApp> getPlaybackApp(const std::string &) = 0;
            virtual std::shared_ptr<RecordingApp> getRecordingApp(const std::string &) = 0;

            virtual std::vector<std::shared_ptr<PlaybackApp>> getPlaybackApps() = 0;
            virtual std::vector<std::shared_ptr<RecordingApp>> getRecordingApps() = 0;

            virtual int getEventFd() const
            {
                return -1;
            }
            virtual bool processEvents()
            {
                return false;
            }
            virtual bool isConnected() const
            {
                return true;
            }
            virtual void syncActiveRoutes() {}
            virtual ~AudioBackend() = default;
        };
    } // namespace Objects
} // namespace Soundux
#endif