#include "dsp/PianoEngine.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace isynth::dsp {

namespace {

constexpr float kMaxClippedSample = 0.999999f;

inline float softLimit(float x) noexcept {
    constexpr float kKnee = 0.62f;
    constexpr float kHeadroom = 1.0f - kKnee;
    const float ax = std::abs(x);
    if (ax <= kKnee) {
        return x;
    }
    const float limited = kKnee + kHeadroom * std::tanh((ax - kKnee) / kHeadroom);
    return std::copysign(limited, x);
}

inline uint64_t packParams(const PianoParams& p) noexcept {
    uint32_t lo = 0;
    uint32_t hi = 0;
    std::memcpy(&lo, &p.masterGain, sizeof(lo));
    std::memcpy(&hi, &p.reverbWet, sizeof(hi));
    return static_cast<uint64_t>(lo) | (static_cast<uint64_t>(hi) << 32);
}

inline PianoParams unpackParams(uint64_t packed) noexcept {
    PianoParams p{};
    const uint32_t lo = static_cast<uint32_t>(packed & 0xFFFFFFFFull);
    const uint32_t hi = static_cast<uint32_t>((packed >> 32) & 0xFFFFFFFFull);
    std::memcpy(&p.masterGain, &lo, sizeof(lo));
    std::memcpy(&p.reverbWet, &hi, sizeof(hi));
    return p;
}

class RenderGuard {
public:
    explicit RenderGuard(std::atomic<uint32_t>& counter) noexcept : counter_(counter) {
        counter_.fetch_add(1u, std::memory_order_seq_cst);
    }
    ~RenderGuard() {
        counter_.fetch_sub(1u, std::memory_order_release);
    }
    RenderGuard(const RenderGuard&) = delete;
    RenderGuard& operator=(const RenderGuard&) = delete;

private:
    std::atomic<uint32_t>& counter_;
};

} // namespace

PianoEngine::PianoEngine(float sampleRate)
    : PianoEngine(sampleRate, std::make_unique<RealSfizzAdapter>()) {}

PianoEngine::PianoEngine(float sampleRate, std::unique_ptr<ISfizzAdapter> adapter)
    : adapter_(std::move(adapter)),
      freeverb_(sanitizeSampleRate(sampleRate)) {
    const float sr = sanitizeSampleRate(sampleRate);
    cachedSampleRate_ = sr;
    sampleRate_.store(sr, std::memory_order_relaxed);

    cachedParams_ = sanitizePianoParams(PianoParams{});
    const uint64_t initialPacked = packParams(cachedParams_);
    paramsPacked_.store(initialPacked, std::memory_order_relaxed);
    lastParamsPacked_ = initialPacked;

    freeverb_.setWetMix(cachedParams_.reverbWet);

    if (adapter_ != nullptr) {
        adapter_->setNumVoices(kDefaultMaxVoices);
        adapter_->setSamplesPerBlock(static_cast<int>(kMaxRenderBlockFrames));
        adapter_->setSampleRate(sr);
    }
}

PianoEngine::~PianoEngine() = default;

bool PianoEngine::loadInstrument(const std::string& sfzPathUtf8) {
    std::lock_guard<std::mutex> lock(loadMutex_);
    if (adapter_ == nullptr || sfzPathUtf8.empty()) {
        return false;
    }

    loadInProgress_.store(true, std::memory_order_seq_cst);
    if (activeRenderers_.load(std::memory_order_seq_cst) != 0) {
        loadInProgress_.store(false, std::memory_order_release);
        return false;
    }

    const bool ok = adapter_->loadFile(sfzPathUtf8);
    if (ok) {
        adapter_->setNumVoices(kDefaultMaxVoices);
        adapter_->setSamplesPerBlock(static_cast<int>(kMaxRenderBlockFrames));
        adapter_->setSampleRate(sampleRate_.load(std::memory_order_acquire));
        adapter_->setFreewheeling(freewheeling_.load(std::memory_order_acquire));
        loadedPath_ = sfzPathUtf8;
        instrumentLoaded_.store(true, std::memory_order_release);
    } else {
        loadedPath_.clear();
        instrumentLoaded_.store(false, std::memory_order_release);
    }

    loadInProgress_.store(false, std::memory_order_release);
    return ok;
}

bool PianoEngine::loadInstrumentWide(const std::wstring& sfzPath) {
    return loadInstrument(widePathToUtf8(sfzPath));
}

bool PianoEngine::isInstrumentLoaded() const {
    return instrumentLoaded_.load(std::memory_order_acquire);
}

std::string PianoEngine::loadedInstrumentPath() const {
    std::lock_guard<std::mutex> lock(loadMutex_);
    return loadedPath_;
}

