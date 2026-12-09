#pragma once
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

namespace Soundux
{
    namespace Helpers
    {
#if defined(_WIN32)
        std::wstring widen(const std::string &);
        std::string narrow(const std::wstring &);
#endif
#if defined(__linux__)
        inline bool isWaylandSession()
        {
            const auto *waylandDisplay = std::getenv("WAYLAND_DISPLAY"); // NOLINT
            const auto *sessionType = std::getenv("XDG_SESSION_TYPE");   // NOLINT

            return (waylandDisplay && *waylandDisplay != '\0') ||
                   (sessionType && std::string(sessionType) == "wayland");
        }
#endif
        bool deleteFile(const std::string &, bool = true);

        bool run(const std::string &program, const std::vector<std::string> &args = {}, int timeoutMs = 15000);
        std::pair<std::string, bool> getResultCompact(const std::string &program,
                                                      const std::vector<std::string> &args = {},
                                                      int timeoutMs = 15000);
        std::pair<std::vector<std::string>, bool> getResult(const std::string &program,
                                                            const std::vector<std::string> &args = {},
                                                            int timeoutMs = 15000);

    } // namespace Helpers
} // namespace Soundux