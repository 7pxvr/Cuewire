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
    static bool isRecordingStream(const Node &node)
    {
        return node.mediaClass == "Stream/Input/Audio";
    }

    static bool isPlaybackStream(const Node &node)
    {
        return node.mediaClass == "Stream/Output/Audio";
    }

    static std::vector<Port> nodePorts(const std::map<std::uint32_t, Node> &nodes,
                                       const std::map<std::uint32_t, Port> &ports, std::uint32_t nodeId)
    {
        std::vector<Port> result;
        if (auto node = nodes.find(nodeId); node != nodes.end())
        {
            for (const auto &[portId, port] : node->second.ports)
            {
                result.emplace_back(port);
            }
        }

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
        if (!core || !loop)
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
                if (id == PW_ID_CORE && seq == *info->second)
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
            while (pending != -1)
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
            auto &self = (~nodes).at(info->id);

            if (const auto *pid = spa_dict_lookup(info->props, "application.process.id"); pid)
            {
                try
                {
                    self.pid = std::stol(pid);
                }
                catch (const std::exception &)
                {
                }
            }
            if (const auto *monitor = spa_dict_lookup(info->props, "stream.monitor"); monitor)
            {
                self.isMonitor = true;
            }
            if (const auto *mediaClass = spa_dict_lookup(info->props, PW_KEY_MEDIA_CLASS); mediaClass)
            {
                self.mediaClass = mediaClass;
            }

            //* Yes this is swapped. (For compatibility reasons)
            if (const auto *appName = spa_dict_lookup(info->props, "application.name"); appName)
            {
                self.name = appName;
            }
            if (const auto *binary = spa_dict_lookup(info->props, "application.process.binary"); binary)
            {
                self.applicationBinary = binary;
            }
            if (const auto *mediaName = spa_dict_lookup(info->props, "media.name"); mediaName)
            {
                self.mediaName = mediaName;
            }

            for (const auto *property :
                 {"application.id", "application.desktop", "application.icon_name", "flatpak.app.id"})
            {
                if (const auto *identifier = spa_dict_lookup(info->props, property); identifier)
                {
                    if (std::find(self.applicationIdentifiers.begin(), self.applicationIdentifiers.end(), identifier) ==
                        self.applicationIdentifiers.end())
                    {
                        self.applicationIdentifiers.emplace_back(identifier);
                    }
                }
            }
        }
    }

    void PipeWire::onPortInfo(const pw_port_info *info)
    {
        if (info && info->props && (~ports).find(info->id) != (~ports).end())
        {
            auto &self = (~ports).at(info->id);
            self.direction = info->direction;

            if (const auto *nodeId = spa_dict_lookup(info->props, "node.id"); nodeId)
            {
                try
                {
                    self.parentNode = std::stol(nodeId);
                }
                catch (const std::exception &)
                {
                }
            }
            if (const auto *rawPortName = spa_dict_lookup(info->props, "port.name"); rawPortName)
            {
                auto portName = std::string(rawPortName);

                if (!portName.empty())
                {
                    if (portName.back() == '1' || portName.back() == 'L')
                    {
                        self.side = Side::LEFT;
                    }
                    else if (portName.back() == '2' || portName.back() == 'R')
                    {
                        self.side = Side::RIGHT;
                    }
                    else if (portName.size() >= 4 && portName.find("MONO", portName.size() - 4) != std::string::npos)
                    {
                        self.side = Side::MONO;
                    }
                }
            }
            if (const auto *portAlias = spa_dict_lookup(info->props, "port.alias"); portAlias)
            {
                self.portAlias = std::string(portAlias);
            }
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
        if (thiz && props)
        {
            if (strcmp(type, PW_TYPE_INTERFACE_Core) == 0)
            {
                spa_hook listener{};
                pw_core_events events = {};

                events.info = [](void *data, const pw_core_info *info) {
                    auto *thiz = reinterpret_cast<PipeWire *>(data);
                    if (thiz)
                    {
                        thiz->onCoreInfo(info);
                    }
                };
                events.version = PW_VERSION_CORE_EVENTS;
                auto *boundCore = reinterpret_cast<pw_core *>(
                    pw_registry_bind(thiz->registry, id, type, PW_VERSION_CORE, sizeof(PipeWire)));

                if (boundCore)
                {
                    pw_core_add_listener(boundCore, &listener, &events, thiz); // NOLINT
                    thiz->sync();
                    spa_hook_remove(&listener);
                    PipeWireApi::proxy_destroy(reinterpret_cast<pw_proxy *>(boundCore));
                }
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
                        if (thiz && key && value)
                        {
                            if (strcmp(key, "default.audio.source") == 0)
                            {
                                auto parsedValue = nlohmann::json::parse(value, nullptr, false);
                                if (!parsedValue.is_discarded() && parsedValue.contains("name") &&
                                    parsedValue["name"].is_string())
                                {
                                    auto name = parsedValue["name"].get<std::string>();

                                    thiz->defaultMicrophone = name;
                                    Fancy::fancy.logTime().message() << "Found default device: " << name << std::endl;
                                }
                            }
                        }
                        return 0;
                    };

                    thiz->metadata = reinterpret_cast<pw_metadata *>(
                        pw_registry_bind(thiz->registry, id, type, PW_VERSION_METADATA, sizeof(PipeWire)));

                    if (thiz->metadata)
                    {
                        thiz->metadataGlobalId = id;
                        pw_metadata_add_listener(thiz->metadata, &thiz->metadataListener, &thiz->metadataEvents,
                                                 thiz); // NOLINT
                        thiz->sync();
                    }
                }
            }
            if (strcmp(type, PW_TYPE_INTERFACE_Node) == 0)
            {
                const auto *name = spa_dict_lookup(props, PW_KEY_NODE_NAME);
                if (name && strstr(name, "soundux"))
                {
                    return;
                }

                Node node;
                node.id = id;
                node.rawName = name ? name : "";

                spa_hook listener{};
                pw_node_events events = {};

                events.info = [](void *data, const pw_node_info *info) {
                    auto *thiz = reinterpret_cast<PipeWire *>(data);
                    if (thiz)
                    {
                        thiz->onNodeInfo(info);
                    }
                };
                events.version = PW_VERSION_NODE_EVENTS;
                auto *boundNode = reinterpret_cast<pw_node *>(
                    pw_registry_bind(thiz->registry, id, type, PW_VERSION_NODE, sizeof(PipeWire)));

                if (boundNode)
                {
                    thiz->nodes->emplace(id, node);
                    pw_node_add_listener(boundNode, &listener, &events, thiz); // NOLINT
                    thiz->sync();
                    spa_hook_remove(&listener);
                    PipeWireApi::proxy_destroy(reinterpret_cast<pw_proxy *>(boundNode));
                    thiz->graphChanged = true;
                }
            }
            if (strcmp(type, PW_TYPE_INTERFACE_Port) == 0)
            {
                Port port;
                port.id = id;

                spa_hook listener{};
                pw_port_events events = {};

                events.info = [](void *data, const pw_port_info *info) {
                    auto *thiz = reinterpret_cast<PipeWire *>(data);
                    if (thiz)
                    {
                        thiz->onPortInfo(info);
                    }
                };
                events.version = PW_VERSION_PORT_EVENTS;

                auto *boundPort = reinterpret_cast<pw_port *>(
                    pw_registry_bind(thiz->registry, id, type, PW_VERSION_PORT, sizeof(PipeWire)));

                if (boundPort)
                {
                    thiz->ports->emplace(id, port);
                    pw_port_add_listener(boundPort, &listener, &events, thiz); // NOLINT
                    thiz->sync();
                    spa_hook_remove(&listener);
                    PipeWireApi::proxy_destroy(reinterpret_cast<pw_proxy *>(boundPort));

                    auto scopedNodes = thiz->nodes.scoped();
                    auto scopedPorts = thiz->ports.scoped();
                    if (scopedPorts->find(id) != scopedPorts->end())
                    {
                        auto &port = scopedPorts->at(id);
                        if (port.parentNode > 0 && scopedNodes->find(port.parentNode) != scopedNodes->end())
                        {
                            auto &node = scopedNodes->at(port.parentNode);
                            node.ports.emplace(id, port);
                            scopedPorts->erase(id);
                        }
                    }
                    thiz->graphChanged = true;
                }
            }
        }
    }

    void PipeWire::onGlobalRemoved(void *data, std::uint32_t id)
    {
        auto *thiz = reinterpret_cast<PipeWire *>(data);
        if (thiz)
        {
            if (thiz->metadata && id == thiz->metadataGlobalId)
            {
                spa_hook_remove(&thiz->metadataListener);
                PipeWireApi::proxy_destroy(reinterpret_cast<pw_proxy *>(thiz->metadata));
                thiz->metadata = nullptr;
                thiz->metadataGlobalId = 0;
            }
            auto scopedNodes = thiz->nodes.scoped();
            if (scopedNodes->find(id) != scopedNodes->end())
            {
                scopedNodes->erase(id);
                thiz->graphChanged = true;
            }

            auto scopedPorts = thiz->ports.scoped();
            if (scopedPorts->find(id) != scopedPorts->end())
            {
                scopedPorts->erase(id);
                thiz->graphChanged = true;
            }

            for (auto &[nodeId, node] : *scopedNodes)
            {
                if (node.ports.erase(id) > 0)
                {
                    thiz->graphChanged = true;
                    break;
                }
            }
        }
    }

    bool PipeWire::setup()
    {
        if (!PipeWireApi::setup())
        {
            return false;
        }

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

    bool PipeWire::processEvents()
    {
        std::unique_lock<std::recursive_mutex> lock(pipewireMutex, std::try_to_lock);
        if (!lock.owns_lock() || !loop)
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
            if (pw_loop_iterate(pwLoop, 0) <= 0)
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
            !appCapture.sinkProxy && appCapture.links.empty())
        {
            return;
        }

        if (usingSounduxAsDefaultSource && metadata && core)
        {
            revertDefault();
        }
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
        nodes->clear();
        ports->clear();
    }

    bool PipeWire::createNullSink()
    {
        pw_properties *props = PipeWireApi::properties_new(nullptr, nullptr);

        PipeWireApi::properties_set(props, PW_KEY_MEDIA_CLASS, "Audio/Sink");
        PipeWireApi::properties_set(props, PW_KEY_NODE_NAME, "soundux_sink");
        PipeWireApi::properties_set(props, PW_KEY_FACTORY_NAME, "support.null-audio-sink");

        auto *proxy = reinterpret_cast<pw_proxy *>(
            pw_core_create_object(core, "adapter", PW_TYPE_INTERFACE_Node, PW_VERSION_NODE, &props->dict, 0));

        if (!proxy)
        {
            Fancy::fancy.logTime().failure() << "Failed to create null sink node" << std::endl;
            PipeWireApi::properties_free(props);
            return false;
        }

        spa_hook listener{};
        bool success = false;
        pw_proxy_events linkEvent = {};
        linkEvent.version = PW_VERSION_PROXY_EVENTS;
        linkEvent.bound = [](void *data, [[maybe_unused]] std::uint32_t id) { *reinterpret_cast<bool *>(data) = true; };
        linkEvent.error = [](void *data, [[maybe_unused]] int a, [[maybe_unused]] int b, const char *message) {
            Fancy::fancy.logTime().failure()
                << "Failed to create null sink: " << (message ? message : "unknown") << std::endl;
            *reinterpret_cast<bool *>(data) = false;
        };

        PipeWireApi::proxy_add_listener(proxy, &listener, &linkEvent, &success);
        sync();

        spa_hook_remove(&listener);
        PipeWireApi::properties_free(props);

        if (success)
        {
            nullSinkProxy = proxy;
        }
        else
        {
            PipeWireApi::proxy_destroy(proxy);
        }

        return success;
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
        PipeWireApi::properties_set(props, PW_KEY_NODE_DESCRIPTION, "Soundux Recorder Capture");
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
            if (!identity.empty() && isRecordingStream(node) && !node.isMonitor)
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
            if (!identity.empty() && isPlaybackStream(node) && !node.isMonitor)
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
            if (!isPlaybackStream(node))
            {
                continue;
            }
            if (appIdentity(node.pid, node.applicationBinary, node.applicationIdentifiers, node.rawName) == app ||
                node.applicationBinary == app)
            {
                PipeWirePlaybackApp app;
                app.pid = node.pid;
                app.nodeId = nodeId;
                app.name = LinuxAudioAppName::formatDisplayName(node.pid, node.name, node.applicationBinary,
                                                                node.mediaName, node.applicationIdentifiers);
                app.application = appIdentity(node.pid, node.applicationBinary, node.applicationIdentifiers,
                                              node.rawName);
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
            if (!isRecordingStream(node))
            {
                continue;
            }
            if (appIdentity(node.pid, node.applicationBinary, node.applicationIdentifiers, node.rawName) == app ||
                node.applicationBinary == app)
            {
                PipeWireRecordingApp app;
                app.pid = node.pid;
                app.nodeId = nodeId;
                app.name = LinuxAudioAppName::formatDisplayName(node.pid, node.name, node.applicationBinary,
                                                                node.mediaName, node.applicationIdentifiers);
                app.application = appIdentity(node.pid, node.applicationBinary, node.applicationIdentifiers,
                                              node.rawName);
                return std::make_shared<PipeWireRecordingApp>(app);
            }
        }

        return nullptr;
    }

    bool PipeWire::useAsDefault()
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        if (!metadata)
        {
            Fancy::fancy.logTime().warning()
                << "Could not set default source because PipeWire metadata is unavailable" << std::endl;
            return false;
        }

        constexpr auto sounduxMonitor = "soundux_sink.monitor";
        if (!usingSounduxAsDefaultSource && !defaultMicrophone.empty() && defaultMicrophone != sounduxMonitor)
        {
            defaultMicrophoneBeforeSoundux = defaultMicrophone;
        }

        auto value = nlohmann::json({{"name", sounduxMonitor}}).dump();
        auto liveResult =
            pw_metadata_set_property(metadata, 0, "default.audio.source", "Spa:String:JSON", value.c_str());
        auto configuredResult =
            pw_metadata_set_property(metadata, 0, "default.configured.audio.source", "Spa:String:JSON", value.c_str());
        if (liveResult < 0 || configuredResult < 0)
        {
            Fancy::fancy.logTime().warning()
                << "Failed to set PipeWire default source to " << sounduxMonitor << std::endl;
            return false;
        }

        usingSounduxAsDefaultSource = true;
        defaultMicrophone = sounduxMonitor;
        sync();
        return true;
    }

    bool PipeWire::revertDefault()
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        if (!metadata || defaultMicrophoneBeforeSoundux.empty())
        {
            usingSounduxAsDefaultSource = false;
            return true;
        }

        auto value = nlohmann::json({{"name", defaultMicrophoneBeforeSoundux}}).dump();
        auto liveResult =
            pw_metadata_set_property(metadata, 0, "default.audio.source", "Spa:String:JSON", value.c_str());
        auto configuredResult =
            pw_metadata_set_property(metadata, 0, "default.configured.audio.source", "Spa:String:JSON", value.c_str());
        if (liveResult < 0 || configuredResult < 0)
        {
            Fancy::fancy.logTime().warning()
                << "Failed to restore PipeWire default source to " << defaultMicrophoneBeforeSoundux << std::endl;
            return false;
        }

        defaultMicrophone = defaultMicrophoneBeforeSoundux;
        defaultMicrophoneBeforeSoundux.clear();
        usingSounduxAsDefaultSource = false;
        sync();
        return true;
    }

    bool PipeWire::muteInput(bool state)
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        // TODO(pipewire): Research if it's possible to mute the device instead of the node.
        auto copy = nodes.copy();
        for (const auto &node : copy)
        {
            if (node.second.rawName == defaultMicrophone)
            {
                auto *boundNode = reinterpret_cast<pw_node *>(pw_registry_bind(
                    registry, node.second.id, PW_TYPE_INTERFACE_Node, PW_VERSION_NODE, sizeof(PipeWire)));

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
        auto pipeWireApp = std::dynamic_pointer_cast<PipeWireRecordingApp>(app);
        if (!pipeWireApp)
        {
            Fancy::fancy.logTime().warning() << "Supplied app was not a Recording App" << std::endl;
            return false;
        }

        sync();
        auto nodes = this->nodes.copy();
        auto ports = this->ports.copy();

        std::map<std::uint32_t, std::uint32_t> desiredTargetToSourcePort;
        for (const auto &[nodeId, node] : nodes)
        {
            if (!isRecordingStream(node))
            {
                continue;
            }
            if (appIdentity(node.pid, node.applicationBinary, node.applicationIdentifiers, node.rawName) !=
                    app->application &&
                node.applicationBinary != app->application)
                continue;

            for (const auto &[portId, port] : ports)
            {
                if (port.direction == SPA_DIRECTION_OUTPUT && port.portAlias.find("soundux_sink") != std::string::npos)
                {
                    for (const auto &nodePort : nodePorts(nodes, ports, nodeId))
                    {
                        if (desiredTargetToSourcePort.count(nodePort.id))
                        {
                            continue;
                        }

                        if (nodePort.direction == SPA_DIRECTION_INPUT)
                        {
                            if (nodePort.side == Side::UNDEFINED || port.side == Side::UNDEFINED)
                                continue;

                            if (nodePort.side == port.side || nodePort.side == Side::MONO)
                            {
                                desiredTargetToSourcePort.emplace(nodePort.id, portId);
                            }
                        }
                    }
                }
            }
        }

        auto &existingLinks = soundInputLinks[app->application];
        for (auto it = existingLinks.begin(); it != existingLinks.end();)
        {
            if (!desiredTargetToSourcePort.count(it->first))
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
        for (const auto &[targetPortId, sourcePortId] : desiredTargetToSourcePort)
        {
            if (existingLinks.count(targetPortId))
            {
                success = true;
                continue;
            }

            if (auto link = linkPorts(targetPortId, sourcePortId))
            {
                success = true;
                existingLinks.emplace(targetPortId, *link);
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
            for (const auto &[targetPortId, linkId] : links)
            {
                deleteLink(linkId);
            }
        }
        soundInputLinks.clear();

        return true;
    }

    bool PipeWire::passthroughFrom(std::shared_ptr<PlaybackApp> app)
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        if (!app)
        {
            Fancy::fancy.logTime().warning() << "Invalid app" << std::endl;
            return false;
        }

        auto pipeWireApp = std::dynamic_pointer_cast<PipeWirePlaybackApp>(app);
        if (!pipeWireApp)
        {
            Fancy::fancy.logTime().warning() << "Supplied app was not a Playback App" << std::endl;
            return false;
        }

        if (passthroughEntries.count(app->application) && !passthroughEntries.at(app->application).links.empty())
        {
            return true;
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

        auto nodes = this->nodes.copy();
        auto ports = this->ports.copy();

        bool success = false;
        if (!gainInputs.empty() && !gainOutputs.empty())
        {
            for (const auto &[nodeId, node] : nodes)
            {
                if (!isPlaybackStream(node))
                {
                    continue;
                }
                if (appIdentity(node.pid, node.applicationBinary, node.applicationIdentifiers, node.rawName) !=
                        app->application &&
                    node.applicationBinary != app->application)
                    continue;

                std::set<std::uint32_t> linkedSourcePorts;
                for (const auto &[inPortId, inPort] : gainInputs)
                {
                    for (const auto &nodePort : nodePorts(nodes, ports, nodeId))
                    {
                        if (linkedSourcePorts.count(nodePort.id) || nodePort.side == Side::UNDEFINED ||
                            inPort.side == Side::UNDEFINED || nodePort.direction != SPA_DIRECTION_OUTPUT)
                        {
                            continue;
                        }
                        if (nodePort.side == inPort.side || nodePort.side == Side::MONO)
                        {
                            if (auto link = linkPorts(inPortId, nodePort.id))
                            {
                                success = true;
                                linkedSourcePorts.emplace(nodePort.id);
                                entry.links.emplace_back(*link);
                            }
                        }
                    }
                }
            }

            if (success)
            {
                for (const auto &[sinkInId, sinkInPort] : ports)
                {
                    if (sinkInPort.direction != SPA_DIRECTION_INPUT ||
                        sinkInPort.portAlias.find("soundux_sink") == std::string::npos ||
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
                                entry.links.emplace_back(*link);
                            }
                        }
                    }
                }
            }
        }

        // Fall back to direct app -> soundux_sink links if the gain node could not be wired
        if (!success)
        {
            for (const auto &linkId : entry.links)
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

            for (const auto &[nodeId, node] : nodes)
            {
                if (!isPlaybackStream(node))
                {
                    continue;
                }
                if (appIdentity(node.pid, node.applicationBinary, node.applicationIdentifiers, node.rawName) !=
                        app->application &&
                    node.applicationBinary != app->application)
                    continue;

                std::set<std::uint32_t> linkedSourcePorts;
                for (const auto &[portId, port] : ports)
                {
                    if (port.direction == SPA_DIRECTION_INPUT &&
                        port.portAlias.find("soundux_sink") != std::string::npos)
                    {
                        for (const auto &nodePort : nodePorts(nodes, ports, nodeId))
                        {
                            if (linkedSourcePorts.count(nodePort.id) || nodePort.side == Side::UNDEFINED ||
                                port.side == Side::UNDEFINED || nodePort.direction != SPA_DIRECTION_OUTPUT)
                            {
                                continue;
                            }
                            if (nodePort.side == port.side || nodePort.side == Side::MONO)
                            {
                                if (auto link = linkPorts(portId, nodePort.id))
                                {
                                    success = true;
                                    linkedSourcePorts.emplace(nodePort.id);
                                    entry.links.emplace_back(*link);
                                }
                            }
                        }
                    }
                }
            }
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
            for (const auto &linkId : entry.links)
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
            for (const auto &id : it->second.links)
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
            for (const auto &id : entry.links)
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

        if (!app || !core)
        {
            return std::nullopt;
        }

        const std::string sinkName = "soundux_rec_" + std::to_string(++appCaptureNodeSeq);
        if (!createAppCaptureSink(sinkName, appCapture.sinkProxy, appCapture.sinkNodeId))
        {
            appCapture = {};
            return std::nullopt;
        }
        appCapture.sinkName = sinkName;

        std::vector<std::pair<std::uint32_t, Port>> sinkInputs;
        for (int attempt = 0; attempt < 30; ++attempt)
        {
            sync();
            sinkInputs.clear();
            auto snapshot = this->ports.copy();
            for (const auto &[portId, port] : snapshot)
            {
                if (port.direction == SPA_DIRECTION_INPUT &&
                    (port.parentNode == appCapture.sinkNodeId || port.portAlias.find(sinkName) != std::string::npos))
                {
                    sinkInputs.emplace_back(portId, port);
                }
            }
            if (sinkInputs.size() >= 2)
            {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        auto nodesSnapshot = this->nodes.copy();
        auto portsSnapshot = this->ports.copy();
        bool success = false;

        if (!sinkInputs.empty())
        {
            for (const auto &[nodeId, node] : nodesSnapshot)
            {
                if (!isPlaybackStream(node) || node.isMonitor)
                {
                    continue;
                }
                if (appIdentity(node.pid, node.applicationBinary, node.applicationIdentifiers, node.rawName) !=
                        app->application &&
                    node.applicationBinary != app->application)
                {
                    continue;
                }

                std::set<std::uint32_t> linkedSourcePorts;
                for (const auto &[inPortId, inPort] : sinkInputs)
                {
                    for (const auto &nodePort : nodePorts(nodesSnapshot, portsSnapshot, nodeId))
                    {
                        if (linkedSourcePorts.count(nodePort.id) || nodePort.side == Side::UNDEFINED ||
                            inPort.side == Side::UNDEFINED || nodePort.direction != SPA_DIRECTION_OUTPUT)
                        {
                            continue;
                        }
                        if (nodePort.side == inPort.side || nodePort.side == Side::MONO)
                        {
                            if (auto link = linkPorts(inPortId, nodePort.id))
                            {
                                success = true;
                                linkedSourcePorts.emplace(nodePort.id);
                                appCapture.links.emplace_back(*link);
                            }
                        }
                    }
                }
            }
        }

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

    void PipeWire::stopAppCapture()
    {
        std::lock_guard<std::recursive_mutex> lock(pipewireMutex);
        const bool hadResources =
            !appCapture.links.empty() || appCapture.sinkProxy != nullptr || !appCapture.sinkName.empty();

        for (const auto &linkId : appCapture.links)
        {
            deleteLink(linkId);
        }
        appCapture.links.clear();

        if (appCapture.sinkProxy)
        {
            PipeWireApi::proxy_destroy(appCapture.sinkProxy);
            appCapture.sinkProxy = nullptr;
        }
        appCapture.sinkNodeId = 0;
        appCapture.sinkName.clear();

        if (hadResources)
        {
            sync();
        }
    }
} // namespace Soundux::Objects
#endif
