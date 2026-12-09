#define STB_VORBIS_HEADER_ONLY
#include <extras/stb_vorbis.c>

#include "audio.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <core/global/globals.hpp>
#include <cstring>
#include <fancy.hpp>
#include <thread>
#if defined(_WIN32)
#include <helper/misc/misc.hpp>
#endif

#define MINIAUDIO_IMPLEMENTATION
#include <miniaudio.h>

#undef STB_VORBIS_HEADER_ONLY
#include <extras/stb_vorbis.c>

namespace Soundux::Objects
{
#if defined(_WIN32)
    using Soundux::Helpers::widen;
#endif

    namespace
    {
        bool initFloatDecoder(const std::string &path, ma_decoder *decoder)
        {
            auto config = ma_decoder_config_init(ma_format_f32, 0, 0);
#if defined(_WIN32)
            return ma_decoder_init_file_w(widen(path).c_str(), &config, decoder) == MA_SUCCESS;
#else
            return ma_decoder_init_file(path.c_str(), &config, decoder) == MA_SUCCESS;
#endif
        }
    } // namespace

    float Audio::computeEffectiveVolume(const Objects::Sound &sound, bool isRemote)
    {
        if ((isRemote && Globals::gSettings.remoteMuted) || (!isRemote && Globals::gSettings.localMuted))
        {
            return 0.0f;
        }

        const int rawPercent =
            isRemote ? sound.remoteVolume.value_or(Globals::gSettings.remoteVolume)
                     : sound.localVolume.value_or(Globals::gSettings.localVolume);
        float base = static_cast<float>(rawPercent) / 100.0f;

        if (Globals::gSettings.normalizeVolume && sound.loudnessDb && std::isfinite(*sound.loudnessDb) &&
            std::isfinite(Globals::gSettings.normalizeTargetDb))
        {
            const float gain =
                std::clamp(std::pow(10.0f, (Globals::gSettings.normalizeTargetDb - *sound.loudnessDb) / 20.0f),
                           0.1f, 3.0f);
            base *= gain;
        }

        return std::clamp(base, 0.0f, 3.0f);
    }

    std::optional<std::uint64_t> Audio::getDurationMs(const std::string &path)
    {
        ma_decoder decoder;
        if (!initFloatDecoder(path, &decoder))
        {
            return std::nullopt;
        }

        const ma_uint32 channels = std::max<ma_uint32>(1, decoder.outputChannels);
        const std::uint64_t sampleRate = std::max<ma_uint64>(1, decoder.outputSampleRate);

        ma_uint64 totalFrames = 0;
        ma_decoder_get_length_in_pcm_frames(&decoder, &totalFrames);
        if (totalFrames == 0)
        {
            std::vector<float> countBuf(4096ULL * channels);
            for (;;)
            {
                ma_uint64 readCount = 0;
                const ma_result res = ma_decoder_read_pcm_frames(&decoder, countBuf.data(), 4096, &readCount);
                if ((res != MA_SUCCESS && res != MA_AT_END) || readCount == 0)
                {
                    break;
                }
                totalFrames += readCount;
                if (res == MA_AT_END)
                {
                    break;
                }
            }
        }

        ma_decoder_uninit(&decoder);

        if (totalFrames == 0)
        {
            return std::nullopt;
        }

        return static_cast<std::uint64_t>(
            (static_cast<double>(totalFrames) / static_cast<double>(sampleRate)) * 1000.0);
    }

