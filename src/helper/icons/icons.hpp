#if defined(__linux__)
#pragma once
#if !defined(SOUNDUX_UI_QT)
#include "forward.hpp"
#endif
#include <map>
#include <memory>
#include <optional>
#include <string>

namespace Soundux
{
    namespace Objects
    {
        class IconFetcher
        {
#if !defined(SOUNDUX_UI_QT)
            LibWnck::Screen *screen = nullptr;
#endif
            std::map<int, std::string> cache;
            std::map<std::string, std::string> appIconCache;

          private:
            IconFetcher() = default;

            bool setup();
            std::optional<int> getPpid(int pid);

          public:
            static std::shared_ptr<IconFetcher> createInstance();
            std::optional<std::string> getIcon(int pid, bool recursive = true);
            std::optional<std::string> getIconForApp(int pid, const std::string &application,
                                                     const std::string &displayName = {});
        };
    } // namespace Objects
} // namespace Soundux
#endif