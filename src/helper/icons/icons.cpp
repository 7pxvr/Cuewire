#if defined(__linux__)
#include "icons.hpp"
#include <fancy.hpp>
#include <filesystem>
#include <fstream>
#include <helper/audio/linux/app_name.hpp>
#include <helper/misc/misc.hpp>

#if defined(SOUNDUX_UI_QT)
#include <QGuiApplication>
#include <QIcon>
#include <QString>
#else
#include <dlfcn.h>
#include <helper/base64/base64.hpp>
#endif

namespace Soundux::Objects
{
    bool IconFetcher::setup()
    {
#if defined(SOUNDUX_UI_QT)
        return true;
#else
        if (Helpers::isWaylandSession())
        {
            Fancy::fancy.logTime().message()
                << "Wayland session detected - X11 window icon support is disabled" << std::endl;
            return false;
        }

        if (!LibWnck::setup())
        {
            Fancy::fancy.logTime().message() << "LibWnck was not found - Icon support is not available" << std::endl;
            return false;
        }

        void *gtk = dlopen("libgtk-3.so.0", RTLD_LAZY);
        if (!gtk)
        {
            Fancy::fancy.logTime().message() << "GTK was not found - Icon support is not available" << std::endl;
            return false;
        }

        auto *gtkInit = reinterpret_cast<void (*)(int *, char ***)>(dlsym(gtk, "gtk_init"));
        if (!gtkInit)
        {
            Fancy::fancy.logTime().message() << "Failed to find gtk_init" << std::endl;
            return false;
        }

        gtkInit(nullptr, nullptr);
        screen = LibWnck::getDefaultScreen();

        return screen != nullptr;
#endif
    }

    std::shared_ptr<IconFetcher> IconFetcher::createInstance()
    {
        auto instance = std::shared_ptr<IconFetcher>(new IconFetcher()); // NOLINT
        if (instance->setup())
        {
            return instance;
        }

        Fancy::fancy.logTime().message() << "IconFetcher is not available" << std::endl;
        return nullptr;
    }

    std::optional<int> IconFetcher::getPpid(int pid)
    {
        auto path = "/proc/" + std::to_string(pid) + "/stat";
        if (std::filesystem::exists(path))
        {
            std::ifstream stat(path);
            std::string line;
            std::getline(stat, line);
            if (!line.empty())
            {
                std::string ppid;
                std::uint8_t spaces = 0;

                for (const auto &character : line)
                {
                    if (character == ' ')
                    {
                        spaces++;
                    }
                    else if (spaces == 3)
                    {
                        ppid += character;
                    }
                    else if (spaces > 3)
                    {
                        break;
                    }
                }

                if (!ppid.empty())
                {
                    return std::stoi(ppid);
                }
            }
        }
        return std::nullopt;
    }

#if defined(SOUNDUX_UI_QT)
    static bool isUsableIconSpec(const std::string &iconSpec)
    {
        if (iconSpec.empty() || !QGuiApplication::instance())
        {
            return false;
        }

        std::error_code ec;
        if (std::filesystem::is_regular_file(iconSpec, ec))
        {
            return !QIcon(QString::fromStdString(iconSpec)).isNull();
        }
        return QIcon::hasThemeIcon(QString::fromStdString(iconSpec));
    }

    std::optional<std::string> IconFetcher::getIcon(int pid, [[maybe_unused]] bool recursive)
    {
        if (pid <= 0)
        {
            return std::nullopt;
        }

        if (auto it = cache.find(pid); it != cache.end())
        {
            return it->second.empty() ? std::nullopt : std::optional<std::string>(it->second);
        }

        if (auto iconSpec = LinuxAudioAppName::resolveIcon(static_cast<std::uint32_t>(pid), ""))
        {
            if (isUsableIconSpec(*iconSpec))
            {
                cache.emplace(pid, *iconSpec);
                return iconSpec;
            }
        }

        cache.emplace(pid, "");
        return std::nullopt;
    }

    std::optional<std::string> IconFetcher::getIconForApp(int pid, const std::string &application,
                                                          const std::string &displayName)
    {
        const auto cacheKey = LinuxAudioAppName::lower(application.empty() ? displayName : application);
        if (!cacheKey.empty())
        {
            if (auto it = appIconCache.find(cacheKey); it != appIconCache.end())
            {
                return it->second.empty() ? std::nullopt : std::optional<std::string>(it->second);
            }
        }

        if (auto iconSpec = LinuxAudioAppName::resolveIcon(pid > 0 ? static_cast<std::uint32_t>(pid) : 0, application,
                                                           displayName))
        {
            if (isUsableIconSpec(*iconSpec))
            {
                if (!cacheKey.empty())
                {
                    appIconCache.emplace(cacheKey, *iconSpec);
                }
                return iconSpec;
            }
        }

        if (!cacheKey.empty())
        {
            appIconCache.emplace(cacheKey, "");
        }
        return std::nullopt;
    }
#else
    std::optional<std::string> IconFetcher::getIcon(int pid, bool recursive)
    {
        if (cache.find(pid) != cache.end())
        {
            return cache.at(pid);
        }

        if (screen)
        {
            LibWnck::forceUpdate(screen);

            for (auto *windowList = LibWnck::getScreenWindows(screen); windowList != nullptr;
                 windowList = windowList->next)
            {
                auto *window = reinterpret_cast<LibWnck::Window *>(windowList->data);

                auto windowPid = LibWnck::getWindowPID(window);
                if (windowPid == pid)
                {
                    auto *icon = LibWnck::getWindowIcon(window);
                    if (icon)
                    {
                        auto width = gdk_pixbuf_get_width(icon);
                        auto height = gdk_pixbuf_get_height(icon);

                        if (width <= 0 || height <= 0)
                        {
                            continue;
                        }

                        char *rawBuffer = nullptr;
                        gsize bufferSize = 0;

                        if (gdk_pixbuf_save_to_buffer(icon, &rawBuffer, &bufferSize, "png", nullptr, nullptr))
                        {
                            std::string pngData(rawBuffer, bufferSize);
                            g_free(rawBuffer);

                            auto encodedIcon = Base64::encode(pngData);
                            cache.emplace(pid, encodedIcon);
                            return encodedIcon;
                        }
                    }
                }
            }

            if (recursive)
            {
                auto ppid = getPpid(pid);
                if (ppid)
                {
                    auto parentIcon = getIcon(*ppid, false);
                    if (parentIcon)
                    {
                        cache.emplace(pid, *parentIcon);
                        return parentIcon;
                    }
                }
            }
        }

        return std::nullopt;
    }

    std::optional<std::string> IconFetcher::getIconForApp(int pid, [[maybe_unused]] const std::string &application,
                                                          [[maybe_unused]] const std::string &displayName)
    {
        return getIcon(pid);
    }
#endif
} // namespace Soundux::Objects
#endif