void PianoEngine::setFreewheeling(bool enable) {
    freewheeling_.store(enable, std::memory_order_release);
    freewheelingSeq_.fetch_add(1u, std::memory_order_release);
}

void PianoEngine::setSampleRate(float sampleRate) {
    const float sr = sanitizeSampleRate(sampleRate);
    sampleRate_.store(sr, std::memory_order_release);
    sampleRateSeq_.fetch_add(1u, std::memory_order_release);
}

float PianoEngine::sampleRate() const {
    return sampleRate_.load(std::memory_order_acquire);
}

void PianoEngine::setParams(const PianoParams& params) {
    const PianoParams clean = sanitizePianoParams(params);
    paramsPacked_.store(packParams(clean), std::memory_order_release);
}

PianoParams PianoEngine::params() const {
    return sanitizePianoParams(unpackParams(paramsPacked_.load(std::memory_order_acquire)));
}

bool PianoEngine::noteOn(int midiNote, float velocity) {
    if (midiNote < 0 || midiNote > 127) {
        return false;
    }
    const float cleanVel = clampFloat(std::isfinite(velocity) ? velocity : 0.0f, 0.0f, 1.0f);
    return eventQueue_.tryPush(MidiEvent{MidiEventType::NoteOn, midiNote, cleanVel});
}

bool PianoEngine::noteOff(int midiNote) {
    if (midiNote < 0 || midiNote > 127) {
        return false;
    }
    return eventQueue_.tryPush(MidiEvent{MidiEventType::NoteOff, midiNote, 0.0f});
}

void PianoEngine::allNotesOff() {
    if (!eventQueue_.tryPush(MidiEvent{MidiEventType::AllNotesOff, 0, 0.0f})) {
        allNotesOffOverflowSeq_.fetch_add(1u, std::memory_order_release);
    }
}

void PianoEngine::panic() {
    if (!eventQueue_.tryPush(MidiEvent{MidiEventType::Panic, 0, 0.0f})) {
        panicOverflowSeq_.fetch_add(1u, std::memory_order_release);
    }
}

void PianoEngine::clearPendingEvents() {
    const uint32_t allOffSnapshot = allNotesOffOverflowSeq_.load(std::memory_order_acquire);
    const uint32_t panicSnapshot = panicOverflowSeq_.load(std::memory_order_acquire);
    clearAllNotesOffOverflowSeq_.store(allOffSnapshot, std::memory_order_release);
    clearPanicOverflowSeq_.store(panicSnapshot, std::memory_order_release);
    clearSeq_.fetch_add(1u, std::memory_order_release);

    if (activeRenderers_.load(std::memory_order_seq_cst) == 0) {
        eventQueue_.reset();
    }
}

void PianoEngine::syncAudioState() {
    const uint32_t srSeq = sampleRateSeq_.load(std::memory_order_acquire);
    if (srSeq != lastSampleRateSeq_) {
        lastSampleRateSeq_ = srSeq;
        const float sr = sanitizeSampleRate(sampleRate_.load(std::memory_order_acquire));
        if (sr != cachedSampleRate_) {
            cachedSampleRate_ = sr;
            freeverb_.setSampleRate(sr);
            if (adapter_ != nullptr) {
                adapter_->setSampleRate(sr);
            }
        }
    }

    const uint64_t packed = paramsPacked_.load(std::memory_order_acquire);
    if (packed != lastParamsPacked_) {
        lastParamsPacked_ = packed;
        cachedParams_ = sanitizePianoParams(unpackParams(packed));
        freeverb_.setWetMix(cachedParams_.reverbWet);
    }

    const uint32_t fwSeq = freewheelingSeq_.load(std::memory_order_acquire);
    if (fwSeq != lastFreewheelingSeq_) {
        lastFreewheelingSeq_ = fwSeq;
        if (adapter_ != nullptr) {
            adapter_->setFreewheeling(freewheeling_.load(std::memory_order_acquire));
        }
    }

    const uint32_t clrSeq = clearSeq_.load(std::memory_order_acquire);
    if (clrSeq != lastClearSeq_) {
        lastClearSeq_ = clrSeq;
        lastAllNotesOffOverflowSeq_ = clearAllNotesOffOverflowSeq_.load(std::memory_order_acquire);
        lastPanicOverflowSeq_ = clearPanicOverflowSeq_.load(std::memory_order_acquire);
        activeNotes_.fill(false);
    }
}

void PianoEngine::processEvent(const MidiEvent& ev) {
    switch (ev.type) {
        case MidiEventType::NoteOn:
            handleNoteOn(ev.note, ev.velocity);
            break;
        case MidiEventType::NoteOff:
            handleNoteOff(ev.note);
            break;
        case MidiEventType::AllNotesOff:
            handleAllNotesOff();
            break;
        case MidiEventType::Panic:
            handlePanic();
            break;
    }
}

