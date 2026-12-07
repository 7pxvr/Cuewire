#pragma once
#include <functional>
#include <optional>
#include <string>

class QObject;

namespace Soundux
{
    namespace Objects
    {
        struct VersionStatus
        {
            std::string current;
            std::string latest;
            bool outdated;
        };
    } // namespace Objects
} // namespace Soundux

class VersionCheck
{
  public:
    static std::optional<Soundux::Objects::VersionStatus> parseTagsJson(const std::string &body);
    static void checkAsync(QObject *context,
                           std::function<void(std::optional<Soundux::Objects::VersionStatus>)> callback);
};