    std::optional<float> Audio::analyzeLoudnessDb(const std::string &path)
    {
        ma_decoder decoder;
        if (!initFloatDecoder(path, &decoder))
        {
            return std::nullopt;
        }

        const ma_uint32 channels = std::max<ma_uint32>(1, decoder.outputChannels);
        std::vector<float> buffer(4096ULL * channels);

        double activeSumSq = 0.0;
        std::uint64_t activeCount = 0;
        double allSumSq = 0.0;
        std::uint64_t allCount = 0;

        for (;;)
        {
            ma_uint64 framesRead = 0;
            const ma_result res = ma_decoder_read_pcm_frames(&decoder, buffer.data(), 4096, &framesRead);
            if ((res != MA_SUCCESS && res != MA_AT_END) || framesRead == 0)
            {
                break;
            }
            const std::size_t sampleCount = static_cast<std::size_t>(framesRead) * channels;
            for (std::size_t i = 0; i < sampleCount; ++i)
            {
                const float s = buffer[i];
                const double sq = static_cast<double>(s) * static_cast<double>(s);
                allSumSq += sq;
                ++allCount;
                if (std::fabs(s) >= 0.001f)
                {
                    activeSumSq += sq;
                    ++activeCount;
                }
            }
            if (res == MA_AT_END)
            {
                break;
            }
        }

        ma_decoder_uninit(&decoder);

        if (allCount == 0)
        {
            return std::nullopt;
        }

        const double meanSq = activeCount > 0 ? (activeSumSq / static_cast<double>(activeCount))
                                              : (allSumSq / static_cast<double>(allCount));
        if (meanSq <= 0.0)
        {
            return -60.0f;
        }

        const float rms = static_cast<float>(std::sqrt(meanSq));
        return std::clamp(20.0f * std::log10(rms), -60.0f, 0.0f);
    }

    std::vector<float> Audio::extractWaveformPeaks(const std::string &path, std::size_t bucketCount,
                                                   std::uint64_t *outDurationMs)
    {
        if (outDurationMs)
        {
            *outDurationMs = 0;
        }
        if (bucketCount == 0)
        {
            return {};
        }

        ma_decoder decoder;
        if (!initFloatDecoder(path, &decoder))
        {
            return {};
        }

        const ma_uint32 channels = std::max<ma_uint32>(1, decoder.outputChannels);
        const std::uint64_t sampleRate = std::max<ma_uint64>(1, decoder.outputSampleRate);

        ma_uint64 totalFrames = 0;
        ma_decoder_get_length_in_pcm_frames(&decoder, &totalFrames);
        if (totalFrames == 0)
        {
            std::vector<float> countBuf(4096ULL * channels);
            for (;;)
            {
                ma_uint64 readCount = 0;
                const ma_result res = ma_decoder_read_pcm_frames(&decoder, countBuf.data(), 4096, &readCount);
                if ((res != MA_SUCCESS && res != MA_AT_END) || readCount == 0)
                {
                    break;
                }
                totalFrames += readCount;
                if (res == MA_AT_END)
                {
                    break;
                }
            }
            if (ma_decoder_seek_to_pcm_frame(&decoder, 0) != MA_SUCCESS)
            {
                ma_decoder_uninit(&decoder);
                if (!initFloatDecoder(path, &decoder))
                {
                    return {};
                }
            }
        }

        if (outDurationMs)
        {
            *outDurationMs = static_cast<std::uint64_t>(
                (static_cast<double>(totalFrames) / static_cast<double>(sampleRate)) * 1000.0);
        }

        if (totalFrames == 0)
        {
            ma_decoder_uninit(&decoder);
            return {};
        }

        std::vector<float> peaks(bucketCount, 0.0f);
        std::vector<float> buffer(4096ULL * channels);
        ma_uint64 frameOffset = 0;

        for (;;)
        {
            ma_uint64 framesRead = 0;
            const ma_result res = ma_decoder_read_pcm_frames(&decoder, buffer.data(), 4096, &framesRead);
            if ((res != MA_SUCCESS && res != MA_AT_END) || framesRead == 0)
            {
                break;
            }
            for (ma_uint64 f = 0; f < framesRead; ++f)
            {
                const std::size_t bucket = std::min<std::size_t>(
                    bucketCount - 1,
                    static_cast<std::size_t>(((frameOffset + f) * bucketCount) / std::max<ma_uint64>(1, totalFrames)));

                float framePeak = 0.0f;
                for (ma_uint32 c = 0; c < channels; ++c)
                {
                    framePeak = std::max(framePeak, std::fabs(buffer[static_cast<std::size_t>(f) * channels + c]));
                }
                peaks[bucket] = std::max(peaks[bucket], std::clamp(framePeak, 0.0f, 1.0f));
            }
            frameOffset += framesRead;
            if (res == MA_AT_END)
            {
                break;
            }
        }

        ma_decoder_uninit(&decoder);
        return peaks;
    }