void PianoEngine::handleNoteOn(int midiNote, float velocity) {
    if (midiNote < 0 || midiNote > 127) {
        return;
    }
    const float v = clampFloat(velocity, 0.0f, 1.0f);
    if (v <= 0.0f) {
        handleNoteOff(midiNote);
        return;
    }
    activeNotes_[static_cast<size_t>(midiNote)] = true;
    if (adapter_ != nullptr) {
        const int midiVel = std::max(1, std::min(127, static_cast<int>(std::lround(v * 127.0f))));
        adapter_->sendNoteOn(0, midiNote, midiVel);
    }
}

void PianoEngine::handleNoteOff(int midiNote) {
    if (midiNote < 0 || midiNote > 127) {
        return;
    }
    activeNotes_[static_cast<size_t>(midiNote)] = false;
    if (adapter_ != nullptr) {
        adapter_->sendNoteOff(0, midiNote, 0);
    }
}

void PianoEngine::handleAllNotesOff() {
    for (int note = 0; note < 128; ++note) {
        if (activeNotes_[static_cast<size_t>(note)]) {
            activeNotes_[static_cast<size_t>(note)] = false;
            if (adapter_ != nullptr) {
                adapter_->sendNoteOff(0, note, 0);
            }
        }
    }
    if (adapter_ != nullptr) {
        adapter_->sendCc(0, 123, 0);
    }
}

void PianoEngine::handlePanic() {
    activeNotes_.fill(false);
    if (adapter_ != nullptr) {
        adapter_->allSoundOff();
    }
    freeverb_.reset();
}

void PianoEngine::renderStereo(float* interleavedOut, size_t numFrames) {
    if (interleavedOut == nullptr || numFrames == 0) {
        return;
    }

    RenderGuard guard(activeRenderers_);
    if (loadInProgress_.load(std::memory_order_seq_cst)) {
        std::fill_n(interleavedOut, numFrames * 2, 0.0f);
        return;
    }

    syncAudioState();

    eventQueue_.drainAll([this](const MidiEvent& ev) {
        processEvent(ev);
    });

    const uint32_t panicOvf = panicOverflowSeq_.load(std::memory_order_acquire);
    if (panicOvf != lastPanicOverflowSeq_) {
        lastPanicOverflowSeq_ = panicOvf;
        handlePanic();
    }

    const uint32_t allOffOvf = allNotesOffOverflowSeq_.load(std::memory_order_acquire);
    if (allOffOvf != lastAllNotesOffOverflowSeq_) {
        lastAllNotesOffOverflowSeq_ = allOffOvf;
        handleAllNotesOff();
    }

    size_t offset = 0;
    while (offset < numFrames) {
        const size_t chunk = std::min(kMaxRenderBlockFrames, numFrames - offset);
        if (adapter_ != nullptr) {
            adapter_->renderBlock(leftScratch_.data(), rightScratch_.data(), static_cast<int>(chunk));
        } else {
            std::fill_n(leftScratch_.data(), chunk, 0.0f);
            std::fill_n(rightScratch_.data(), chunk, 0.0f);
        }

        float* chunkOut = interleavedOut + (offset * 2);
        for (size_t i = 0; i < chunk; ++i) {
            const float l = std::isfinite(leftScratch_[i]) ? leftScratch_[i] : 0.0f;
            const float r = std::isfinite(rightScratch_[i]) ? rightScratch_[i] : 0.0f;
            chunkOut[2 * i] = l;
            chunkOut[2 * i + 1] = r;
        }

        freeverb_.processStereo(chunkOut, chunk);

        const float gain = effectiveMasterGain(cachedParams_.masterGain);
        if (gain <= 0.0f) {
            std::fill_n(chunkOut, chunk * 2, 0.0f);
        } else {
            for (size_t i = 0; i < chunk * 2; ++i) {
                const float scaled = chunkOut[i] * gain;
                float out = softLimit(scaled);
                if (!std::isfinite(out)) {
                    out = 0.0f;
                }
                chunkOut[i] = clampFloat(out, -kMaxClippedSample, kMaxClippedSample);
            }
        }

        offset += chunk;
    }

    const int voices = (adapter_ != nullptr) ? std::max(0, adapter_->numActiveVoices()) : 0;
    activeVoiceCount_.store(voices, std::memory_order_relaxed);
}

int PianoEngine::activeVoiceCount() const {
    return activeVoiceCount_.load(std::memory_order_relaxed);
}

size_t PianoEngine::pendingEventCount() const {
    return eventQueue_.sizeApprox();
}

} // namespace isynth::dsp
