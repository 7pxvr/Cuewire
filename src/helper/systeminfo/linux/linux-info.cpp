#if defined(__linux__)
#include "../systeminfo.hpp"
#include <fancy.hpp>
#include <fstream>
#include <helper/misc/misc.hpp>

std::string SystemInfo::getSystemInfo()
{
    auto [result, success] = Soundux::Helpers::getResultCompact("lsb_release", {"-a"});

    if (!success || result.empty())
    {
        std::ifstream osRelease("/etc/os-release");
        if (osRelease.is_open())
        {
            std::string allContent;
            std::string line;
            while (std::getline(osRelease, line))
            {
                if (line.rfind("PRETTY_NAME=", 0) == 0)
                {
                    auto val = line.substr(12);
                    if (val.size() >= 2 && val.front() == '"' && val.back() == '"')
                    {
                        val = val.substr(1, val.size() - 2);
                    }
                    result = val + "\n";
                    break;
                }
                allContent += line + "\n";
            }
            if (result.empty())
            {
                result = allContent;
            }
        }
        if (result.empty())
        {
            Fancy::fancy.logTime().warning() << "lsb_release and /etc/os-release failed!" << std::endl;
            result = "Unknown Linux distribution\n";
        }
    }

    auto *desktopEnv = std::getenv("XDG_CURRENT_DESKTOP"); // NOLINT
    if (desktopEnv != nullptr)
    {
        result += "\nCurrent Desktop: " + std::string(desktopEnv) + "\n";
    }
    else
    {
        Fancy::fancy.logTime().warning() << "XDG_CURRENT_DESKTOP not set" << std::endl;
    }

    auto *sessionType = std::getenv("XDG_SESSION_TYPE"); // NOLINT
    if (sessionType != nullptr)
    {
        result += "\nCurrent Session: " + std::string(sessionType) + "\n";
    }
    else
    {
        Fancy::fancy.logTime().warning() << "XDG_SESSION_TYPE not set" << std::endl;
    }

    return result;
}
#endif