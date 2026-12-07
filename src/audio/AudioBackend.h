#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

namespace isynth::audio {

using RenderStereoCallback = std::function<void(float* interleavedStereo, size_t numFrames)>;
using SampleRateChangedCallback = std::function<void(uint32_t newSampleRate)>;

struct AudioSessionStatus {
    bool isSharedMode = false;
    bool usesMultimediaEndpoint = false;
    bool sessionVolumeAvailable = false;
    float sessionVolume = 1.0f; // Windows Volume Mixer (ISimpleAudioVolume) scalar [0, 1]
    bool sessionMuted = false;
    bool endpointVolumeAvailable = false;
    float endpointVolume = 1.0f; // System speaker (IAudioEndpointVolume) scalar [0, 1]
    bool endpointMuted = false;
};

inline uint32_t sanitizeBufferFrames(uint32_t frames) {
    return (frames <= 256u) ? 256u : 512u;
}

class AudioBackend {
public:
    static constexpr uint32_t kDefaultBufferFrames = 256;

    virtual ~AudioBackend() = default;

    virtual bool start(RenderStereoCallback callback,
                       uint32_t preferredSampleRate = 48000,
                       uint32_t preferredBufferFrames = kDefaultBufferFrames) = 0;
    virtual void stop() = 0;
    virtual uint32_t sampleRate() const = 0;
    virtual uint32_t bufferFrames() const = 0;
    virtual uint32_t requestedBufferFrames() const = 0;
    virtual bool isRunning() const = 0;
    virtual std::string backendName() const = 0;
    virtual void setSampleRateChangedCallback(SampleRateChangedCallback callback) {
        (void)callback;
    }
    virtual AudioSessionStatus sessionStatus() const {
        return AudioSessionStatus{};
    }
};

} // namespace isynth::audio