    std::optional<float> Audio::measureMicLoudnessDb(int durationMs)
    {
        struct CaptureState
        {
            double sumSq = 0.0;
            std::uint64_t count = 0;
        } state;

        ma_context context;
        const bool hasContext = (ma_context_init(nullptr, 0, nullptr, &context) == MA_SUCCESS);
        ma_device_id selectedId{};
        bool hasSelectedId = false;

        if (hasContext)
        {
            ma_device_info *captureInfos = nullptr;
            ma_uint32 captureCount = 0;
            if (ma_context_get_devices(&context, nullptr, nullptr, &captureInfos, &captureCount) == MA_SUCCESS)
            {
                auto isVirtualMonitor = [](const ma_device_info &info) {
                    const std::string name(info.name);
                    if (name.find("soundux_sink") != std::string::npos ||
                        name.find("Cuewire Virtual Sink") != std::string::npos)
                    {
                        return true;
                    }
#if defined(__linux__)
                    const std::string pulseId(info.id.pulse);
                    if (pulseId.find("soundux_sink") != std::string::npos)
                    {
                        return true;
                    }
#endif
                    return false;
                };

                for (ma_uint32 i = 0; i < captureCount; ++i)
                {
                    if (captureInfos[i].isDefault == MA_TRUE && !isVirtualMonitor(captureInfos[i]))
                    {
                        selectedId = captureInfos[i].id;
                        hasSelectedId = true;
                        break;
                    }
                }
                if (!hasSelectedId)
                {
                    for (ma_uint32 i = 0; i < captureCount; ++i)
                    {
                        if (!isVirtualMonitor(captureInfos[i]))
                        {
                            selectedId = captureInfos[i].id;
                            hasSelectedId = true;
                            break;
                        }
                    }
                }
            }
        }

        ma_device_config config = ma_device_config_init(ma_device_type_capture);
        config.capture.format = ma_format_f32;
        config.capture.channels = 1;
        if (hasSelectedId)
        {
            config.capture.pDeviceID = &selectedId;
        }
        config.sampleRate = 48000;
        config.periodSizeInMilliseconds = 50;
        config.pUserData = &state;
        config.dataCallback = [](ma_device *device, void *, const void *input, ma_uint32 frameCount) {
            if (!input || frameCount == 0 || !device || !device->pUserData)
            {
                return;
            }
            auto *cap = reinterpret_cast<CaptureState *>(device->pUserData);
            const auto *samples = static_cast<const float *>(input);

            for (ma_uint32 i = 0; i < frameCount; ++i)
            {
                const float s = samples[i];
                if (std::fabs(s) >= 0.002f)
                {
                    cap->sumSq += static_cast<double>(s) * static_cast<double>(s);
                    ++cap->count;
                }
            }
        };

        ma_device device;
        if (ma_device_init(hasContext ? &context : nullptr, &config, &device) != MA_SUCCESS)
        {
            if (hasContext)
            {
                ma_context_uninit(&context);
            }
            return std::nullopt;
        }
        if (ma_device_start(&device) != MA_SUCCESS)
        {
            ma_device_uninit(&device);
            if (hasContext)
            {
                ma_context_uninit(&context);
            }
            return std::nullopt;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(std::max(500, durationMs)));
        ma_device_uninit(&device);
        if (hasContext)
        {
            ma_context_uninit(&context);
        }

        if (state.count == 0 || state.sumSq <= 0.0)
        {
            return std::nullopt;
        }

        const float rms = static_cast<float>(std::sqrt(state.sumSq / static_cast<double>(state.count)));
        return std::clamp(20.0f * std::log10(rms), -40.0f, -6.0f);
    }

