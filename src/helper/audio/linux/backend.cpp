#if defined(__linux__)
#include "backend.hpp"
#include "pipewire/pipewire.hpp"
#include "pulseaudio/pulseaudio.hpp"
#include <core/enums/enums.hpp>
#include <core/global/globals.hpp>
#include <fancy.hpp>
#include <memory>

namespace Soundux::Objects
{
    std::shared_ptr<AudioBackend> AudioBackend::createInstance(Enums::BackendType backend, bool allowFallback)
    {
        auto tryPulseAudio = []() -> std::pair<std::shared_ptr<PulseAudio>, bool> {
            auto pulseInstance = std::shared_ptr<PulseAudio>(new PulseAudio()); // NOLINT
            if (pulseInstance && pulseInstance->setup())
            {
                if (!pulseInstance->switchOnConnectPresent())
                {
                    if (pulseInstance->loadModules())
                    {
                        return {pulseInstance, true};
                    }
                }
                else
                {
                    return {pulseInstance, true};
                }
            }
            return {pulseInstance, false};
        };

        auto tryPipeWire = []() -> std::shared_ptr<PipeWire> {
            auto pipeWireInstance = std::shared_ptr<PipeWire>(new PipeWire()); // NOLINT
            if (pipeWireInstance->setup())
            {
                return pipeWireInstance;
            }
            pipeWireInstance->destroy();
            return nullptr;
        };

        if (backend == Enums::BackendType::PulseAudio)
        {
            auto [pulseInstance, ready] = tryPulseAudio();
            if (ready)
            {
                return pulseInstance;
            }

            if (allowFallback && pulseInstance && pulseInstance->isRunningPipeWire())
            {
                pulseInstance->destroy();
                if (auto pipeWireInstance = tryPipeWire())
                {
                    Globals::gSettings.audioBackend = Enums::BackendType::PipeWire;
                    return pipeWireInstance;
                }
            }
            else if (pulseInstance)
            {
                pulseInstance->destroy();
            }
        }
        else if (backend == Enums::BackendType::PipeWire)
        {
            if (auto pipeWireInstance = tryPipeWire())
            {
                return pipeWireInstance;
            }

            if (allowFallback)
            {
                auto [pulseInstance, ready] = tryPulseAudio();
                if (ready)
                {
                    Globals::gSettings.audioBackend = Enums::BackendType::PulseAudio;
                    return pulseInstance;
                }
                if (pulseInstance)
                {
                    pulseInstance->destroy();
                }
            }
        }

        Fancy::fancy.logTime().failure() << "Failed to create AudioBackend instance" << std::endl;
        if (allowFallback)
        {
            Globals::gSettings.audioBackend = Enums::BackendType::None;
        }
        return nullptr;
    }
} // namespace Soundux::Objects
#endif
