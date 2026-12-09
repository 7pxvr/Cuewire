#pragma once
#if defined(__linux__)
#include "pipewire.hpp"
#include "../app_name.hpp"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace Soundux::Objects::PipeWireHelpers
{
    inline std::string toLowerAscii(std::string value)
    {
        for (char &c : value)
        {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        return value;
    }

    inline bool endsWith(const std::string &value, const std::string &suffix)
    {
        return value.size() >= suffix.size() &&
               value.compare(value.size() - suffix.size(), suffix.size(), suffix) == 0;
    }

    inline bool isInternalAppName(const std::string &value)
    {
        if (value.empty())
        {
            return false;
        }
        const std::string lower = toLowerAscii(value);
        return lower.find("soundux") != std::string::npos || lower.find("cuewire") != std::string::npos;
    }

    inline bool isInternalAppCstr(const char *value)
    {
        return value && isInternalAppName(std::string(value));
    }

    inline Side detectPortSide(const spa_dict *props)
    {
        if (!props)
        {
            return Side::UNDEFINED;
        }

        if (const auto *channel = spa_dict_lookup(props, "audio.channel"); channel && *channel != '\0')
        {
            const std::string ch = toLowerAscii(channel);
            if (ch == "fl" || ch == "front_left" || ch == "aux0")
            {
                return Side::LEFT;
            }
            if (ch == "fr" || ch == "front_right" || ch == "aux1")
            {
                return Side::RIGHT;
            }
            if (ch == "mono" || ch == "fc")
            {
                return Side::MONO;
            }
            if (ch != "unknown")
            {
                return Side::UNDEFINED;
            }
        }

        if (const auto *rawPortName = spa_dict_lookup(props, "port.name"); rawPortName && *rawPortName != '\0')
        {
            const std::string portName = toLowerAscii(rawPortName);
            if (endsWith(portName, "_fl") || endsWith(portName, "_aux0") || endsWith(portName, "_1"))
            {
                return Side::LEFT;
            }
            if (endsWith(portName, "_fr") || endsWith(portName, "_aux1") || endsWith(portName, "_2"))
            {
                return Side::RIGHT;
            }
            if (endsWith(portName, "_mono") || endsWith(portName, "mono"))
            {
                return Side::MONO;
            }
            if (endsWith(portName, "rl") || endsWith(portName, "sl") || endsWith(portName, "rr") ||
                endsWith(portName, "sr"))
            {
                return Side::UNDEFINED;
            }
            if (portName.back() == '1' || endsWith(portName, "_l") || endsWith(portName, "-l") ||
                endsWith(portName, " l"))
            {
                return Side::LEFT;
            }
            if (portName.back() == '2' || endsWith(portName, "_r") || endsWith(portName, "-r") ||
                endsWith(portName, " r"))
            {
                return Side::RIGHT;
            }
        }

        return Side::UNDEFINED;
    }

    inline void populateNodeProps(Node &self, const spa_dict *props)
    {
        if (!props)
        {
            return;
        }

        if (const auto *rawName = spa_dict_lookup(props, PW_KEY_NODE_NAME); rawName && *rawName != '\0')
        {
            self.rawName = rawName;
        }
        if (const auto *pid = spa_dict_lookup(props, "application.process.id"); pid)
        {
            try
            {
                self.pid = std::stol(pid);
            }
            catch (const std::exception &)
            {
            }
        }
        if (const auto *mon = spa_dict_lookup(props, "stream.monitor"); mon && strcmp(mon, "false") != 0)
        {
            self.isMonitor = true;
        }
        if (const auto *capSink = spa_dict_lookup(props, "stream.capture.sink"); capSink && strcmp(capSink, "true") == 0)
        {
            self.isMonitor = true;
        }
        if (const auto *mediaClass = spa_dict_lookup(props, PW_KEY_MEDIA_CLASS); mediaClass)
        {
            self.mediaClass = mediaClass;
        }
        if (const auto *appName = spa_dict_lookup(props, "application.name"); appName)
        {
            self.name = appName;
        }
        if (const auto *binary = spa_dict_lookup(props, "application.process.binary"); binary)
        {
            self.applicationBinary = binary;
        }
        if (const auto *mediaName = spa_dict_lookup(props, "media.name"); mediaName)
        {
            self.mediaName = mediaName;
        }

        for (const auto *property :
             {"application.id", "application.desktop", "application.icon_name", "flatpak.app.id"})
        {
            if (const auto *identifier = spa_dict_lookup(props, property); identifier)
            {
                if (std::find(self.applicationIdentifiers.begin(), self.applicationIdentifiers.end(), identifier) ==
                    self.applicationIdentifiers.end())
                {
                    self.applicationIdentifiers.emplace_back(identifier);
                }
            }
        }
    }

    inline void populatePortProps(Port &self, const spa_dict *props)
    {
        if (!props)
        {
            return;
        }

        if (const auto *dirStr = spa_dict_lookup(props, PW_KEY_PORT_DIRECTION); dirStr)
        {
            if (strcmp(dirStr, "in") == 0)
            {
                self.direction = SPA_DIRECTION_INPUT;
            }
            else if (strcmp(dirStr, "out") == 0)
            {
                self.direction = SPA_DIRECTION_OUTPUT;
            }
        }
        if (const auto *nodeId = spa_dict_lookup(props, "node.id"); nodeId)
        {
            try
            {
                self.parentNode = std::stol(nodeId);
            }
            catch (const std::exception &)
            {
            }
        }
        const Side detected = detectPortSide(props);
        if (detected != Side::UNDEFINED)
        {
            self.side = detected;
        }
        if (const auto *portAlias = spa_dict_lookup(props, "port.alias"); portAlias)
        {
            self.portAlias = std::string(portAlias);
        }
    }

    inline bool isRecordingStream(const Node &node)
    {
        return node.mediaClass == "Stream/Input/Audio";
    }

    inline bool isPlaybackStream(const Node &node)
    {
        return node.mediaClass == "Stream/Output/Audio";
    }

    inline std::vector<Port> nodePorts([[maybe_unused]] const std::map<std::uint32_t, Node> &nodes,
                                       const std::map<std::uint32_t, Port> &ports, std::uint32_t nodeId)
    {
        std::vector<Port> result;
        for (const auto &[portId, port] : ports)
        {
            if (port.parentNode == nodeId)
            {
                result.emplace_back(port);
            }
        }

        return result;
    }

    inline std::string appIdentity(std::uint32_t pid, const std::string &binary,
                                   const std::vector<std::string> &identifiers = {}, const std::string &fallback = {})
    {
        if (auto identity = LinuxAudioAppName::identity(pid, binary, identifiers))
        {
            return *identity;
        }

        return binary.empty() ? fallback : binary;
    }

    inline std::uint32_t encodePipeWireVersion(const std::string &rawVersion)
    {
        std::stringstream stream(rawVersion);
        std::uint32_t major = 0;
        std::uint32_t minor = 0;
        std::uint32_t patch = 0;
        char separator = '\0';

        stream >> major >> separator >> minor >> separator >> patch;
        return (major * 10000) + (minor * 100) + patch;
    }

} // namespace Soundux::Objects::PipeWireHelpers
#endif
