#pragma once

#include "dsp/Freeverb.h"
#include "dsp/SfizzAdapter.h"
#include "dsp/SpscEventQueue.h"
#include "dsp/SynthTypes.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>

namespace isynth::dsp {

class PianoEngine {
public:
    static constexpr size_t kEventQueueCapacity = 512;
    static constexpr size_t kMaxRenderBlockFrames = 512;
    static constexpr int kDefaultMaxVoices = 64;
    static constexpr float kMasterMakeupGain = 3.0f;

    static inline float effectiveMasterGain(float masterGain) noexcept {
        return clampFloat(masterGain, 0.0f, 1.0f) * kMasterMakeupGain;
    }

    explicit PianoEngine(float sampleRate = 48000.0f);
    PianoEngine(float sampleRate, std::unique_ptr<ISfizzAdapter> adapter);
    ~PianoEngine();

    PianoEngine(const PianoEngine&) = delete;
    PianoEngine& operator=(const PianoEngine&) = delete;

    // Instrument loading (must be called while audio rendering is stopped;
    // guarded against concurrent execution with renderStereo()).
    bool loadInstrument(const std::string& sfzPathUtf8);
    bool loadInstrumentWide(const std::wstring& sfzPath);
    bool isInstrumentLoaded() const;
    std::string loadedInstrumentPath() const;
    void setFreewheeling(bool enable);

    // Thread-safe sample-rate / parameter updates (no direct sfizz mutation from UI thread)
    void setSampleRate(float sampleRate);
    float sampleRate() const;
    void setParams(const PianoParams& params);
    PianoParams params() const;

    // UI-thread producers: MUST ONLY enqueue into lock-free SpscEventQueue
    bool noteOn(int midiNote, float velocity = 0.85f);
    bool noteOff(int midiNote);
    void allNotesOff();
    void panic();
    void clearPendingEvents(); // Resets queue & overflow seqs when audio stream is stopped

    // Real-time audio-thread consumer (zero heap allocations)
    void renderStereo(float* interleavedOut, size_t numFrames);

    int activeVoiceCount() const;
    size_t pendingEventCount() const;

private:
    void syncAudioState();
    void processEvent(const MidiEvent& ev);
    void handleNoteOn(int midiNote, float velocity);
    void handleNoteOff(int midiNote);
    void handleAllNotesOff();
    void handlePanic();

    std::unique_ptr<ISfizzAdapter> adapter_;
    Freeverb freeverb_;

    SpscEventQueue<kEventQueueCapacity> eventQueue_{};

    // Overflow & queue-clear coordination (incremented ONLY on tryPush overflow)
    std::atomic<uint32_t> allNotesOffOverflowSeq_{0};
    std::atomic<uint32_t> panicOverflowSeq_{0};
    std::atomic<uint32_t> clearSeq_{0};
    std::atomic<uint32_t> clearAllNotesOffOverflowSeq_{0};
    std::atomic<uint32_t> clearPanicOverflowSeq_{0};

    // Concurrency guard between loadInstrument() and renderStereo()
    std::atomic<uint32_t> activeRenderers_{0};
    std::atomic<bool> loadInProgress_{false};
    std::atomic<bool> instrumentLoaded_{false};
    mutable std::mutex loadMutex_;
    std::string loadedPath_;

    // Sample-rate & freewheeling atomic configuration
    std::atomic<float> sampleRate_{48000.0f};
    std::atomic<uint32_t> sampleRateSeq_{0};
    std::atomic<bool> freewheeling_{false};
    std::atomic<uint32_t> freewheelingSeq_{0};

    // Lock-free packed PianoParams snapshot (two 32-bit floats in uint64_t)
    std::atomic<uint64_t> paramsPacked_{0};

    // Audio-thread-only cached state
    uint32_t lastSampleRateSeq_ = 0;
    uint32_t lastFreewheelingSeq_ = 0;
    uint32_t lastClearSeq_ = 0;
    uint32_t lastAllNotesOffOverflowSeq_ = 0;
    uint32_t lastPanicOverflowSeq_ = 0;
    uint64_t lastParamsPacked_ = 0;
    float cachedSampleRate_ = 48000.0f;
    PianoParams cachedParams_{};

    std::array<bool, 128> activeNotes_{};
    std::array<float, kMaxRenderBlockFrames> leftScratch_{};
    std::array<float, kMaxRenderBlockFrames> rightScratch_{};

    // Cached telemetry updated at end of renderStereo()
    std::atomic<int> activeVoiceCount_{0};
};

} // namespace isynth::dsp