    void Audio::setup()
    {
        const auto devices = getAudioDevices();
        std::lock_guard<std::mutex> lock(setupMutex);
#if defined(__linux__)
        nullSink = std::nullopt;
#endif
        for (const auto &device : devices)
        {
            if (device.isDefault)
            {
                defaultPlayback = device;
            }
#if defined(__linux__)
            if (device.name == "soundux_sink" || device.name == "Cuewire Virtual Sink" ||
                std::string_view(device.raw.id.pulse) == "soundux_sink")
            {
                nullSink = device;
            }
#endif
        }
    }
#if defined(__linux__)
    std::optional<AudioDevice> Audio::getNullSink()
    {
        std::lock_guard<std::mutex> lock(setupMutex);
        return nullSink;
    }
    std::optional<AudioDevice> Audio::ensureNullSink()
    {
        if (auto sink = getNullSink())
        {
            return sink;
        }
        setup();
        return getNullSink();
    }
#endif
    void Audio::destroy()
    {
        stopAll();
    }
    std::optional<PlayingSound> Audio::play(const Objects::Sound &sound,
                                            const std::optional<Objects::AudioDevice> &playbackDevice, bool isPreview)
    {
        static std::atomic<std::uint64_t> id = 0;

        AudioDevice defaultDevCopy;
        {
            std::lock_guard<std::mutex> lock(setupMutex);
            defaultDevCopy = defaultPlayback;
        }

        auto *decoder = new ma_decoder;
        auto decConfig = ma_decoder_config_init(ma_format_f32, 0, 0);
#if defined(_WIN32)
        auto res = ma_decoder_init_file_w(widen(sound.path).c_str(), &decConfig, decoder);
#else
        auto res = ma_decoder_init_file(sound.path.c_str(), &decConfig, decoder);
#endif

        if (res != MA_SUCCESS)
        {
            Fancy::fancy.logTime().failure() << "Failed to create decoder from file: " << sound.path << ", error: " >>
                res << std::endl;
            delete decoder;

            return std::nullopt;
        }

        auto *device = new ma_device;
        auto config = ma_device_config_init(ma_device_type_playback);

        ma_uint64 length_in_pcm_frames{};
        ma_decoder_get_length_in_pcm_frames(decoder, &length_in_pcm_frames);

        config.dataCallback = data_callback;
        config.periodSizeInMilliseconds = 100;
        config.sampleRate = decoder->outputSampleRate;
        config.playback.format = decoder->outputFormat;
        config.playback.channels = decoder->outputChannels;

        auto pSound = std::make_shared<PlayingSound>();
        config.pUserData = reinterpret_cast<void *>(static_cast<PlayingSound *>(pSound.get()));

        if (playbackDevice)
        {
            config.playback.pDeviceID = &playbackDevice->raw.id;
        }
        else
        {
            config.playback.pDeviceID = nullptr;
        }

        if (ma_device_init(nullptr, &config, device) != MA_SUCCESS)
        {
            Fancy::fancy.logTime().failure() << "Failed to create device" << std::endl;
            ma_decoder_uninit(decoder);
            delete decoder;
            delete device;

            return std::nullopt;
        }

        const auto sampleRate = static_cast<std::uint64_t>(decoder->outputSampleRate);
        if (length_in_pcm_frames == 0 && sound.durationMs && *sound.durationMs > 0 && sampleRate > 0)
        {
            length_in_pcm_frames = (*sound.durationMs * sampleRate) / 1000;
        }
        std::uint64_t startFrame = 0;
        std::uint64_t endFrame = 0;
        if (sound.startMs && *sound.startMs > 0 && sampleRate > 0)
        {
            const auto candidate = (*sound.startMs * sampleRate) / 1000;
            if (length_in_pcm_frames == 0 || candidate < length_in_pcm_frames)
            {
                startFrame = candidate;
            }
        }
        if (sound.endMs && *sound.endMs > 0 && sampleRate > 0)
        {
            const auto candidate = (*sound.endMs * sampleRate) / 1000;
            if (candidate > startFrame && (length_in_pcm_frames == 0 || candidate < length_in_pcm_frames))
            {
                endFrame = candidate;
            }
        }
        if (startFrame > 0)
        {
            if (ma_decoder_seek_to_pcm_frame(decoder, startFrame) != MA_SUCCESS)
            {
                startFrame = 0;
            }
        }

        const bool isRemote = playbackDevice.has_value();
        ma_device_set_master_volume(device, computeEffectiveVolume(sound, isRemote));

        const auto soundId = static_cast<std::uint32_t>(++id);
        pSound->id = soundId;
        pSound->sound = sound;
        pSound->isPreview = isPreview;
        pSound->isRemote = isRemote;
        pSound->raw.device.store(device);
        pSound->raw.decoder.store(decoder);
        pSound->length = length_in_pcm_frames;
        pSound->sampleRate = config.sampleRate;
        pSound->startFrame = startFrame;
        pSound->endFrame = endFrame;
        pSound->readFrames.store(startFrame);
        pSound->readInMs.store((startFrame > 0 && sampleRate > 0) ? ((startFrame * 1000) / sampleRate) : 0);
        if (playbackDevice)
        {
            pSound->playbackDevice = *playbackDevice;
        }
        else
        {
            pSound->playbackDevice = defaultDevCopy;
            pSound->playbackDevice.isDefault = true;
        }
        pSound->lengthInMs =
            (config.sampleRate > 0 && pSound->length > 0)
                ? static_cast<std::uint64_t>(static_cast<double>(pSound->length) /
                                             static_cast<double>(config.sampleRate) * 1000.0)
                : sound.durationMs.value_or(0);

        bool started = false;
        {
            auto scoped = playingSounds.scoped();
            scoped->emplace(soundId, pSound);
            started = (ma_device_start(device) == MA_SUCCESS);
            if (!started)
            {
                scoped->erase(soundId);
            }
        }

        if (!started)
        {
            auto *dev = pSound->raw.device.exchange(nullptr);
            auto *dec = pSound->raw.decoder.exchange(nullptr);
            if (dev)
            {
                ma_device_uninit(dev);
                delete dev;
            }
            if (dec)
            {
                ma_decoder_uninit(dec);
                delete dec;
            }

            Fancy::fancy.logTime().warning() << "Failed to play sound " << sound.path << std::endl;

            return std::nullopt;
        }

        return *pSound;
    }
    void Audio::stopAll()
    {
        std::vector<std::shared_ptr<PlayingSound>> toStop;
        {
            auto scoped = playingSounds.scoped();
            toStop.reserve(scoped->size());
            for (auto &[sid, snd] : *scoped)
            {
                toStop.push_back(std::move(snd));
            }
            scoped->clear();
        }
        for (const auto &sound : toStop)
        {
            auto *dev = sound->raw.device.exchange(nullptr);
            auto *dec = sound->raw.decoder.exchange(nullptr);
            if (dev)
            {
                ma_device_uninit(dev);
                delete dev;
            }
            if (dec)
            {
                ma_decoder_uninit(dec);
                delete dec;
            }
        }
    }
    bool Audio::stop(const std::uint32_t &soundId)
    {
        std::shared_ptr<PlayingSound> sound;
        {
            auto scoped = playingSounds.scoped();
            if (auto it = scoped->find(soundId); it != scoped->end())
            {
                sound = std::move(it->second);
                scoped->erase(it);
            }
        }
        if (sound)
        {
            auto *dev = sound->raw.device.exchange(nullptr);
            auto *dec = sound->raw.decoder.exchange(nullptr);
            if (dev)
            {
                ma_device_uninit(dev);
                delete dev;
            }
            if (dec)
            {
                ma_decoder_uninit(dec);
                delete dec;
            }
            return true;
        }

        Fancy::fancy.logTime().warning() << "Failed to stop sound with id " << soundId << ", sound does not exist"
                                         << std::endl;
        return false;
    }
    std::optional<PlayingSound> Audio::pause(const std::uint32_t &soundId)
    {
        auto scoped = playingSounds.scoped();
        if (scoped->find(soundId) != scoped->end())
        {
            auto &sound = scoped->at(soundId);

            if (!sound->paused)
            {
                if (ma_device_get_state(sound->raw.device) == ma_device_state_started)
                {
                    ma_device_stop(sound->raw.device);
                }
                sound->paused = true;
            }

            return *sound;
        }

        Fancy::fancy.logTime().warning() << "Failed to pause sound with id " << soundId << ", sound does not exist"
                                         << std::endl;
        return std::nullopt;
    }
    std::optional<PlayingSound> Audio::repeat(const std::uint32_t &soundId, bool shouldRepeat)
    {
        auto scoped = playingSounds.scoped();
        if (scoped->find(soundId) != scoped->end())
        {
            auto &sound = scoped->at(soundId);
            sound->repeat = shouldRepeat;

            return *sound;
        }

        Fancy::fancy.logTime().warning() << "Failed to set repeat for sound with id " << soundId
                                         << ", sound does not exist" << std::endl;
        return std::nullopt;
    }
    std::optional<PlayingSound> Audio::resume(const std::uint32_t &soundId)
    {
        auto scoped = playingSounds.scoped();
        if (scoped->find(soundId) != scoped->end())
        {
            auto &sound = scoped->at(soundId);

            if (sound->paused)
            {
                if (ma_device_get_state(sound->raw.device) == ma_device_state_stopped)
                {
                    ma_device_start(sound->raw.device);
                }
                sound->paused = false;
            }

            return *sound;
        }

        Fancy::fancy.logTime().warning() << "Failed to resume sound with id " << soundId << ", sound does not exist "
                                         << std::endl;
        return std::nullopt;
    }
    void Audio::onFinished(PlayingSound sound)
    {
        std::shared_ptr<PlayingSound> pSound;
        bool isPreview = sound.isPreview;
        {
            auto scoped = playingSounds.scoped();
            if (auto it = scoped->find(sound.id); it != scoped->end())
            {
                pSound = std::move(it->second);
                isPreview = pSound->isPreview;
                scoped->erase(it);
            }
            else
            {
                Fancy::fancy.logTime().warning() << "Sound finished but is not playing" << std::endl;
            }
        }

        if (pSound)
        {
            auto *dev = pSound->raw.device.exchange(nullptr);
            auto *dec = pSound->raw.decoder.exchange(nullptr);
            if (dev)
            {
                ma_device_uninit(dev);
                delete dev;
            }
            if (dec)
            {
                ma_decoder_uninit(dec);
                delete dec;
            }

            if (!isPreview && Globals::gGui)
            {
                Globals::gGui->onSoundFinished(sound);
            }
        }
    }
    void Audio::onSoundProgressed(PlayingSound *sound, std::uint64_t frames)
    {
        const auto newBuf = sound->buffer.fetch_add(frames) + frames;

        if (newBuf > (sound->sampleRate / 2))
        {
            const auto rf = sound->readFrames.load();
            if (sound->sampleRate > 0)
            {
                sound->readInMs.store((rf * 1000) / sound->sampleRate);
            }
            else if (sound->length > 0)
            {
                sound->readInMs.store(static_cast<std::uint64_t>(
                    (static_cast<double>(rf) / static_cast<double>(sound->length)) *
                    static_cast<double>(sound->lengthInMs)));
            }

            if (Globals::gGui)
            {
                Globals::gGui->onSoundProgressed(*sound);
            }

            sound->buffer.store(0);
        }
    }
    void Audio::onSoundSeeked(PlayingSound *sound, std::uint64_t frame)
    {
        sound->readFrames.store(frame);
        if (sound->sampleRate > 0)
        {
            sound->readInMs.store((frame * 1000) / sound->sampleRate);
        }
        else if (sound->length > 0)
        {
            sound->readInMs.store(static_cast<std::uint64_t>(
                (static_cast<double>(frame) / static_cast<double>(sound->length)) *
                static_cast<double>(sound->lengthInMs)));
        }
    }
    std::optional<PlayingSound> Audio::seek(const std::uint32_t &soundId, std::uint64_t position)
    {
        auto scoped = playingSounds.scoped();
        if (scoped->find(soundId) != scoped->end())
        {
            auto &sound = scoped->at(soundId);
            std::uint64_t targetFrame = 0;
            if (sound->sampleRate > 0)
            {
                targetFrame = (position * sound->sampleRate) / 1000;
            }
            else if (sound->lengthInMs > 0)
            {
                targetFrame = static_cast<std::uint64_t>(
                    (static_cast<double>(position) / static_cast<double>(sound->lengthInMs)) *
                    static_cast<double>(sound->length));
            }
            const auto maxFrame = sound->endFrame > 0 ? sound->endFrame : sound->length;
            if (maxFrame > 0)
            {
                targetFrame = std::clamp(targetFrame, sound->startFrame, maxFrame);
            }
            else
            {
                targetFrame = std::max(targetFrame, sound->startFrame);
            }

            sound->seekTo.store(targetFrame);
            sound->shouldSeek.store(true);
            if (sound->paused.load())
            {
                onSoundSeeked(sound.get(), targetFrame);
            }

            auto rtn = *sound;
            rtn.readFrames.store(targetFrame);
            rtn.readInMs.store(sound->sampleRate > 0 ? ((targetFrame * 1000) / sound->sampleRate) : position);

            return rtn;
        }

        Fancy::fancy.logTime().warning() << "Failed to seek sound with id " << soundId << ", sound does not exist"
                                         << std::endl;
        return std::nullopt;
    }
    void Audio::data_callback(ma_device *device, void *output, [[maybe_unused]] const void *input,
                              std::uint32_t frameCount)
    {
        auto *sound = reinterpret_cast<PlayingSound *>(device->pUserData);
        if (!sound)
        {
            return;
        }

        auto *decoder = sound->raw.decoder.load();
        if (!decoder)
        {
            return;
        }

        if (sound->shouldSeek.exchange(false))
        {
            const auto maxFrame = sound->endFrame > 0 ? sound->endFrame : sound->length;
            auto targetFrame = sound->seekTo.load();
            if (maxFrame > 0)
            {
                targetFrame = std::clamp<std::uint64_t>(targetFrame, sound->startFrame, maxFrame);
            }
            else
            {
                targetFrame = std::max<std::uint64_t>(targetFrame, sound->startFrame);
            }
            if (ma_decoder_seek_to_pcm_frame(decoder, targetFrame) == MA_SUCCESS)
            {
                Globals::gAudio.onSoundSeeked(sound, targetFrame);
            }
        }

        const auto bpf = ma_get_bytes_per_frame(device->playback.format, device->playback.channels);
        auto *outBytes = static_cast<std::uint8_t *>(output);
        ma_uint64 totalRead = 0;
        bool reachedEnd = false;

        while (totalRead < frameCount)
        {
            const auto curFrame = sound->readFrames.load();
            ma_uint64 framesToRead = frameCount - totalRead;
            if (sound->endFrame > 0)
            {
                framesToRead = (curFrame < sound->endFrame)
                                   ? std::min<ma_uint64>(framesToRead, sound->endFrame - curFrame)
                                   : 0;
            }

            ma_uint64 chunkRead = 0;
            if (framesToRead > 0 && outBytes)
            {
                ma_decoder_read_pcm_frames(decoder, outBytes + totalRead * bpf, framesToRead, &chunkRead);
            }

            totalRead += chunkRead;
            const auto newFrame = sound->readFrames.fetch_add(chunkRead) + chunkRead;
            const bool hitBoundary = (chunkRead == 0) || (sound->endFrame > 0 && newFrame >= sound->endFrame);

            if (hitBoundary)
            {
                if (sound->repeat)
                {
                    if (ma_decoder_seek_to_pcm_frame(decoder, sound->startFrame) == MA_SUCCESS)
                    {
                        Globals::gAudio.onSoundSeeked(sound, sound->startFrame);
                        if (chunkRead == 0)
                        {
                            break;
                        }
                        continue;
                    }
                }
                reachedEnd = true;
                break;
            }
        }

        if (totalRead < frameCount && outBytes)
        {
            std::memset(outBytes + totalRead * bpf, 0, static_cast<std::size_t>(frameCount - totalRead) * bpf);
        }

        if (totalRead > 0)
        {
            Globals::gAudio.onSoundProgressed(sound, totalRead);
        }

        if (reachedEnd && !sound->finishQueued.exchange(true))
        {
            Globals::gQueue.push_unique(reinterpret_cast<std::uintptr_t>(device),
                                        [sound = *sound] { Globals::gAudio.onFinished(sound); });
        }
    }
    std::vector<AudioDevice> Audio::getAudioDevices()
    {
        ma_context context;

        if (ma_context_init(nullptr, 0, nullptr, &context) != MA_SUCCESS)
        {
            Fancy::fancy.logTime().failure() << "Failed to initialize context" << std::endl;
            return {};
        }

        ma_device_info *pPlayBackDeviceInfos{};
        ma_uint32 deviceCount{};

        ma_result result = ma_context_get_devices(&context, &pPlayBackDeviceInfos, &deviceCount, nullptr, nullptr);
        if (result != MA_SUCCESS)
        {
            ma_context_uninit(&context);
            Fancy::fancy.logTime().failure() << "Failed to get playback devices!" << std::endl;
            return {};
        }

        std::vector<AudioDevice> playBackDevices;
        for (unsigned int i = 0; deviceCount > i; i++)
        {
            auto &rawDevice = pPlayBackDeviceInfos[i];

            AudioDevice device;
            device.raw = rawDevice;
            device.name = rawDevice.name;
            device.isDefault = (rawDevice.isDefault == MA_TRUE);

            playBackDevices.emplace_back(device);
        }

        ma_context_uninit(&context);

        for (auto it = playBackDevices.begin(); it != playBackDevices.end(); it++)
        {
            if (it->name.find("VB-Audio") != std::string::npos)
            {
                if (it != playBackDevices.begin())
                {
                    std::iter_swap(playBackDevices.begin(), it);
                }
            }
        }

        return playBackDevices;
    }
#if defined(_WIN32)
    std::optional<AudioDevice> Audio::getAudioDevice(const std::string &name)
    {
        for (const auto &device : getAudioDevices())
        {
            if (device.name == name)
            {
                return device;
            }
        }
        return std::nullopt;
    }
#endif
    std::vector<PlayingSound> Audio::getPlayingSounds()
    {
        auto scoped = playingSounds.scoped();

        std::vector<PlayingSound> rtn;
        for (const auto &sound : *scoped)
        {
            rtn.emplace_back(*sound.second);
        }

        return rtn;
    }
    PlayingSound::PlayingSound(const PlayingSound &other)
    {
        if (&other == this)
        {
            return;
        }

        length = other.length;
        lengthInMs = other.lengthInMs;
        readFrames.store(other.readFrames.load());
        sampleRate = other.sampleRate;
        startFrame = other.startFrame;
        endFrame = other.endFrame;

        id = other.id;
        sound = other.sound;
        isPreview = other.isPreview;
        isRemote = other.isRemote;
        finishQueued.store(other.finishQueued.load());
        buffer.store(other.buffer.load());

        seekTo.store(other.seekTo);
        paused.store(other.paused);
        repeat.store(other.repeat);
        readInMs.store(other.readInMs);
        shouldSeek.store(other.shouldSeek);

        raw.device.store(other.raw.device);
        raw.decoder.store(other.raw.decoder);
        playbackDevice = other.playbackDevice;
    }
    void Audio::updatePlayingVolumes(std::optional<std::uint32_t> soundId)
    {
        auto scoped = playingSounds.scoped();
        for (const auto &[pid, pSound] : *scoped)
        {
            if (soundId && pSound->sound.id != *soundId)
            {
                continue;
            }
            if (auto *dev = pSound->raw.device.load())
            {
                auto currentSound = Globals::gData.getSound(pSound->sound.id);
                const auto &soundObj = currentSound ? currentSound->get() : pSound->sound;
                ma_device_set_master_volume(dev, computeEffectiveVolume(soundObj, pSound->isRemote));
            }
        }
    }
    PlayingSound &PlayingSound::operator=(const PlayingSound &other)
    {
        if (&other == this)
        {
            return *this;
        }

        length = other.length;
        lengthInMs = other.lengthInMs;
        readFrames.store(other.readFrames.load());
        sampleRate = other.sampleRate;
        startFrame = other.startFrame;
        endFrame = other.endFrame;

        id = other.id;
        sound = other.sound;
        isPreview = other.isPreview;
        isRemote = other.isRemote;
        finishQueued.store(other.finishQueued.load());
        buffer.store(other.buffer.load());

        seekTo.store(other.seekTo);
        paused.store(other.paused);
        repeat.store(other.repeat);
        readInMs.store(other.readInMs);
        shouldSeek.store(other.shouldSeek);

        raw.device.store(other.raw.device);
        raw.decoder.store(other.raw.decoder);
        playbackDevice = other.playbackDevice;

        return *this;
    }
} // namespace Soundux::Objects