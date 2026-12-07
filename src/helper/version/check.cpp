#include "check.hpp"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <json.hpp>
#include <limits>
#include <semver.hpp>
#include <tuple>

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
            if (modPart.empty() ||
                !std::all_of(modPart.begin(), modPart.end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
            {
                return std::nullopt;
            }

            try
            {
                std::size_t consumed = 0;
                const auto parsedMod = std::stoul(modPart, &consumed);
                if (consumed != modPart.size() || parsedMod > std::numeric_limits<std::uint32_t>::max())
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

std::optional<Soundux::Objects::VersionStatus> VersionCheck::parseTagsJson(const std::string &body)
{
    const auto local = parseVersion(SOUNDUX_VERSION);
    if (!local)
    {
        return std::nullopt;
    }

    auto parsed = nlohmann::json::parse(body, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_array() || parsed.empty())
    {
        return std::nullopt;
    }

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

    return std::nullopt;
}

void VersionCheck::checkAsync(QObject *context,
                              std::function<void(std::optional<Soundux::Objects::VersionStatus>)> callback)
{
    if (!context || !callback)
    {
        return;
    }

    auto *manager = new QNetworkAccessManager(context);
    QNetworkRequest request(QUrl(QStringLiteral("https://api.github.com/repos/7pxvr/Soundux-mod/tags")));
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Soundux/") + QStringLiteral(SOUNDUX_VERSION));
    request.setRawHeader("Accept", "application/vnd.github+json");

    auto *reply = manager->get(request);
    QObject::connect(reply, &QNetworkReply::finished, context,
                     [manager, reply, callback = std::move(callback)]() mutable {
                         std::optional<Soundux::Objects::VersionStatus> status;
                         if (reply->error() == QNetworkReply::NoError &&
                             reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200)
                         {
                             const auto body = reply->readAll();
                             status = parseTagsJson(std::string(body.constData(), static_cast<std::size_t>(body.size())));
                         }
                         reply->deleteLater();
                         manager->deleteLater();
                         callback(std::move(status));
                     });
}
