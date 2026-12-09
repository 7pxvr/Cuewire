#if defined(__linux__)
#include "pipewire.hpp"
#include "../app_name.hpp"
#include "forward.hpp"
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <fancy.hpp>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>

namespace Soundux::Objects
{
    static std::string toLowerAscii(std::string value)
    {
        for (char &c : value)
        {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        return value;
    }

    static bool endsWith(const std::string &value, const std::string &suffix)
    {
        return value.size() >= suffix.size() &&
               value.compare(value.size() - suffix.size(), suffix.size(), suffix) == 0;
    }

    static bool isInternalAppName(const std::string &value)
    {
        if (value.empty())
        {
            return false;
        }
        const std::string lower = toLowerAscii(value);
        return lower.find("soundux") != std::string::npos || lower.find("cuewire") != std::string::npos;
    }

    static bool isInternalAppCstr(const char *value)
    {
        return value && isInternalAppName(std::string(value));
    }

    static Side detectPortSide(const spa_dict *props)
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

    static void populateNodeProps(Node &self, const spa_dict *props)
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

    static void populatePortProps(Port &self, const spa_dict *props)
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

    static bool isRecordingStream(const Node &node)
    {
        return node.mediaClass == "Stream/Input/Audio";
    }

    static bool isPlaybackStream(const Node &node)
    {
        return node.mediaClass == "Stream/Output/Audio";
    }

    static std::vector<Port> nodePorts([[maybe_unused]] const std::map<std::uint32_t, Node> &nodes,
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

    static std::string appIdentity(std::uint32_t pid, const std::string &binary,
                                   const std::vector<std::string> &identifiers = {}, const std::string &fallback = {})
    {
        if (auto identity = LinuxAudioAppName::identity(pid, binary, identifiers))
        {
            return *identity;
        }

        return binary.empty() ? fallback : binary;
    }

    static std::uint32_t encodePipeWireVersion(const std::string &rawVersion)
    {
        std::stringstream stream(rawVersion);
        std::uint32_t major = 0;
        std::uint32_t minor = 0;
        std::uint32_t patch = 0;
        char separator = '\0';

        stream >> major >> separator >> minor >> separator >> patch;
        return (major * 10000) + (minor * 100) + patch;
    }

    void PipeWire::sync()
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        if (!core || !loop || disconnected)
        {
            return;
        }
        auto *pwLoop = PipeWireApi::main_loop_get_loop(loop);
        if (!pwLoop)
        {
            return;
        }

        spa_hook coreListener{};
        int pending = 0;

        pw_core_events coreEvents = {};
        coreEvents.version = PW_VERSION_CORE_EVENTS;
        coreEvents.done = [](void *data, uint32_t id, int seq) {
            auto *info = reinterpret_cast<std::pair<PipeWire *, int *> *>(data);
            if (info && info->second)
            {
                if (id == PW_ID_CORE && seq == *info->second)
                {
                    *info->second = -1;
                }
            }
        };
        coreEvents.error = [](void *data, std::uint32_t id, int seq, int res, const char *message) {
            auto *info = reinterpret_cast<std::pair<PipeWire *, int *> *>(data);
            if (info && info->second)
            {
                const bool isDisconnect =
                    (id == PW_ID_CORE && (res == -EPIPE || res == -ECONNRESET || res == -ESHUTDOWN));
                if ((id == PW_ID_CORE && seq == *info->second) || isDisconnect)
                {
                    Fancy::fancy.logTime() << "Core Failure - Seq " << seq << " - Res " << res << ": "
                                           << (message ? message : "unknown") << std::endl;

                    *info->second = -1;
                }
            }
        };

        auto data = std::make_pair(this, &pending);
        pw_core_add_listener(core, &coreListener, &coreEvents, &data); // NOLINT

        pending = pw_core_sync(core, PW_ID_CORE, 0); // NOLINT
        if (pending >= 0)
        {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
            while (pending != -1 && !disconnected)
            {
                const int iterRes = pw_loop_iterate(pwLoop, 25);
                if (iterRes < 0 && iterRes != -EINTR)
                {
                    Fancy::fancy.logTime().warning() << "PipeWire loop iterate failed: " << iterRes << std::endl;
                    break;
                }
                if (pending != -1 && std::chrono::steady_clock::now() >= deadline)
                {
                    Fancy::fancy.logTime().warning() << "PipeWire sync timed out" << std::endl;
                    break;
                }
            }
        }

        spa_hook_remove(&coreListener);
    }

    void PipeWire::onNodeInfo(const pw_node_info *info)
    {
        if (info && info->props && (~nodes).find(info->id) != (~nodes).end())
        {
            populateNodeProps((~nodes).at(info->id), info->props);
            graphChanged = true;
        }
    }

    void PipeWire::onPortInfo(const pw_port_info *info)
    {
        if (info && (~ports).find(info->id) != (~ports).end())
        {
            auto &self = (~ports).at(info->id);
            self.direction = info->direction;
            populatePortProps(self, info->props);
            graphChanged = true;
        }
    }

    void PipeWire::onCoreInfo(const pw_core_info *info)
    {
        if (info && info->name && info->version && !version)
        {
            Fancy::fancy.logTime().message()
                << "Connected to PipeWire (" << info->name << ") on version " << info->version << std::endl;

            version = encodePipeWireVersion(info->version);
            if (version < encodePipeWireVersion("0.3.26"))
            {
                Fancy::fancy.logTime().warning() << "Your PipeWire version is below the minimum required (0.3.26), "
                                                    "you may experience bugs or crashes"
                                                 << std::endl;
            }
        }
    }

    void PipeWire::onGlobalAdded(void *data, std::uint32_t id, [[maybe_unused]] std::uint32_t perms, const char *type,
                                 [[maybe_unused]] std::uint32_t version, const spa_dict *props)
    {
        auto *thiz = reinterpret_cast<PipeWire *>(data);
        if (!thiz || !props || !thiz->registry)
        {
            return;
        }

        if (strcmp(type, PW_TYPE_INTERFACE_Metadata) == 0)
        {
            const auto *metadataName = spa_dict_lookup(props, "metadata.name");
            if (!thiz->metadata && metadataName && strcmp(metadataName, "default") == 0)
            {
                thiz->metadataEvents = {};
                thiz->metadataEvents.version = PW_VERSION_METADATA_EVENTS;
                thiz->metadataEvents.property = [](void *userdata, [[maybe_unused]] std::uint32_t id,
                                                   const char *key, [[maybe_unused]] const char *type,
                                                   const char *value) -> int {
                    auto *thiz = reinterpret_cast<PipeWire *>(userdata);
                    if (thiz && key && value && strcmp(key, "default.audio.source") == 0)
                    {
                        auto parsedValue = nlohmann::json::parse(value, nullptr, false);
                        if (!parsedValue.is_discarded() && parsedValue.contains("name") &&
                            parsedValue["name"].is_string())
                        {
                            auto name = parsedValue["name"].get<std::string>();
                            if (name != "soundux_sink.monitor")
                            {
                                thiz->defaultMicrophone = name;
                                Fancy::fancy.logTime().message() << "Found default device: " << name << std::endl;
                            }
                        }
                    }
                    return 0;
                };

                thiz->metadata = reinterpret_cast<pw_metadata *>(
                    pw_registry_bind(thiz->registry, id, type, PW_VERSION_METADATA, 0));

                if (thiz->metadata)
                {
                    thiz->metadataGlobalId = id;
                    pw_metadata_add_listener(thiz->metadata, &thiz->metadataListener, &thiz->metadataEvents,
                                             thiz); // NOLINT
                }
            }
        }
        else if (strcmp(type, PW_TYPE_INTERFACE_Node) == 0)
        {
            const auto *name = spa_dict_lookup(props, PW_KEY_NODE_NAME);
            const auto *appNameProp = spa_dict_lookup(props, PW_KEY_APP_NAME);
            const auto *appBinProp = spa_dict_lookup(props, PW_KEY_APP_PROCESS_BINARY);
            if (isInternalAppCstr(name) || isInternalAppCstr(appNameProp) || isInternalAppCstr(appBinProp))
            {
                return;
            }

            Node node;
            node.id = id;
            populateNodeProps(node, props);
            thiz->nodes->insert_or_assign(id, std::move(node));
            thiz->graphChanged = true;

            static pw_node_events nodeEvents = [] {
                pw_node_events ev = {};
                ev.version = PW_VERSION_NODE_EVENTS;
                ev.info = [](void *userdata, const pw_node_info *info) {
                    if (auto *self = reinterpret_cast<PipeWire *>(userdata))
                    {
                        self->onNodeInfo(info);
                    }
                };
                return ev;
            }();

            auto *boundNode = reinterpret_cast<pw_proxy *>(pw_registry_bind(thiz->registry, id, type, PW_VERSION_NODE, 0));
            if (boundNode)
            {
                auto bg = std::make_unique<BoundGlobal>();
                bg->proxy = boundNode;
                pw_node_add_listener(reinterpret_cast<pw_node *>(boundNode), &bg->listener, &nodeEvents,
                                     thiz); // NOLINT
                thiz->boundGlobals.insert_or_assign(id, std::move(bg));
            }
        }
        else if (strcmp(type, PW_TYPE_INTERFACE_Port) == 0)
        {
            Port port;
            port.id = id;
            populatePortProps(port, props);
            thiz->ports->insert_or_assign(id, std::move(port));
            thiz->graphChanged = true;

            static pw_port_events portEvents = [] {
                pw_port_events ev = {};
                ev.version = PW_VERSION_PORT_EVENTS;
                ev.info = [](void *userdata, const pw_port_info *info) {
                    if (auto *self = reinterpret_cast<PipeWire *>(userdata))
                    {
                        self->onPortInfo(info);
                    }
                };
                return ev;
            }();

            auto *boundPort = reinterpret_cast<pw_proxy *>(pw_registry_bind(thiz->registry, id, type, PW_VERSION_PORT, 0));
            if (boundPort)
            {
                auto bg = std::make_unique<BoundGlobal>();
                bg->proxy = boundPort;
                pw_port_add_listener(reinterpret_cast<pw_port *>(boundPort), &bg->listener, &portEvents,
                                     thiz); // NOLINT
                thiz->boundGlobals.insert_or_assign(id, std::move(bg));
            }
        }
    }

    void PipeWire::onGlobalRemoved(void *data, std::uint32_t id)
    {
        auto *thiz = reinterpret_cast<PipeWire *>(data);
        if (!thiz)
        {
            return;
        }

        if (auto bgIt = thiz->boundGlobals.find(id); bgIt != thiz->boundGlobals.end())
        {
            if (bgIt->second)
            {
                spa_hook_remove(&bgIt->second->listener);
                if (bgIt->second->proxy)
                {
                    PipeWireApi::proxy_destroy(bgIt->second->proxy);
                }
            }
            thiz->boundGlobals.erase(bgIt);
        }

        if (thiz->metadata && id == thiz->metadataGlobalId)
        {
            spa_hook_remove(&thiz->metadataListener);
            PipeWireApi::proxy_destroy(reinterpret_cast<pw_proxy *>(thiz->metadata));
            thiz->metadata = nullptr;
            thiz->metadataGlobalId = 0;
        }

        if (auto lpIt = thiz->linkProxies.find(id); lpIt != thiz->linkProxies.end())
        {
            if (lpIt->second)
            {
                PipeWireApi::proxy_destroy(lpIt->second);
            }
            thiz->linkProxies.erase(lpIt);

            auto pruneByLinkId = [id](auto &linkMap) {
                for (auto it = linkMap.begin(); it != linkMap.end();)
                {
                    if (it->second == id)
                    {
                        it = linkMap.erase(it);
                    }
                    else
                    {
                        ++it;
                    }
                }
            };
            for (auto it = thiz->soundInputLinks.begin(); it != thiz->soundInputLinks.end();)
            {
                pruneByLinkId(it->second);
                if (it->second.empty())
                {
                    it = thiz->soundInputLinks.erase(it);
                }
                else
                {
                    ++it;
                }
            }
            for (auto &[app, entry] : thiz->passthroughEntries)
            {
                pruneByLinkId(entry.links);
            }
            pruneByLinkId(thiz->appCapture.links);
            thiz->graphChanged = true;
        }

        if (id == thiz->nullSinkNodeId)
        {
            thiz->nullSinkNodeId = 0;
        }

        if (thiz->nodes->erase(id) > 0)
        {
            thiz->graphChanged = true;
        }
        if (thiz->ports->erase(id) > 0)
        {
            thiz->graphChanged = true;
        }
    }

    bool PipeWire::setup()
    {
        if (!PipeWireApi::setup())
        {
            return false;
        }

        disconnected = false;
        PipeWireApi::init(nullptr, nullptr);
        loop = PipeWireApi::main_loop_new(nullptr);
        if (!loop)
        {
            Fancy::fancy.logTime().failure() << "Failed to create main loop" << std::endl;
            return false;
        }
        context = PipeWireApi::context_new(PipeWireApi::main_loop_get_loop(loop), nullptr, 0);
        if (!context)
        {
            Fancy::fancy.logTime().failure() << "Failed to create context" << std::endl;
            return false;
        }
        core = PipeWireApi::context_connect(context, nullptr, 0);
        if (!core)
        {
            Fancy::fancy.logTime().failure() << "Failed to connect context" << std::endl;
            return false;
        }

        coreEvents = {};
        coreEvents.version = PW_VERSION_CORE_EVENTS;
        coreEvents.info = [](void *data, const pw_core_info *info) {
            if (auto *thiz = reinterpret_cast<PipeWire *>(data))
            {
                thiz->onCoreInfo(info);
            }
        };
        coreEvents.error = [](void *data, std::uint32_t id, [[maybe_unused]] int seq, int res, const char *message) {
            auto *thiz = reinterpret_cast<PipeWire *>(data);
            if (thiz && id == PW_ID_CORE && (res == -EPIPE || res == -ECONNRESET || res == -ESHUTDOWN))
            {
                Fancy::fancy.logTime().warning()
                    << "PipeWire daemon disconnected (" << (message ? message : "connection closed") << ")"
                    << std::endl;
                thiz->disconnected = true;
            }
        };
        pw_core_add_listener(core, &coreListener, &coreEvents, this); // NOLINT
        coreListenerAdded = true;

        registry = pw_core_get_registry(core, PW_VERSION_REGISTRY, 0);
        if (!registry)
        {
            Fancy::fancy.logTime().failure() << "Failed to get registry" << std::endl;
            return false;
        }

        registryEvents.global = onGlobalAdded;
        registryEvents.global_remove = onGlobalRemoved;
        registryEvents.version = PW_VERSION_REGISTRY_EVENTS;

        pw_registry_add_listener(registry, &registryListener, &registryEvents, this); // NOLINT
        registryListenerAdded = true;

        // First sync dumps globals & sends async binds; second sync flushes node/port/metadata info.
        sync();
        sync();

        if (defaultMicrophone.empty())
        {
            Fancy::fancy.logTime().warning() << "Failed to retrieve default microphone" << std::endl;
        }

        return createNullSink();
    }

    int PipeWire::getEventFd() const
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        if (!loop)
        {
            return -1;
        }
        auto *pwLoop = PipeWireApi::main_loop_get_loop(loop);
        return pwLoop ? pw_loop_get_fd(pwLoop) : -1;
    }

