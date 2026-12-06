#pragma once
#if defined(__linux__)
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace Soundux::Objects::LinuxAudioAppName
{
    inline std::string lower(std::string value)
    {
        std::transform(value.begin(), value.end(), value.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return value;
    }

    inline std::string trim(const std::string &value)
    {
        const auto first = value.find_first_not_of(" \t\r\n");
        if (first == std::string::npos)
        {
            return "";
        }

        const auto last = value.find_last_not_of(" \t\r\n");
        return value.substr(first, (last - first) + 1);
    }

    inline std::string readFile(const std::filesystem::path &path)
    {
        std::ifstream stream(path, std::ios::binary);
        if (!stream)
        {
            return "";
        }

        return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
    }

    inline std::vector<std::string> splitNullSeparated(const std::string &value)
    {
        std::vector<std::string> parts;
        std::string current;
        for (const auto c : value)
        {
            if (c == '\0')
            {
                if (!current.empty())
                {
                    parts.emplace_back(current);
                    current.clear();
                }
            }
            else
            {
                current += c;
            }
        }

        if (!current.empty())
        {
            parts.emplace_back(current);
        }

        return parts;
    }

    inline bool isRuntimeName(const std::string &value)
    {
        const auto name = lower(std::filesystem::path(value).stem().string());
        return name == "electron" || name.rfind("electron", 0) == 0 || name == "chrome" || name == "chromium" ||
               name == "exe";
    }

    inline std::string normalizeIdentifier(const std::string &value)
    {
        auto identifier = trim(value);
        if (identifier.empty())
        {
            return identifier;
        }

        const auto slash = identifier.find_last_of('/');
        if (slash != std::string::npos)
        {
            identifier = identifier.substr(slash + 1);
        }

        constexpr auto desktopSuffix = ".desktop";
        const auto lowerIdentifier = lower(identifier);
        if (lowerIdentifier.size() > std::char_traits<char>::length(desktopSuffix) &&
            lowerIdentifier.compare(lowerIdentifier.size() - std::char_traits<char>::length(desktopSuffix),
                                    std::char_traits<char>::length(desktopSuffix), desktopSuffix) == 0)
        {
            identifier.resize(identifier.size() - std::char_traits<char>::length(desktopSuffix));
        }

        return identifier;
    }

    inline std::string prettyIdentifier(std::string identifier)
    {
        if (identifier.empty())
        {
            return identifier;
        }

        if (auto dot = identifier.find_last_of('.'); dot != std::string::npos)
        {
            identifier = identifier.substr(dot + 1);
        }

        std::replace(identifier.begin(), identifier.end(), '_', ' ');
        std::replace(identifier.begin(), identifier.end(), '-', ' ');

        bool capitalize = true;
        for (auto &c : identifier)
        {
            if (std::isspace(static_cast<unsigned char>(c)))
            {
                capitalize = true;
                continue;
            }

            c = capitalize ? static_cast<char>(std::toupper(static_cast<unsigned char>(c)))
                           : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            capitalize = false;
        }

        return identifier;
    }

    struct DesktopEntry
    {
        std::string stem;
        std::string shortStem;
        std::string name;
        std::string icon;
        std::string startupWmClass;
        std::string execBinary;
    };

    inline std::string extractExecBinary(const std::string &execValue)
    {
        std::istringstream tokens(execValue);
        std::string token;
        while (tokens >> token)
        {
            if (token == "env" || token.find('=') != std::string::npos)
            {
                continue;
            }
            if (!token.empty() && (token.front() == '"' || token.front() == '\''))
            {
                token.erase(token.begin());
            }
            if (!token.empty() && (token.back() == '"' || token.back() == '\''))
            {
                token.pop_back();
            }
            return lower(std::filesystem::path(token).stem().string());
        }
        return "";
    }

    inline const std::vector<DesktopEntry> &desktopEntries()
    {
        static const std::vector<DesktopEntry> entries = [] {
            std::vector<DesktopEntry> result;
            std::vector<std::filesystem::path> roots = {"/usr/share/applications",
                                                        "/var/lib/flatpak/exports/share/applications"};
            if (const auto *home = std::getenv("HOME"); home && *home != '\0')
            {
                roots.emplace_back(std::filesystem::path(home) / ".local/share/applications");
                roots.emplace_back(std::filesystem::path(home) / ".local/share/flatpak/exports/share/applications");
            }

            std::error_code ec;
            for (const auto &root : roots)
            {
                if (!std::filesystem::is_directory(root, ec))
                {
                    continue;
                }

                for (const auto &entry : std::filesystem::directory_iterator(root, ec))
                {
                    if (!entry.is_regular_file(ec) || entry.path().extension() != ".desktop")
                    {
                        continue;
                    }

                    auto content = readFile(entry.path());
                    if (content.empty())
                    {
                        continue;
                    }

                    DesktopEntry parsed;
                    parsed.stem = lower(entry.path().stem().string());
                    if (const auto dot = parsed.stem.find_last_of('.'); dot != std::string::npos)
                    {
                        parsed.shortStem = parsed.stem.substr(dot + 1);
                    }
                    else
                    {
                        parsed.shortStem = parsed.stem;
                    }

                    bool inDesktopEntrySection = false;
                    std::istringstream lines(content);
                    std::string line;
                    while (std::getline(lines, line))
                    {
                        auto trimmed = trim(line);
                        if (trimmed.empty() || trimmed.front() == '#')
                        {
                            continue;
                        }
                        if (trimmed.front() == '[')
                        {
                            inDesktopEntrySection = (trimmed == "[Desktop Entry]");
                            continue;
                        }
                        if (!inDesktopEntrySection)
                        {
                            continue;
                        }

                        if (parsed.name.empty() && trimmed.rfind("Name=", 0) == 0)
                        {
                            parsed.name = trim(trimmed.substr(5));
                        }
                        else if (parsed.icon.empty() && trimmed.rfind("Icon=", 0) == 0)
                        {
                            parsed.icon = trim(trimmed.substr(5));
                        }
                        else if (parsed.startupWmClass.empty() && trimmed.rfind("StartupWMClass=", 0) == 0)
                        {
                            parsed.startupWmClass = lower(trim(trimmed.substr(15)));
                        }
                        else if (parsed.execBinary.empty() && trimmed.rfind("Exec=", 0) == 0)
                        {
                            parsed.execBinary = extractExecBinary(trim(trimmed.substr(5)));
                        }
                    }

                    if (!parsed.name.empty())
                    {
                        result.emplace_back(std::move(parsed));
                    }
                }
            }

            return result;
        }();

        return entries;
    }

    inline const DesktopEntry *desktopEntryFor(const std::string &identifier)
    {
        const auto needle = lower(normalizeIdentifier(identifier));
        if (needle.empty())
        {
            return nullptr;
        }

        const auto &entries = desktopEntries();
        for (const auto &entry : entries)
        {
            if (entry.stem == needle || entry.startupWmClass == needle || entry.execBinary == needle)
            {
                return &entry;
            }
        }

        for (const auto &entry : entries)
        {
            if (entry.shortStem == needle)
            {
                return &entry;
            }
        }

        return nullptr;
    }

    inline std::optional<std::string> desktopNameFor(const std::string &identifier)
    {
        if (const auto *entry = desktopEntryFor(identifier); entry && !entry->name.empty())
        {
            return entry->name;
        }
        return std::nullopt;
    }

    inline std::optional<std::string> desktopIconFor(const std::string &identifier)
    {
        if (const auto *entry = desktopEntryFor(identifier); entry && !entry->icon.empty())
        {
            return entry->icon;
        }
        return std::nullopt;
    }

    inline std::optional<std::string> resolveFromIdentifiers(const std::vector<std::string> &identifiers)
    {
        for (const auto &rawIdentifier : identifiers)
        {
            auto identifier = normalizeIdentifier(rawIdentifier);
            if (identifier.empty() || isRuntimeName(identifier))
            {
                continue;
            }

            if (auto desktopName = desktopNameFor(identifier))
            {
                return desktopName;
            }

            return prettyIdentifier(identifier);
        }

        return std::nullopt;
    }

    inline std::optional<std::string> candidateFromArgument(const std::string &argument)
    {
        constexpr auto userDataPrefix = "--user-data-dir=";
        if (argument.rfind(userDataPrefix, 0) == 0)
        {
            auto name = std::filesystem::path(argument.substr(std::char_traits<char>::length(userDataPrefix)))
                            .filename()
                            .string();
            if (!name.empty() && !isRuntimeName(name))
            {
                return name;
            }
        }

        const std::filesystem::path path(argument);
        if (path.extension() == ".asar" || path.filename() == "app")
        {
            auto parent = path.parent_path();
            if (lower(parent.filename().string()) == "resources")
            {
                parent = parent.parent_path();
            }
            auto name = parent.filename().string();
            const auto lowerName = lower(name);
            if (!name.empty() && !isRuntimeName(name) && lowerName != "usr" && lowerName != "lib" &&
                lowerName != "bin" && lowerName != "share" && lowerName != "opt" && lowerName != "app")
            {
                return name;
            }
        }

        return std::nullopt;
    }

    inline std::vector<std::string> candidatesFor(std::uint32_t pid)
    {
        std::vector<std::string> candidates;
        if (pid == 0)
        {
            return candidates;
        }

        const auto procRoot = std::filesystem::path("/proc") / std::to_string(pid);

        std::error_code ec;
        if (auto exe = std::filesystem::read_symlink(procRoot / "exe", ec); !ec && !exe.empty())
        {
            auto executableName = exe.stem().string();
            if (!executableName.empty() && !isRuntimeName(executableName))
            {
                candidates.emplace_back(executableName);
            }
        }

        for (const auto &argument : splitNullSeparated(readFile(procRoot / "cmdline")))
        {
            if (auto candidate = candidateFromArgument(argument))
            {
                candidates.emplace_back(*candidate);
            }
        }

        return candidates;
    }

    inline std::optional<std::string> identity(std::uint32_t pid, const std::string &binary,
                                               const std::vector<std::string> &identifiers = {})
    {
        if (isRuntimeName(binary))
        {
            for (const auto &rawIdentifier : identifiers)
            {
                auto identifier = normalizeIdentifier(rawIdentifier);
                if (!identifier.empty() && !isRuntimeName(identifier))
                {
                    return lower(identifier);
                }
            }

            for (const auto &candidate : candidatesFor(pid))
            {
                return lower(candidate);
            }
        }

        return std::nullopt;
    }

    inline std::optional<std::string> resolve(std::uint32_t pid, const std::string &binary,
                                              const std::vector<std::string> &identifiers = {})
    {
        if (isRuntimeName(binary))
        {
            if (auto resolvedIdentifier = resolveFromIdentifiers(identifiers))
            {
                return resolvedIdentifier;
            }

            for (const auto &candidate : candidatesFor(pid))
            {
                if (auto desktopName = desktopNameFor(candidate))
                {
                    return desktopName;
                }
                return prettyIdentifier(candidate);
            }
        }

        return std::nullopt;
    }
    inline std::optional<std::string> resolveIcon(std::uint32_t pid, const std::string &application,
                                                  const std::string &displayName = {})
    {
        if (!application.empty())
        {
            if (auto icon = desktopIconFor(application))
            {
                return icon;
            }
        }

        if (!displayName.empty())
        {
            if (auto icon = desktopIconFor(displayName))
            {
                return icon;
            }
        }

        for (const auto &candidate : candidatesFor(pid))
        {
            if (auto icon = desktopIconFor(candidate))
            {
                return icon;
            }
        }

        if (!application.empty() && !isRuntimeName(application))
        {
            return lower(normalizeIdentifier(application));
        }

        return std::nullopt;
    }

    inline bool isGenericMediaName(const std::string &value)
    {
        const auto lowerMedia = lower(trim(value));
        return lowerMedia.empty() || lowerMedia.find("recordstream") != std::string::npos ||
               lowerMedia.find("electron") != std::string::npos ||
               lowerMedia.find("audiostream") != std::string::npos ||
               lowerMedia.find("webrtc") != std::string::npos || lowerMedia == "playback" ||
               lowerMedia == "input" || lowerMedia == "output" || lowerMedia == "chromium";
    }

    inline std::string formatDisplayName(std::uint32_t pid, const std::string &appName, const std::string &binary,
                                         const std::string &mediaName = {},
                                         const std::vector<std::string> &identifiers = {})
    {
        auto displayName = appName.empty() ? binary : appName;
        if (auto resolvedName = resolve(pid, binary, identifiers))
        {
            displayName = *resolvedName;
        }
        else if ((displayName.empty() || isRuntimeName(displayName)) && !isGenericMediaName(mediaName))
        {
            displayName = mediaName;
        }

        if (!binary.empty() && !displayName.empty() && binary != displayName)
        {
            const auto lowerBinary = lower(binary);
            const auto lowerDisplay = lower(displayName);

            if (lowerDisplay.find(lowerBinary) == std::string::npos)
            {
                return displayName + " (" + binary + ")";
            }
        }

        return displayName;
    }
} // namespace Soundux::Objects::LinuxAudioAppName
#endif
