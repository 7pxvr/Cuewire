#include "hotkeys.hpp"
#include <core/global/globals.hpp>
#include <cstdint>

namespace Soundux
{
    namespace traits
    {
        template <typename T> struct is_pair
        {
          private:
            static std::uint8_t test(...);
            template <typename O>
            static auto test(O *) -> decltype(std::declval<O>().first, std::declval<O>().second, std::uint16_t{});

          public:
            static const bool value = sizeof(test(reinterpret_cast<T *>(0))) == sizeof(std::uint16_t);
        };
    } // namespace traits
    namespace Objects
    {
        void Hotkeys::init()
        {
            if (listener.joinable())
            {
                return;
            }
            kill = false;
            listener = std::thread([this] { listen(); });
        }
        void Hotkeys::shouldNotify(bool status)
        {
            std::lock_guard lock(keysMutex);
            pressedKeys.clear();
            notify = status;
        }
        void Hotkeys::onKeyUp(int key)
        {
            std::vector<int> recorded;
            {
                std::lock_guard lock(keysMutex);
                if (notify && !pressedKeys.empty() &&
                    std::find(pressedKeys.begin(), pressedKeys.end(), key) != pressedKeys.end())
                {
                    recorded = pressedKeys;
                    pressedKeys.clear();
                }
                else
                {
                    pressedKeys.erase(std::remove_if(pressedKeys.begin(), pressedKeys.end(),
                                                     [key](const auto &item) { return key == item; }),
                                      pressedKeys.end());
                    return;
                }
            }
            if (!recorded.empty() && Globals::gGui)
            {
                Globals::gGui->onHotKeyReceived(recorded);
            }
        }
        bool isCloseMatch(const std::vector<int> &pressedKeys, const std::vector<int> &keys)
        {
            if (pressedKeys.size() >= keys.size())
            {
                bool allMatched = true;
                for (const auto &key : keys)
                {
                    if (std::find(pressedKeys.begin(), pressedKeys.end(), key) == pressedKeys.end())
                    {
                        allMatched = false;
                    }
                }
                return allMatched;
            }
            return false;
        }
        template <typename T> std::optional<Sound> getBestMatch(const T &list, const std::vector<int> &pressedKeys)
        {
            std::optional<Sound> rtn;

            for (const auto &_sound : list)
            {
                const auto &sound = [&] {
                    if constexpr (traits::is_pair<std::decay_t<decltype(_sound)>>::value)
                    {
                        return _sound.second.get();
                    }
                    else
                    {
                        return _sound;
                    }
                }();

                if (sound.hotkeys.empty())
                    continue;

                if (sound.hotkeys == pressedKeys)
                {
                    rtn = sound;
                    break;
                }

                if (rtn && rtn->hotkeys.size() > sound.hotkeys.size())
                {
                    continue;
                }

                if (isCloseMatch(pressedKeys, sound.hotkeys))
                {
                    rtn = sound;
                }
            }
            return rtn;
        }
        void Hotkeys::triggerStopHotkey()
        {
            if (Globals::gGui)
            {
                Globals::gGui->invokeOnMainThread([] {
                    if (Globals::gGui)
                    {
                        Globals::gGui->stopSounds();
                    }
                });
            }
        }
        void Hotkeys::triggerRandomHotkey()
        {
            if (Globals::gGui)
            {
                Globals::gGui->invokeOnMainThread([] {
                    if (Globals::gGui)
                    {
                        if (auto pSound = Globals::gGui->playRandomSound())
                        {
                            Globals::gGui->onSoundPlayed(*pSound);
                        }
                    }
                });
            }
        }
        void Hotkeys::triggerSoundHotkey(std::uint32_t soundId)
        {
            if (Globals::gGui)
            {
                Globals::gGui->invokeOnMainThread([soundId] {
                    if (Globals::gGui)
                    {
                        if (auto pSound = Globals::gGui->playSound(soundId))
                        {
                            Globals::gGui->onSoundPlayed(*pSound);
                        }
                    }
                });
            }
        }
        void Hotkeys::onKeyDown(int key)
        {
            std::vector<int> pressedSnapshot;
            {
                std::lock_guard lock(keysMutex);
                if (std::find(keysToPress.begin(), keysToPress.end(), key) != keysToPress.end())
                {
                    return;
                }
                if (std::find(pressedKeys.begin(), pressedKeys.end(), key) == pressedKeys.end())
                {
                    pressedKeys.emplace_back(key);
                }
                else
                {
                    return;
                }

                if (notify)
                {
                    return;
                }
                pressedSnapshot = pressedKeys;
            }

            if (!Globals::gGui)
            {
                return;
            }

            const auto stopKeys = Globals::gSettings.stopHotkey;
            if (!stopKeys.empty() && (pressedSnapshot == stopKeys || isCloseMatch(pressedSnapshot, stopKeys)))
            {
                triggerStopHotkey();
                return;
            }
            const auto randomKeys = Globals::gSettings.randomHotkey;
            if (!randomKeys.empty() && (pressedSnapshot == randomKeys || isCloseMatch(pressedSnapshot, randomKeys)))
            {
                triggerRandomHotkey();
                return;
            }

            std::optional<Sound> bestMatch;

            if (Globals::gSettings.tabHotkeysOnly)
            {
                if (Globals::gData.isOnFavorites)
                {
                    auto sounds = Globals::gData.getFavorites();
                    bestMatch = getBestMatch(sounds, pressedSnapshot);
                }
                else
                {
                    auto tab = Globals::gData.getTab(Globals::gSettings.selectedTab);
                    if (tab)
                    {
                        bestMatch = getBestMatch(tab->sounds, pressedSnapshot);
                    }
                }
            }
            else
            {
                auto scopedSounds = Globals::gSounds.scoped();
                bestMatch = getBestMatch(*scopedSounds, pressedSnapshot);
            }

            if (bestMatch)
            {
                triggerSoundHotkey(bestMatch->id);
            }
        }
        std::string Hotkeys::getKeySequence(const std::vector<int> &keys)
        {
            std::string rtn;
            for (const auto &key : keys)
            {
                rtn += getKeyName(key) + " + ";
            }
            if (!rtn.empty())
            {
                return rtn.substr(0, rtn.length() - 3);
            }
            return "";
        }
    } // namespace Objects
} // namespace Soundux