#pragma once

#include "audio/AudioBackend.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <thread>

namespace isynth::audio {

class WaveOutAudioBackend final : public AudioBackend {
public:
    static constexpr int kNumBuffers = 3;
    static constexpr size_t kDefaultFramesPerBuffer = 512;
    static constexpr size_t kFramesPerBuffer = kDefaultFramesPerBuffer;

    WaveOutAudioBackend() = default;
    ~WaveOutAudioBackend() override;

    WaveOutAudioBackend(const WaveOutAudioBackend&) = delete;
    WaveOutAudioBackend& operator=(const WaveOutAudioBackend&) = delete;

    bool start(RenderStereoCallback callback,
               uint32_t preferredSampleRate = 48000,
               uint32_t preferredBufferFrames = kDefaultBufferFrames) override;
    void stop() override;
    uint32_t sampleRate() const override;
    uint32_t bufferFrames() const override;
    uint32_t requestedBufferFrames() const override;
    bool isRunning() const override;
    std::string backendName() const override;
    AudioSessionStatus sessionStatus() const override;

private:
    void workerThreadProc(RenderStereoCallback callback,
                          uint32_t sampleRateHz,
                          uint32_t framesPerBuffer,
                          void* readyEventHandle,
                          void* stopEventHandle,
                          bool* initSucceededOut);

    std::thread workerThread_;
    void* stopEvent_ = nullptr;
    std::atomic<uint32_t> sampleRate_{48000};
    std::atomic<uint32_t> bufferFrames_{0};
    std::atomic<uint32_t> requestedBufferFrames_{kDefaultBufferFrames};
    std::atomic<bool> running_{false};
};

} // namespace isynth::audio
