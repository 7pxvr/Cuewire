#include "check.hpp"
#include <cstdint>
#include <fancy.hpp>
#include <json.hpp>
#include <optional>
#include <semver.hpp>
#include <tuple>

httplib::Client VersionCheck::client("https://api.github.com");

namespace
{
    struct ParsedVersion
    {
        semver::version base;
        std::uint32_t mod = 0;

        bool operator>(const ParsedVersion &other) const
        {
            return std::tie(base, mod) > std::tie(other.base, other.mod);
        }
    };

    std::optional<ParsedVersion> parseVersion(std::string raw)
    {
        if (!raw.empty() && (raw.front() == 'v' || raw.front() == 'V'))
        {
            raw.erase(raw.begin());
        }

        std::uint32_t mod = 0;
        constexpr auto modMarker = ".mod";
        if (const auto pos = raw.rfind(modMarker); pos != std::string::npos)
        {
            const auto modPart = raw.substr(pos + std::char_traits<char>::length(modMarker));
            if (modPart.empty())
            {
                return std::nullopt;
            }

            try
            {
                std::size_t consumed = 0;
                const auto parsedMod = std::stoul(modPart, &consumed);
                if (consumed != modPart.size())
                {
                    return std::nullopt;
                }
                mod = static_cast<std::uint32_t>(parsedMod);
                raw.resize(pos);
            }
            catch (const std::exception &)
            {
                return std::nullopt;
            }
        }

        try
        {
            return ParsedVersion{semver::from_string(raw), mod};
        }
        catch (const std::exception &)
        {
            return std::nullopt;
        }
    }
} // namespace

std::optional<Soundux::Objects::VersionStatus> VersionCheck::getStatus()
{
    const auto local = parseVersion(SOUNDUX_VERSION);
    if (!local)
    {
        return std::nullopt;
    }

    auto githubTags = client.Get("/repos/7pxvr/Soundux-mod/tags");

    if (githubTags && githubTags->status == 200)
    {
        auto parsed = nlohmann::json::parse(githubTags->body, nullptr, false);

        if (!parsed.is_discarded() && parsed.is_array() && !parsed.empty())
        {
            std::optional<ParsedVersion> bestVersion;
            std::string bestTag;

            for (const auto &entry : parsed)
            {
                if (!entry.is_object() || !entry.contains("name") || !entry["name"].is_string())
                {
                    continue;
                }

                const auto tagStr = entry["name"].get<std::string>();
                if (auto candidate = parseVersion(tagStr))
                {
                    if (!bestVersion || *candidate > *bestVersion)
                    {
                        bestVersion = *candidate;
                        bestTag = tagStr;
                    }
                }
            }

            if (bestVersion)
            {
                return Soundux::Objects::VersionStatus{SOUNDUX_VERSION, bestTag, *bestVersion > *local};
            }
        }
    }

    return std::nullopt;
}
