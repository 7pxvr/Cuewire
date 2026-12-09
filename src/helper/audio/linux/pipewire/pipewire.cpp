#if defined(__linux__)
#include "pipewire.hpp"
#include "pipewire_helpers.hpp"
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
    using namespace PipeWireHelpers;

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

} // namespace Soundux::Objects
#endif