    bool PipeWire::isConnected() const
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        return !disconnected && core != nullptr;
    }

    bool PipeWire::processEvents()
    {
        std::unique_lock<std::recursive_mutex> lock(pipewireMutex, std::try_to_lock);
        if (!lock.owns_lock() || !loop || disconnected)
        {
            return false;
        }

        auto *pwLoop = PipeWireApi::main_loop_get_loop(loop);
        if (!pwLoop)
        {
            return false;
        }

        graphChanged = false;
        for (int i = 0; i < 32; ++i)
        {
            const int res = pw_loop_iterate(pwLoop, 0);
            if (res < 0 && res != -EINTR)
            {
                disconnected = true;
                break;
            }
            if (res <= 0)
            {
                break;
            }
        }

        return graphChanged;
    }

    void PipeWire::destroy()
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        if (!loop && !context && !core && !registry && !metadata && !nullSinkProxy && linkProxies.empty() &&
            boundGlobals.empty() && !appCapture.sinkProxy && appCapture.links.empty())
        {
            return;
        }

        if (!mutedMicrophoneName.empty() && registry && core && !disconnected)
        {
            muteInput(false);
        }
        mutedMicrophoneName.clear();

        if (usingSounduxAsDefaultSource && metadata && core && !disconnected)
        {
            revertDefault();
        }
        for (auto &[id, bg] : boundGlobals)
        {
            if (bg)
            {
                spa_hook_remove(&bg->listener);
                if (bg->proxy)
                {
                    PipeWireApi::proxy_destroy(bg->proxy);
                }
            }
        }
        boundGlobals.clear();

        for (auto &[linkId, proxy] : linkProxies)
        {
            if (proxy)
            {
                PipeWireApi::proxy_destroy(proxy);
            }
        }
        for (auto &[app, entry] : passthroughEntries)
        {
            if (entry.gainNodeProxy)
            {
                PipeWireApi::proxy_destroy(entry.gainNodeProxy);
                entry.gainNodeProxy = nullptr;
            }
        }
        if (appCapture.sinkProxy)
        {
            PipeWireApi::proxy_destroy(appCapture.sinkProxy);
            appCapture.sinkProxy = nullptr;
        }
        appCapture = {};
        linkProxies.clear();
        soundInputLinks.clear();
        passthroughEntries.clear();

        if (nullSinkProxy)
        {
            PipeWireApi::proxy_destroy(nullSinkProxy);
            nullSinkProxy = nullptr;
        }
        nullSinkNodeId = 0;
        if (metadata)
        {
            spa_hook_remove(&metadataListener);
            PipeWireApi::proxy_destroy(reinterpret_cast<pw_proxy *>(metadata));
            metadata = nullptr;
            metadataGlobalId = 0;
        }
        if (registry)
        {
            if (registryListenerAdded)
            {
                spa_hook_remove(&registryListener);
                registryListenerAdded = false;
            }
            PipeWireApi::proxy_destroy(reinterpret_cast<pw_proxy *>(registry));
            registry = nullptr;
        }
        if (core)
        {
            if (coreListenerAdded)
            {
                spa_hook_remove(&coreListener);
                coreListenerAdded = false;
            }
            PipeWireApi::core_disconnect(core);
            core = nullptr;
        }
        if (context)
        {
            PipeWireApi::context_destroy(context);
            context = nullptr;
        }
        if (loop)
        {
            PipeWireApi::main_loop_destroy(loop);
            loop = nullptr;
        }
        disconnected = false;
        nodes->clear();
        ports->clear();
    }

    bool PipeWire::createNullSink()
    {
        pw_properties *props = PipeWireApi::properties_new(nullptr, nullptr);
        PipeWireApi::properties_set(props, PW_KEY_MEDIA_CLASS, "Audio/Sink");
        PipeWireApi::properties_set(props, PW_KEY_NODE_NAME, "soundux_sink");
        PipeWireApi::properties_set(props, PW_KEY_NODE_DESCRIPTION, "Cuewire Virtual Sink");
        PipeWireApi::properties_set(props, PW_KEY_FACTORY_NAME, "support.null-audio-sink");
        PipeWireApi::properties_set(props, "audio.position", "FL,FR");
        PipeWireApi::properties_set(props, "node.virtual", "true");
        PipeWireApi::properties_set(props, "object.linger", "false");
        PipeWireApi::properties_set(props, "priority.session", "0");
        PipeWireApi::properties_set(props, "priority.driver", "0");

        if (!createBoundNullSinkNode(props, "null sink", nullSinkProxy, nullSinkNodeId))
        {
            return false;
        }

        for (int attempt = 0; attempt < 30; ++attempt)
        {
            sync();
            std::size_t inCount = 0;
            std::size_t outCount = 0;
            auto nodesSnapshot = this->nodes.copy();
            auto snapshot = this->ports.copy();
            for (const auto &[portId, port] : snapshot)
            {
                if (isNullSinkPort(port, nodesSnapshot))
                {
                    if (port.direction == SPA_DIRECTION_INPUT)
                    {
                        ++inCount;
                    }
                    else if (port.direction == SPA_DIRECTION_OUTPUT)
                    {
                        ++outCount;
                    }
                }
            }
            if (inCount >= 2 && outCount >= 2)
            {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return true;
    }

    bool PipeWire::isNullSinkPort(const Port &port, const std::map<std::uint32_t, Node> &nodesSnapshot) const
    {
        if (nullSinkNodeId != 0)
        {
            return port.parentNode == nullSinkNodeId;
        }
        if (auto it = nodesSnapshot.find(port.parentNode);
            it != nodesSnapshot.end() && it->second.rawName == "soundux_sink")
        {
            return true;
        }
        return port.portAlias.find("soundux_sink") != std::string::npos ||
               port.portAlias.find("Cuewire Virtual Sink") != std::string::npos;
    }

    bool PipeWire::createBoundNullSinkNode(pw_properties *props, const char *errorLabel, pw_proxy *&outProxy,
                                           std::uint32_t &outNodeId)
    {
        outProxy = nullptr;
        outNodeId = 0;

        if (!core || !props)
        {
            if (props)
            {
                PipeWireApi::properties_free(props);
            }
            return false;
        }

        auto *proxy = reinterpret_cast<pw_proxy *>(
            pw_core_create_object(core, "adapter", PW_TYPE_INTERFACE_Node, PW_VERSION_NODE, &props->dict, 0));
        if (!proxy)
        {
            PipeWireApi::properties_free(props);
            return false;
        }

        struct BindState
        {
            bool ok = false;
            std::uint32_t id = 0;
            const char *label = nullptr;
        } state{false, 0, errorLabel};

        spa_hook listener{};
        pw_proxy_events ev = {};
        ev.version = PW_VERSION_PROXY_EVENTS;
        ev.bound = [](void *data, std::uint32_t id) {
            auto *s = reinterpret_cast<BindState *>(data);
            s->ok = true;
            s->id = id;
        };
        ev.error = [](void *data, [[maybe_unused]] int a, [[maybe_unused]] int b, const char *message) {
            auto *s = reinterpret_cast<BindState *>(data);
            Fancy::fancy.logTime().warning()
                << "Failed to create " << (s->label ? s->label : "virtual node") << ": "
                << (message ? message : "unknown") << std::endl;
            s->ok = false;
        };

        PipeWireApi::proxy_add_listener(proxy, &listener, &ev, &state);
        sync();
        spa_hook_remove(&listener);
        PipeWireApi::properties_free(props);

        if (state.ok && state.id != 0)
        {
            outProxy = proxy;
            outNodeId = state.id;
            return true;
        }

        PipeWireApi::proxy_destroy(proxy);
        return false;
    }

    bool PipeWire::createPassthroughGainNode(const std::string &nodeName, pw_proxy *&outProxy,
                                             std::uint32_t &outNodeId)
    {
        pw_properties *props = PipeWireApi::properties_new(nullptr, nullptr);
        PipeWireApi::properties_set(props, PW_KEY_MEDIA_CLASS, "Audio/Sink/Internal");
        PipeWireApi::properties_set(props, PW_KEY_NODE_NAME, nodeName.c_str());
        PipeWireApi::properties_set(props, PW_KEY_FACTORY_NAME, "support.null-audio-sink");
        PipeWireApi::properties_set(props, "audio.position", "FL,FR");
        PipeWireApi::properties_set(props, "monitor.channel-volumes", "true");
        PipeWireApi::properties_set(props, "node.virtual", "true");
        PipeWireApi::properties_set(props, "object.linger", "false");
        return createBoundNullSinkNode(props, "passthrough gain node", outProxy, outNodeId);
    }

    bool PipeWire::createAppCaptureSink(const std::string &nodeName, pw_proxy *&outProxy, std::uint32_t &outNodeId)
    {
        pw_properties *props = PipeWireApi::properties_new(nullptr, nullptr);
        PipeWireApi::properties_set(props, PW_KEY_MEDIA_CLASS, "Audio/Sink");
        PipeWireApi::properties_set(props, PW_KEY_NODE_NAME, nodeName.c_str());
        PipeWireApi::properties_set(props, PW_KEY_NODE_DESCRIPTION, "Cuewire Recorder Capture");
        PipeWireApi::properties_set(props, PW_KEY_FACTORY_NAME, "support.null-audio-sink");
        PipeWireApi::properties_set(props, "audio.position", "FL,FR");
        PipeWireApi::properties_set(props, "node.virtual", "true");
        PipeWireApi::properties_set(props, "object.linger", "false");
        PipeWireApi::properties_set(props, "priority.session", "0");
        PipeWireApi::properties_set(props, "priority.driver", "0");
        return createBoundNullSinkNode(props, "app capture sink", outProxy, outNodeId);
    }

    bool PipeWire::applyPassthroughProps(const PassthroughEntry &entry)
    {
        if (!entry.gainNodeProxy)
        {
            return false;
        }

        const float clamped = std::clamp(entry.volume, 0.0f, 1.0f);
        const float gain = clamped * clamped * clamped;
        float vols[2] = {gain, gain};

        char buffer[1024];
        spa_pod_builder b;
        spa_pod_builder_init(&b, buffer, sizeof(buffer));

        spa_pod_frame f[1];
        spa_pod_builder_push_object(&b, &f[0], SPA_TYPE_OBJECT_Props, SPA_PARAM_Props);
        spa_pod_builder_add(&b, SPA_PROP_mute, SPA_POD_Bool(entry.muted), SPA_PROP_channelVolumes,
                            SPA_POD_Array(sizeof(float), SPA_TYPE_Float, 2, vols), 0);

        auto *param = static_cast<spa_pod *>(spa_pod_builder_pop(&b, &f[0]));
        if (pw_node_set_param(reinterpret_cast<pw_node *>(entry.gainNodeProxy), SPA_PARAM_Props, 0, param) < 0) // NOLINT
        {
            return false;
        }

        sync();
        return true;
    }

    bool PipeWire::deleteLink(std::uint32_t id)
    {
        if (registry)
        {
            pw_registry_destroy(registry, id); // NOLINT
        }
        if (auto it = linkProxies.find(id); it != linkProxies.end())
        {
            if (it->second)
            {
                PipeWireApi::proxy_destroy(it->second);
            }
            linkProxies.erase(it);
        }
        sync();

        return true;
    }

    std::optional<int> PipeWire::linkPorts(std::uint32_t in, std::uint32_t out)
    {
        if (!core || disconnected)
        {
            return std::nullopt;
        }
        pw_properties *props = PipeWireApi::properties_new(nullptr, nullptr);

        PipeWireApi::properties_set(props, PW_KEY_APP_NAME, "soundux");
        PipeWireApi::properties_setf(props, PW_KEY_LINK_INPUT_PORT, "%u", in);
        PipeWireApi::properties_setf(props, PW_KEY_LINK_OUTPUT_PORT, "%u", out);

        auto *proxy = reinterpret_cast<pw_proxy *>(
            pw_core_create_object(core, "link-factory", PW_TYPE_INTERFACE_Link, PW_VERSION_LINK, &props->dict, 0));

        if (!proxy)
        {
            Fancy::fancy.logTime().warning() << "Failed to create link from " << in << " to " << out << std::endl;
            PipeWireApi::properties_free(props);
            return std::nullopt;
        }

        spa_hook listener{};
        std::optional<std::uint32_t> result;

        pw_proxy_events linkEvent = {};
        linkEvent.version = PW_VERSION_PROXY_EVENTS;
        linkEvent.bound = [](void *data, std::uint32_t id) {
            *reinterpret_cast<std::optional<std::uint32_t> *>(data) = id;
        };
        linkEvent.error = [](void *data, [[maybe_unused]] int a, [[maybe_unused]] int b, const char *message) {
            Fancy::fancy.logTime().warning()
                << "Failed to create link: " << (message ? message : "unknown") << std::endl;
            *reinterpret_cast<std::optional<std::uint32_t> *>(data) = std::nullopt;
        };

        PipeWireApi::proxy_add_listener(proxy, &listener, &linkEvent, &result);
        sync();

        spa_hook_remove(&listener);
        PipeWireApi::properties_free(props);

        if (result)
        {
            linkProxies[*result] = proxy;
        }
        else
        {
            PipeWireApi::proxy_destroy(proxy);
        }

        return result;
    }

    std::vector<std::shared_ptr<RecordingApp>> PipeWire::getRecordingApps()
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        sync();
        std::vector<std::shared_ptr<RecordingApp>> rtn;

        auto scopedNodes = nodes.scoped();
        auto scopedPorts = ports.scoped();
        for (const auto &[nodeId, node] : *scopedNodes)
        {
            const auto identity = appIdentity(node.pid, node.applicationBinary, node.applicationIdentifiers,
                                             node.rawName);
            if (!identity.empty() && !isInternalAppName(identity) && !isInternalAppName(node.name) &&
                !isInternalAppName(node.applicationBinary) && !isInternalAppName(node.rawName) &&
                isRecordingStream(node) && !node.isMonitor)
            {
                bool hasInput = false;
                for (const auto &port : nodePorts(*scopedNodes, *scopedPorts, nodeId))
                {
                    if (port.direction == SPA_DIRECTION_INPUT)
                    {
                        hasInput = true;
                        break;
                    }
                }

                if (hasInput)
                {
                    PipeWireRecordingApp app;
                    app.pid = node.pid;
                    app.nodeId = nodeId;
                    app.name = LinuxAudioAppName::formatDisplayName(node.pid, node.name, node.applicationBinary,
                                                                    node.mediaName, node.applicationIdentifiers);
                    if (app.name.empty())
                    {
                        app.name = identity;
                    }
                    app.application = identity;
                    rtn.emplace_back(std::make_shared<PipeWireRecordingApp>(app));
                }
            }
        }

        return rtn;
    }

    std::vector<std::shared_ptr<PlaybackApp>> PipeWire::getPlaybackApps()
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        sync();
        std::vector<std::shared_ptr<PlaybackApp>> rtn;

        auto scopedNodes = nodes.scoped();
        auto scopedPorts = ports.scoped();
        for (const auto &[nodeId, node] : *scopedNodes)
        {
            const auto identity = appIdentity(node.pid, node.applicationBinary, node.applicationIdentifiers,
                                             node.rawName);
            if (!identity.empty() && !isInternalAppName(identity) && !isInternalAppName(node.name) &&
                !isInternalAppName(node.applicationBinary) && !isInternalAppName(node.rawName) &&
                isPlaybackStream(node) && !node.isMonitor)
            {
                bool hasOutput = false;
                for (const auto &port : nodePorts(*scopedNodes, *scopedPorts, nodeId))
                {
                    if (port.direction == SPA_DIRECTION_OUTPUT)
                    {
                        hasOutput = true;
                        break;
                    }
                }

                if (hasOutput)
                {
                    PipeWirePlaybackApp app;
                    app.pid = node.pid;
                    app.nodeId = nodeId;
                    app.name = LinuxAudioAppName::formatDisplayName(node.pid, node.name, node.applicationBinary,
                                                                    node.mediaName, node.applicationIdentifiers);
                    if (app.name.empty())
                    {
                        app.name = identity;
                    }
                    app.application = identity;
                    rtn.emplace_back(std::make_shared<PipeWirePlaybackApp>(app));
                }
            }
        }

        return rtn;
    }

    std::shared_ptr<PlaybackApp> PipeWire::getPlaybackApp(const std::string &app)
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        sync();
        auto scopedNodes = nodes.scoped();
        for (const auto &[nodeId, node] : *scopedNodes)
        {
            const auto identity = appIdentity(node.pid, node.applicationBinary, node.applicationIdentifiers,
                                             node.rawName);
            if (!isPlaybackStream(node) || node.isMonitor || isInternalAppName(identity) ||
                isInternalAppName(node.name) || isInternalAppName(node.applicationBinary) ||
                isInternalAppName(node.rawName))
            {
                continue;
            }
            const bool binaryMatches =
                !LinuxAudioAppName::isRuntimeName(app) && node.applicationBinary == app;
            if (identity == app || binaryMatches)
            {
                PipeWirePlaybackApp app;
                app.pid = node.pid;
                app.nodeId = nodeId;
                app.name = LinuxAudioAppName::formatDisplayName(node.pid, node.name, node.applicationBinary,
                                                                node.mediaName, node.applicationIdentifiers);
                app.application = identity;
                return std::make_shared<PipeWirePlaybackApp>(app);
            }
        }

        return nullptr;
    }

    std::shared_ptr<RecordingApp> PipeWire::getRecordingApp(const std::string &app)
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        sync();
        auto scopedNodes = nodes.scoped();
        for (const auto &[nodeId, node] : *scopedNodes)
        {
            const auto identity = appIdentity(node.pid, node.applicationBinary, node.applicationIdentifiers,
                                             node.rawName);
            if (!isRecordingStream(node) || node.isMonitor || isInternalAppName(identity) ||
                isInternalAppName(node.name) || isInternalAppName(node.applicationBinary) ||
                isInternalAppName(node.rawName))
            {
                continue;
            }
            const bool binaryMatches =
                !LinuxAudioAppName::isRuntimeName(app) && node.applicationBinary == app;
            if (identity == app || binaryMatches)
            {
                PipeWireRecordingApp app;
                app.pid = node.pid;
                app.nodeId = nodeId;
                app.name = LinuxAudioAppName::formatDisplayName(node.pid, node.name, node.applicationBinary,
                                                                node.mediaName, node.applicationIdentifiers);
                app.application = identity;
                return std::make_shared<PipeWireRecordingApp>(app);
            }
        }

        return nullptr;
    }

    bool PipeWire::useAsDefault()
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        usingSounduxAsDefaultSource = true;
        return true;
    }

    bool PipeWire::revertDefault()
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        usingSounduxAsDefaultSource = false;
        if (metadata && !defaultMicrophoneBeforeSoundux.empty())
        {
            auto value = nlohmann::json({{"name", defaultMicrophoneBeforeSoundux}}).dump();
            pw_metadata_set_property(metadata, 0, "default.audio.source", "Spa:String:JSON", value.c_str());
            defaultMicrophone = defaultMicrophoneBeforeSoundux;
            defaultMicrophoneBeforeSoundux.clear();
            sync();
        }
        return true;
    }

    bool PipeWire::muteInput(bool state)
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        if (!registry || !core || disconnected)
        {
            return false;
        }
        const std::string targetMic =
            (!state && !mutedMicrophoneName.empty()) ? mutedMicrophoneName : defaultMicrophone;
        if (targetMic.empty())
        {
            return false;
        }
        auto copy = nodes.copy();
        for (const auto &node : copy)
        {
            if (node.second.rawName == targetMic)
            {
                auto *boundNode =
                    reinterpret_cast<pw_node *>(pw_registry_bind(registry, node.second.id, PW_TYPE_INTERFACE_Node,
                                                                 PW_VERSION_NODE, 0));

                if (boundNode)
                {
                    char buffer[1024];
                    spa_pod_builder b;
                    spa_pod_builder_init(&b, buffer, sizeof(buffer));

                    spa_pod_frame f[1];
                    spa_pod *param{};

                    spa_pod_builder_push_object(&b, &f[0], SPA_TYPE_OBJECT_Props, SPA_PARAM_Props);
                    spa_pod_builder_add(&b, SPA_PROP_mute, SPA_POD_Bool(state), 0);

                    param = static_cast<spa_pod *>(spa_pod_builder_pop(&b, &f[0]));
                    if (pw_node_set_param(boundNode, SPA_PARAM_Props, 0, param) < 0) // NOLINT
                    {
                        PipeWireApi::proxy_destroy(reinterpret_cast<pw_proxy *>(boundNode));
                        return false;
                    }

                    PipeWireApi::proxy_destroy(reinterpret_cast<pw_proxy *>(boundNode));
                    sync();
                    if (state)
                    {
                        mutedMicrophoneName = targetMic;
                    }
                    else
                    {
                        mutedMicrophoneName.clear();
                    }

                    return true;
                }

                break;
            }
        }

        return false;
    }

    bool PipeWire::inputSoundTo(std::shared_ptr<RecordingApp> app)
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        if (!app)
        {
            Fancy::fancy.logTime().warning() << "Invalid app" << std::endl;
            return false;
        }
        if (isInternalAppName(app->application) || isInternalAppName(app->name))
        {
            return false;
        }
        auto pipeWireApp = std::dynamic_pointer_cast<PipeWireRecordingApp>(app);
        if (!pipeWireApp)
        {
            Fancy::fancy.logTime().warning() << "Supplied app was not a Recording App" << std::endl;
            return false;
        }

        sync();
        auto nodes = this->nodes.copy();
        auto ports = this->ports.copy();

        std::set<std::pair<std::uint32_t, std::uint32_t>> desiredLinks;
        for (const auto &[nodeId, node] : nodes)
        {
            const auto identity = appIdentity(node.pid, node.applicationBinary, node.applicationIdentifiers,
                                             node.rawName);
            if (!isRecordingStream(node) || node.isMonitor || isInternalAppName(identity) ||
                isInternalAppName(node.name) || isInternalAppName(node.applicationBinary) ||
                isInternalAppName(node.rawName))
            {
                continue;
            }
            const bool binaryMatches =
                !LinuxAudioAppName::isRuntimeName(app->application) && node.applicationBinary == app->application;
            if (identity != app->application && !binaryMatches)
                continue;

            for (const auto &[portId, port] : ports)
            {
                if (port.direction == SPA_DIRECTION_OUTPUT && isNullSinkPort(port, nodes))
                {
                    for (const auto &nodePort : nodePorts(nodes, ports, nodeId))
                    {
                        if (nodePort.direction == SPA_DIRECTION_INPUT)
                        {
                            if (nodePort.side == Side::UNDEFINED || port.side == Side::UNDEFINED)
                                continue;

                            if (nodePort.side == port.side || nodePort.side == Side::MONO || port.side == Side::MONO)
                            {
                                desiredLinks.emplace(nodePort.id, portId);
                            }
                        }
                    }
                }
            }
        }

        auto &existingLinks = soundInputLinks[app->application];
        for (auto it = existingLinks.begin(); it != existingLinks.end();)
        {
            if (!desiredLinks.count(it->first))
            {
                deleteLink(it->second);
                it = existingLinks.erase(it);
            }
            else
            {
                ++it;
            }
        }

        bool success = false;
        for (const auto &pair : desiredLinks)
        {
            if (existingLinks.count(pair))
            {
                success = true;
                continue;
            }

            if (auto link = linkPorts(pair.first, pair.second))
            {
                success = true;
                existingLinks.emplace(pair, *link);
            }
        }

        if (!success)
        {
            Fancy::fancy.logTime().warning() << "Could not find ports for app " << app->application << std::endl;
            soundInputLinks.erase(app->application);
        }

        return success;
    }

    bool PipeWire::stopSoundInput()
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        for (const auto &[appBinary, links] : soundInputLinks)
        {
            for (const auto &[pair, linkId] : links)
            {
                deleteLink(linkId);
            }
        }
        soundInputLinks.clear();

        return true;
    }

    bool PipeWire::linkPlaybackAppToPorts(const std::string &appId,
                                          const std::vector<std::pair<std::uint32_t, Port>> &targetInputs,
                                          std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> &linkMap)
    {
        if (appId.empty() || targetInputs.empty() || isInternalAppName(appId))
        {
            return false;
        }

        auto nodesSnapshot = this->nodes.copy();
        auto portsSnapshot = this->ports.copy();

        bool anyLinked = false;
        for (const auto &[nodeId, node] : nodesSnapshot)
        {
            const auto identity = appIdentity(node.pid, node.applicationBinary, node.applicationIdentifiers,
                                             node.rawName);
            if (!isPlaybackStream(node) || node.isMonitor || isInternalAppName(identity) ||
                isInternalAppName(node.name) || isInternalAppName(node.applicationBinary) ||
                isInternalAppName(node.rawName))
            {
                continue;
            }
            const bool binaryMatches = !LinuxAudioAppName::isRuntimeName(appId) && node.applicationBinary == appId;
            if (identity != appId && !binaryMatches)
            {
                continue;
            }

            for (const auto &[inPortId, inPort] : targetInputs)
            {
                for (const auto &nodePort : nodePorts(nodesSnapshot, portsSnapshot, nodeId))
                {
                    if (nodePort.direction != SPA_DIRECTION_OUTPUT || nodePort.side == Side::UNDEFINED ||
                        inPort.side == Side::UNDEFINED)
                    {
                        continue;
                    }
                    if (nodePort.side == inPort.side || nodePort.side == Side::MONO || inPort.side == Side::MONO)
                    {
                        const std::pair<std::uint32_t, std::uint32_t> key{inPortId, nodePort.id};
                        if (linkMap.count(key))
                        {
                            anyLinked = true;
                            continue;
                        }
                        if (auto link = linkPorts(inPortId, nodePort.id))
                        {
                            anyLinked = true;
                            linkMap.emplace(key, *link);
                        }
                    }
                }
            }
        }

        return anyLinked;
    }

    bool PipeWire::passthroughFrom(std::shared_ptr<PlaybackApp> app)
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        if (!app)
        {
            Fancy::fancy.logTime().warning() << "Invalid app" << std::endl;
            return false;
        }
        if (isInternalAppName(app->application) || isInternalAppName(app->name))
        {
            return false;
        }

        auto pipeWireApp = std::dynamic_pointer_cast<PipeWirePlaybackApp>(app);
        if (!pipeWireApp)
        {
            Fancy::fancy.logTime().warning() << "Supplied app was not a Playback App" << std::endl;
            return false;
        }

        if (passthroughEntries.count(app->application))
        {
            syncActiveRoutes();
            if (!passthroughEntries.at(app->application).links.empty())
            {
                return true;
            }
            stopPassthrough(app->application);
        }

        PassthroughEntry entry;
        entry.gainNodeName = "soundux_pt_" + std::to_string(++passthroughNodeSeq);
        createPassthroughGainNode(entry.gainNodeName, entry.gainNodeProxy, entry.gainNodeId);
        std::vector<std::pair<std::uint32_t, Port>> gainInputs;
        std::vector<std::pair<std::uint32_t, Port>> gainOutputs;
        if (entry.gainNodeProxy && entry.gainNodeId != 0)
        {
            for (int attempt = 0; attempt < 30; ++attempt)
            {
                sync();
                gainInputs.clear();
                gainOutputs.clear();
                auto snapshot = this->ports.copy();
                for (const auto &[portId, port] : snapshot)
                {
                    if (port.parentNode == entry.gainNodeId ||
                        port.portAlias.find(entry.gainNodeName) != std::string::npos)
                    {
                        if (port.direction == SPA_DIRECTION_INPUT)
                        {
                            gainInputs.emplace_back(portId, port);
                        }
                        else if (port.direction == SPA_DIRECTION_OUTPUT)
                        {
                            gainOutputs.emplace_back(portId, port);
                        }
                    }
                }
                if (gainInputs.size() >= 2 && gainOutputs.size() >= 2)
                {
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }

        bool success = false;
        if (!gainInputs.empty() && !gainOutputs.empty())
        {
            success = linkPlaybackAppToPorts(app->application, gainInputs, entry.links);

            if (success)
            {
                bool gainToSinkLinked = false;
                auto nodesSnapshot = this->nodes.copy();
                auto ports = this->ports.copy();
                for (const auto &[sinkInId, sinkInPort] : ports)
                {
                    if (sinkInPort.direction != SPA_DIRECTION_INPUT || !isNullSinkPort(sinkInPort, nodesSnapshot) ||
                        sinkInPort.side == Side::UNDEFINED)
                    {
                        continue;
                    }
                    for (const auto &[gainOutId, gainOutPort] : gainOutputs)
                    {
                        if (gainOutPort.side == sinkInPort.side || gainOutPort.side == Side::MONO)
                        {
                            if (auto link = linkPorts(sinkInId, gainOutId))
                            {
                                entry.links.emplace(std::make_pair(sinkInId, gainOutId), *link);
                                gainToSinkLinked = true;
                            }
                        }
                    }
                }
                success = gainToSinkLinked;
            }
        }

        // Fall back to direct app -> soundux_sink links if the gain node could not be wired
        if (!success)
        {
            for (const auto &[pair, linkId] : entry.links)
            {
                deleteLink(linkId);
            }
            entry.links.clear();
            if (entry.gainNodeProxy)
            {
                PipeWireApi::proxy_destroy(entry.gainNodeProxy);
                entry.gainNodeProxy = nullptr;
                entry.gainNodeId = 0;
                entry.gainNodeName.clear();
            }

            std::vector<std::pair<std::uint32_t, Port>> sinkInputs;
            auto nodesSnapshot = this->nodes.copy();
            auto ports = this->ports.copy();
            for (const auto &[portId, port] : ports)
            {
                if (port.direction == SPA_DIRECTION_INPUT && isNullSinkPort(port, nodesSnapshot))
                {
                    sinkInputs.emplace_back(portId, port);
                }
            }
            success = linkPlaybackAppToPorts(app->application, sinkInputs, entry.links);
        }

        if (success)
        {
            if (entry.gainNodeProxy)
            {
                applyPassthroughProps(entry);
            }
            passthroughEntries.emplace(app->application, std::move(entry));
        }
        else
        {
            for (const auto &[pair, linkId] : entry.links)
            {
                deleteLink(linkId);
            }
            if (entry.gainNodeProxy)
            {
                PipeWireApi::proxy_destroy(entry.gainNodeProxy);
            }
            Fancy::fancy.logTime().warning() << "Could not find ports for app " << app->application << std::endl;
        }

        return success;
    }

    bool PipeWire::setPassthroughVolume(const std::string &app, float volume)
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        auto it = passthroughEntries.find(app);
        if (it == passthroughEntries.end())
        {
            return false;
        }
        it->second.volume = std::clamp(volume, 0.0f, 1.0f);
        return applyPassthroughProps(it->second);
    }

    bool PipeWire::setPassthroughMuted(const std::string &app, bool muted)
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        auto it = passthroughEntries.find(app);
        if (it == passthroughEntries.end())
        {
            return false;
        }
        it->second.muted = muted;
        return applyPassthroughProps(it->second);
    }

    std::set<std::string> PipeWire::currentlyInputApps()
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        std::set<std::string> rtn;
        for (const auto &[app, links] : soundInputLinks)
        {
            rtn.emplace(app);
        }

        return rtn;
    }
    std::set<std::string> PipeWire::currentlyPassedThrough()
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        std::set<std::string> rtn;
        for (const auto &[app, entry] : passthroughEntries)
        {
            rtn.emplace(app);
        }

        return rtn;
    }

    bool PipeWire::stopPassthrough(const std::string &app)
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        if (auto it = passthroughEntries.find(app); it != passthroughEntries.end())
        {
            for (const auto &[pair, id] : it->second.links)
            {
                deleteLink(id);
            }
            if (it->second.gainNodeProxy)
            {
                PipeWireApi::proxy_destroy(it->second.gainNodeProxy);
            }

            passthroughEntries.erase(it);
            sync();
        }
        else
        {
            Fancy::fancy.logTime().warning() << "Could not find links for application " << app << std::endl;
        }

        return true;
    }

    bool PipeWire::stopAllPassthrough()
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        for (const auto &[appBinary, entry] : passthroughEntries)
        {
            for (const auto &[pair, id] : entry.links)
            {
                deleteLink(id);
            }
            if (entry.gainNodeProxy)
            {
                PipeWireApi::proxy_destroy(entry.gainNodeProxy);
            }
        }

        passthroughEntries.clear();
        sync();
        return true;
    }

    std::optional<std::string> PipeWire::startAppCapture(std::shared_ptr<PlaybackApp> app)
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        stopAppCapture();

        if (!app || !core || isInternalAppName(app->application) || isInternalAppName(app->name))
        {
            return std::nullopt;
        }

        const std::string sinkName = "soundux_rec_" + std::to_string(++appCaptureNodeSeq);
        if (!createAppCaptureSink(sinkName, appCapture.sinkProxy, appCapture.sinkNodeId))
        {
            appCapture = {};
            return std::nullopt;
        }
        appCapture.appId = app->application;
        appCapture.sinkName = sinkName;

        std::vector<std::pair<std::uint32_t, Port>> sinkInputs;
        std::size_t sinkOutputs = 0;
        for (int attempt = 0; attempt < 30; ++attempt)
        {
            sync();
            sinkInputs.clear();
            sinkOutputs = 0;
            auto snapshot = this->ports.copy();
            for (const auto &[portId, port] : snapshot)
            {
                if (port.parentNode == appCapture.sinkNodeId || port.portAlias.find(sinkName) != std::string::npos)
                {
                    if (port.direction == SPA_DIRECTION_INPUT)
                    {
                        sinkInputs.emplace_back(portId, port);
                    }
                    else if (port.direction == SPA_DIRECTION_OUTPUT)
                    {
                        ++sinkOutputs;
                    }
                }
            }
            if (sinkInputs.size() >= 2 && sinkOutputs >= 2)
            {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        const bool success = linkPlaybackAppToPorts(app->application, sinkInputs, appCapture.links);
        if (!success)
        {
            Fancy::fancy.logTime().warning()
                << "Could not find output ports to capture for application " << app->application << std::endl;
            stopAppCapture();
            return std::nullopt;
        }

        sync();
        return sinkName + ".monitor";
    }

    void PipeWire::syncActiveRoutes()
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        if (disconnected || !core || (passthroughEntries.empty() && appCapture.appId.empty()))
        {
            return;
        }

        auto nodesSnapshot = this->nodes.copy();
        auto snapshot = this->ports.copy();
        for (auto &[appId, entry] : passthroughEntries)
        {
            std::vector<std::pair<std::uint32_t, Port>> targetInputs;
            if (entry.gainNodeId == 0 && entry.gainNodeName.empty())
            {
                for (const auto &[portId, port] : snapshot)
                {
                    if (port.direction == SPA_DIRECTION_INPUT && isNullSinkPort(port, nodesSnapshot))
                    {
                        targetInputs.emplace_back(portId, port);
                    }
                }
            }
            else
            {
                for (const auto &[portId, port] : snapshot)
                {
                    if (port.direction == SPA_DIRECTION_INPUT &&
                        (port.parentNode == entry.gainNodeId ||
                         port.portAlias.find(entry.gainNodeName) != std::string::npos))
                    {
                        targetInputs.emplace_back(portId, port);
                    }
                }
            }
            linkPlaybackAppToPorts(appId, targetInputs, entry.links);
        }

        if (!appCapture.appId.empty() && appCapture.sinkNodeId != 0)
        {
            std::vector<std::pair<std::uint32_t, Port>> sinkInputs;
            for (const auto &[portId, port] : snapshot)
            {
                if (port.direction == SPA_DIRECTION_INPUT &&
                    (port.parentNode == appCapture.sinkNodeId ||
                     port.portAlias.find(appCapture.sinkName) != std::string::npos))
                {
                    sinkInputs.emplace_back(portId, port);
                }
            }
            linkPlaybackAppToPorts(appCapture.appId, sinkInputs, appCapture.links);
        }
    }

    void PipeWire::stopAppCapture()
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        const bool hadResources =
            !appCapture.links.empty() || appCapture.sinkProxy != nullptr || !appCapture.sinkName.empty();

        for (const auto &[pair, linkId] : appCapture.links)
        {
            deleteLink(linkId);
        }

        if (appCapture.sinkProxy)
        {
            PipeWireApi::proxy_destroy(appCapture.sinkProxy);
            appCapture.sinkProxy = nullptr;
        }
        appCapture = {};

        if (hadResources)
        {
            sync();
        }
    }
} // namespace Soundux::Objects
#endif
