#pragma once
#if defined(__linux__)
#include "../backend.hpp"
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>
#include <var_guard.hpp>
#include <vector>

#include <pipewire/extensions/metadata.h>
#include <pipewire/global.h>
#include <pipewire/pipewire.h>
#include <spa/param/props.h>
#include <spa/pod/builder.h>

// TODO(pipewire):
//* From the pipewire news of 0.3.26
//*   - The link factory can now also make links between nodes and
//*     ports by name so that it can be used in scripts.
//*
//* Maybe we could try to make use of that, it could reduce loc.

namespace Soundux
{
    namespace Objects
    {
        enum class Side
        {
            UNDEFINED,
            LEFT,
            RIGHT,
            MONO,
        };

        struct Port
        {
            std::uint32_t id = 0;
            std::string portAlias;
            spa_direction direction = static_cast<spa_direction>(-1);
            Side side = Side::UNDEFINED;
            std::uint32_t parentNode = 0;
        };

        struct Node
        {
            std::uint32_t id = 0;
            std::string name;
            std::uint32_t pid = 0;
            std::string rawName;
            bool isMonitor = false;
            std::string mediaClass;
            std::string mediaName;
            std::string applicationBinary;
            std::vector<std::string> applicationIdentifiers;
        };

        struct PipeWirePlaybackApp : public PlaybackApp
        {
            std::uint32_t pid;
            std::uint32_t nodeId;
            ~PipeWirePlaybackApp() override = default;
        };
        struct PipeWireRecordingApp : public RecordingApp
        {
            std::uint32_t pid;
            std::uint32_t nodeId;
            ~PipeWireRecordingApp() override = default;
        };

        class PipeWire : public AudioBackend
        {
            friend class AudioBackend;

          private:
            pw_core *core = nullptr;
            pw_main_loop *loop = nullptr;
            pw_context *context = nullptr;
            pw_registry *registry = nullptr;
            pw_metadata *metadata = nullptr;
            std::uint32_t metadataGlobalId = 0;
            pw_proxy *nullSinkProxy = nullptr;
            std::uint32_t nullSinkNodeId = 0;
            std::uint32_t version = 0;
            std::string defaultMicrophone;
            std::string defaultMicrophoneBeforeSoundux;
            std::string mutedMicrophoneName;

            spa_hook coreListener{};
            bool coreListenerAdded = false;
            pw_core_events coreEvents{};
            spa_hook registryListener{};
            bool registryListenerAdded = false;
            pw_registry_events registryEvents{};
            spa_hook metadataListener{};
            pw_metadata_events metadataEvents{};
            bool usingSounduxAsDefaultSource = false;
            bool graphChanged = false;
            bool disconnected = false;

          private:
            sxl::var_guard<std::map<std::uint32_t, Node>> nodes;
            sxl::var_guard<std::map<std::uint32_t, Port>> ports;

            void onNodeInfo(const pw_node_info *);
            void onPortInfo(const pw_port_info *);
            void onCoreInfo(const pw_core_info *);

          private:
            struct BoundGlobal
            {
                pw_proxy *proxy = nullptr;
                spa_hook listener{};
            };

            struct PassthroughEntry
            {
                pw_proxy *gainNodeProxy = nullptr;
                std::uint32_t gainNodeId = 0;
                std::string gainNodeName;
                std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> links;
                float volume = 1.0f;
                bool muted = false;
            };
            struct AppCaptureEntry
            {
                std::string appId;
                pw_proxy *sinkProxy = nullptr;
                std::uint32_t sinkNodeId = 0;
                std::string sinkName;
                std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> links;
            };

            mutable std::recursive_mutex pipewireMutex;
            std::map<std::uint32_t, std::unique_ptr<BoundGlobal>> boundGlobals;
            std::map<std::uint32_t, pw_proxy *> linkProxies;
            std::map<std::string, std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t>> soundInputLinks;
            std::map<std::string, PassthroughEntry> passthroughEntries;
            AppCaptureEntry appCapture;
            std::uint32_t passthroughNodeSeq = 0;
            std::uint32_t appCaptureNodeSeq = 0;

          private:
            void sync();
            bool createNullSink();
            bool isNullSinkPort(const Port &port, const std::map<std::uint32_t, Node> &nodesSnapshot) const;
            bool createBoundNullSinkNode(pw_properties *props, const char *errorLabel, pw_proxy *&outProxy,
                                         std::uint32_t &outNodeId);
            bool createPassthroughGainNode(const std::string &nodeName, pw_proxy *&outProxy, std::uint32_t &outNodeId);
            bool createAppCaptureSink(const std::string &nodeName, pw_proxy *&outProxy, std::uint32_t &outNodeId);
            bool applyPassthroughProps(const PassthroughEntry &entry);
            bool linkPlaybackAppToPorts(const std::string &appId,
                                        const std::vector<std::pair<std::uint32_t, Port>> &targetInputs,
                                        std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> &linkMap);
            bool deleteLink(std::uint32_t);
            std::optional<int> linkPorts(std::uint32_t, std::uint32_t);

            static void onGlobalRemoved(void *, std::uint32_t);
            static void onGlobalAdded(void *, std::uint32_t, std::uint32_t, const char *, std::uint32_t,
                                      const spa_dict *);

          protected:
            bool setup() override;

          public:
            PipeWire() = default;
            ~PipeWire() override { destroy(); }
            void destroy() override;

            bool useAsDefault() override;
            bool revertDefault() override;
            bool muteInput(bool state) override;

            std::set<std::string> currentlyInputApps() override;
            std::set<std::string> currentlyPassedThrough() override;

            bool stopAllPassthrough() override;
            bool stopPassthrough(const std::string &app) override;
            bool passthroughFrom(std::shared_ptr<PlaybackApp> app) override;
            bool setPassthroughVolume(const std::string &app, float volume) override;
            bool setPassthroughMuted(const std::string &app, bool muted) override;
            bool supportsPassthroughGain() const override
            {
                return true;
            }
            bool supportsAppCapture() const override
            {
                return true;
            }
            std::optional<std::string> startAppCapture(std::shared_ptr<PlaybackApp> app) override;
            void stopAppCapture() override;

            bool stopSoundInput() override;
            bool inputSoundTo(std::shared_ptr<RecordingApp> app) override;

            std::shared_ptr<PlaybackApp> getPlaybackApp(const std::string &app) override;
            std::shared_ptr<RecordingApp> getRecordingApp(const std::string &app) override;

            std::vector<std::shared_ptr<PlaybackApp>> getPlaybackApps() override;
            std::vector<std::shared_ptr<RecordingApp>> getRecordingApps() override;

            int getEventFd() const override;
            bool processEvents() override;
            bool isConnected() const override;
            void syncActiveRoutes() override;
        };
    } // namespace Objects
} // namespace Soundux
#endif
