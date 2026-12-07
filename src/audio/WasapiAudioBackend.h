#pragma once

#include "audio/AudioBackend.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

namespace isynth::audio {

struct WasapiComBridge;

class WasapiAudioBackend final : public AudioBackend {
public:
    WasapiAudioBackend() = default;
    ~WasapiAudioBackend() override;

    WasapiAudioBackend(const WasapiAudioBackend&) = delete;
    WasapiAudioBackend& operator=(const WasapiAudioBackend&) = delete;

    bool start(RenderStereoCallback callback,
               uint32_t preferredSampleRate = 48000,
               uint32_t preferredBufferFrames = kDefaultBufferFrames) override;
    void stop() override;
    uint32_t sampleRate() const override;
    uint32_t bufferFrames() const override;
    uint32_t requestedBufferFrames() const override;
    bool isRunning() const override;
    std::string backendName() const override;
    void setSampleRateChangedCallback(SampleRateChangedCallback callback) override;
    AudioSessionStatus sessionStatus() const override;

    // Testability hook for Windows Volume Mixer (ISimpleAudioVolume) integration verification.
    // Modifies ONLY this process's active WASAPI session volume (not system-wide endpoint volume).
    // Marshaled onto workerThreadProc via command state + event + completion wait (no direct
    // cross-thread COM calls from caller threads). Returns false if no active WASAPI session is running.
    bool setSessionVolumeForTest(float volumeScalar, bool muted);

private:
    friend struct WasapiComBridge;

    void workerThreadProc(RenderStereoCallback callback,
                          uint32_t preferredSampleRate,
                          uint32_t requestedFrames,
                          void* readyEventHandle,
                          void* stopEventHandle,
                          void* testCmdEventHandle,
                          bool* initSucceededOut);

    void updateSessionVolumeSnapshot(float volumeScalar, bool muted);
    void updateEndpointVolumeSnapshot(float volumeScalar, bool muted);
    void processPendingTestCommand(void* simpleAudioVolumePtr);

    std::thread workerThread_;
    void* stopEvent_ = nullptr;
    void* testCmdEvent_ = nullptr;
    std::atomic<uint32_t> sampleRate_{48000};
    std::atomic<uint32_t> bufferFrames_{0};
    std::atomic<uint32_t> requestedBufferFrames_{kDefaultBufferFrames};
    std::atomic<bool> running_{false};

    mutable std::mutex callbackMutex_;
    SampleRateChangedCallback sampleRateChangedCallback_;

    mutable std::mutex sessionMutex_;
    AudioSessionStatus sessionStatus_{};

    mutable std::mutex testCmdCallMutex_;
    std::mutex testCmdMutex_;
    void* testCmdDoneEvent_ = nullptr;
    bool workerActive_ = false;
    bool testCmdPending_ = false;
    float testCmdVolume_ = 1.0f;
    bool testCmdMuted_ = false;
    bool testCmdResult_ = false;
};

} // namespace isynth::audio
