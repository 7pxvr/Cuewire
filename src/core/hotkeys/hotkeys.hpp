#pragma once
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace Soundux
{
    namespace Objects
    {
        class Hotkeys
        {
            std::thread listener;
            std::atomic<bool> kill{false};
            std::atomic<bool> notify{false};

            mutable std::recursive_mutex keysMutex;
            std::vector<int> pressedKeys;
            std::vector<int> keysToPress;
#if defined(_WIN32)
            std::thread keyPressThread;
            std::atomic<bool> shouldPressKeys = false;
#endif

          private:
            void listen();

          public:
            ~Hotkeys()
            {
                stop();
            }
            void init();
            void stop();
            void shouldNotify(bool);
#if defined(__linux__)
            void refreshWaylandGlobalShortcuts(bool forceRegisterDefaults = false);
            bool isWaylandPortalAvailable() const;
            std::size_t waylandRegisteredShortcutCount() const;
#endif

            void triggerStopHotkey();
            void triggerRandomHotkey();
            void triggerSoundHotkey(std::uint32_t soundId);

            void onKeyUp(int);
            void onKeyDown(int);

            void pressKeys(const std::vector<int> &);
            void releaseKeys(const std::vector<int> &);

            std::string getKeyName(const int &);
            std::string getKeySequence(const std::vector<int> &);
        };
    } // namespace Objects
} // namespace Soundux
