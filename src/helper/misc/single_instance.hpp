#pragma once
#if defined(__linux__)
#include <cerrno>
#include <cstring>
#include <cstdlib>
#include <fancy.hpp>
#include <filesystem>
#include <string>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace Soundux::Helpers
{
    class SingleInstance
    {
        int listenFd = -1;
        std::string socketPath;

        static std::string resolveSocketPath()
        {
            std::error_code ec;
            if (const auto *runtimeDir = std::getenv("XDG_RUNTIME_DIR"); // NOLINT
                runtimeDir && *runtimeDir != '\0' && std::filesystem::is_directory(runtimeDir, ec))
            {
                return (std::filesystem::path(runtimeDir) / "soundux.sock").string();
            }

            return "/tmp/soundux-" + std::to_string(static_cast<unsigned long>(::getuid())) + ".sock";
        }

      public:
        SingleInstance() = default;
        SingleInstance(const SingleInstance &) = delete;
        SingleInstance &operator=(const SingleInstance &) = delete;

        ~SingleInstance()
        {
            release();
        }

        int fd() const
        {
            return listenFd;
        }

        void release()
        {
            if (listenFd >= 0)
            {
                ::close(listenFd);
                listenFd = -1;
            }
            if (!socketPath.empty())
            {
                ::unlink(socketPath.c_str());
                socketPath.clear();
            }
        }

        bool acquire(bool resetExisting = false)
        {
            release();
            socketPath = resolveSocketPath();

            sockaddr_un addr{};
            if (socketPath.size() >= sizeof(addr.sun_path))
            {
                socketPath = "/tmp/soundux-" + std::to_string(static_cast<unsigned long>(::getuid())) + ".sock";
            }
            addr.sun_family = AF_UNIX;
            std::strncpy(addr.sun_path, socketPath.c_str(), sizeof(addr.sun_path) - 1);

            if (resetExisting)
            {
                ::unlink(socketPath.c_str());
            }
            else
            {
                const int probeFd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
                if (probeFd >= 0)
                {
                    if (::connect(probeFd, reinterpret_cast<const sockaddr *>(&addr), sizeof(addr)) == 0)
                    {
                        constexpr char showCmd[] = "show\n";
                        [[maybe_unused]] const auto written =
                            ::send(probeFd, showCmd, sizeof(showCmd) - 1, MSG_NOSIGNAL);
                        ::close(probeFd);
                        socketPath.clear();
                        return false;
                    }
                    const int err = errno;
                    ::close(probeFd);
                    if (err == ECONNREFUSED || err == ENOENT)
                    {
                        ::unlink(socketPath.c_str());
                    }
                }
            }

            listenFd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
            if (listenFd < 0)
            {
                Fancy::fancy.logTime().warning()
                    << "Failed to create single-instance socket: " << std::strerror(errno) << std::endl;
                socketPath.clear();
                return true;
            }

            if (::bind(listenFd, reinterpret_cast<const sockaddr *>(&addr), sizeof(addr)) != 0 ||
                ::listen(listenFd, 4) != 0)
            {
                const int err = errno;
                Fancy::fancy.logTime().warning()
                    << "Failed to bind single-instance socket: " << std::strerror(err) << std::endl;
                ::close(listenFd);
                listenFd = -1;
                socketPath.clear();
                return err != EADDRINUSE;
            }

            return true;
        }
    };
} // namespace Soundux::Helpers
#endif
