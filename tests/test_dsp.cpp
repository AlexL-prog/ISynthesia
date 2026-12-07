#include "dsp/Freeverb.h"
#include "dsp/LoudnessMeter.h"
#include "dsp/PianoEngine.h"
#include "dsp/SfizzAdapter.h"
#include "dsp/SpscEventQueue.h"
#include "dsp/SynthTypes.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cwctype>
#include <filesystem>
#include <limits>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace isynth::dsp;

std::atomic<int> gFailures{0};

void checkImpl(bool cond, const char* expr, int line) {
    if (!cond) {
        std::printf("FAIL [line %d]: %s\n", line, expr);
        ++gFailures;
    }
}

#define CHECK(cond) checkImpl((cond), #cond, __LINE__)

float computeRms(const std::vector<float>& buf, size_t startIdx = 0, size_t count = std::string::npos) {
    if (startIdx >= buf.size()) {
        return 0.0f;
    }
    const size_t endIdx = (count == std::string::npos)
        ? buf.size()
        : std::min(buf.size(), startIdx + count);
    if (endIdx <= startIdx) {
        return 0.0f;
    }
    double sumSq = 0.0;
    for (size_t i = startIdx; i < endIdx; ++i) {
        const double s = static_cast<double>(buf[i]);
        sumSq += s * s;
    }
    return static_cast<float>(std::sqrt(sumSq / static_cast<double>(endIdx - startIdx)));
}

float computePeak(const std::vector<float>& buf) {
    float peak = 0.0f;
    for (float s : buf) {
        const float a = std::abs(s);
        if (a > peak) {
            peak = a;
        }
    }
    return peak;
}

std::wstring toLowerWide(std::wstring s) {
    for (wchar_t& ch : s) {
        ch = static_cast<wchar_t>(std::towlower(ch));
    }
    return s;
}

bool isSfzFile(const std::filesystem::path& p) {
    return toLowerWide(p.extension().wstring()) == L".sfz";
}

bool isRetunedSfz(const std::filesystem::path& p) {
    return toLowerWide(p.filename().wstring()).find(L"retuned") != std::wstring::npos;
}

std::wstring findSfzInBaseDir(const std::filesystem::path& baseDir) {
    std::error_code ec;
    if (baseDir.empty() || !std::filesystem::exists(baseDir, ec) ||
        !std::filesystem::is_directory(baseDir, ec)) {
        return {};
    }

    static constexpr const wchar_t* kPreferredNames[] = {
        L"SalamanderGrandPianoV3.sfz",
        L"SalamanderGrandPiano-V3.sfz",
        L"SalamanderGrandPianoV3_44.1khz16bit.sfz"
    };
    for (const wchar_t* name : kPreferredNames) {
        const auto candidate = baseDir / name;
        if (std::filesystem::exists(candidate, ec) &&
            std::filesystem::is_regular_file(candidate, ec)) {
            return candidate.wstring();
        }
    }

    std::vector<std::filesystem::path> nonRetuned;
    std::vector<std::filesystem::path> subdirs;
    for (const auto& entry : std::filesystem::directory_iterator(baseDir, ec)) {
        if (ec) {
            break;
        }
        if (entry.is_regular_file(ec) && isSfzFile(entry.path()) && !isRetunedSfz(entry.path())) {
            nonRetuned.push_back(entry.path());
        } else if (entry.is_directory(ec)) {
            subdirs.push_back(entry.path());
        }
    }

    if (!nonRetuned.empty()) {
        std::sort(nonRetuned.begin(), nonRetuned.end());
        return nonRetuned.front().wstring();
    }

    std::sort(subdirs.begin(), subdirs.end());
    for (const auto& sub : subdirs) {
        for (const wchar_t* name : kPreferredNames) {
            const auto candidate = sub / name;
            if (std::filesystem::exists(candidate, ec) &&
                std::filesystem::is_regular_file(candidate, ec)) {
                return candidate.wstring();
            }
        }
        std::vector<std::filesystem::path> subNonRetuned;
        for (const auto& entry : std::filesystem::directory_iterator(sub, ec)) {
            if (ec) {
                break;
            }
            if (entry.is_regular_file(ec) && isSfzFile(entry.path()) && !isRetunedSfz(entry.path())) {
                subNonRetuned.push_back(entry.path());
            }
        }
        if (!subNonRetuned.empty()) {
            std::sort(subNonRetuned.begin(), subNonRetuned.end());
            return subNonRetuned.front().wstring();
        }
    }
    return {};
}

std::wstring locateTestSfzPath() {
    std::error_code ec;
    const DWORD envLen = GetEnvironmentVariableW(L"ISYNTH_SFZ_PATH", nullptr, 0);
    if (envLen > 0) {
        std::wstring envVal(envLen, L'\0');
        const DWORD written = GetEnvironmentVariableW(L"ISYNTH_SFZ_PATH", envVal.data(), envLen);
        if (written > 0 && written < envLen) {
            envVal.resize(written);
            const std::filesystem::path p(envVal);
            if (std::filesystem::exists(p, ec) && std::filesystem::is_regular_file(p, ec)) {
                return p.wstring();
            }
            if (std::filesystem::exists(p, ec) && std::filesystem::is_directory(p, ec)) {
                const auto found = findSfzInBaseDir(p);
                if (!found.empty()) {
                    return found;
                }
            }
        }
    }

    std::vector<std::filesystem::path> candidates;
    std::wstring exeBuf(512, L'\0');
    const DWORD exeLen = GetModuleFileNameW(nullptr, exeBuf.data(), static_cast<DWORD>(exeBuf.size()));
    if (exeLen > 0 && exeLen < exeBuf.size()) {
        exeBuf.resize(exeLen);
        const auto exeDir = std::filesystem::path(exeBuf).parent_path();
        candidates.push_back(exeDir / L"assets" / L"salamander");
        candidates.push_back(exeDir / L".." / L"assets" / L"salamander");
        candidates.push_back(exeDir / L".." / L".." / L"assets" / L"salamander");
    }
    const auto cwd = std::filesystem::current_path(ec);
    if (!cwd.empty()) {
        candidates.push_back(cwd / L"assets" / L"salamander");
    }

    for (const auto& base : candidates) {
        const auto found = findSfzInBaseDir(base);
        if (!found.empty()) {
            return found;
        }
    }
    return {};
}

// -----------------------------------------------------------------------------
// Spy ISfizzAdapter for lock-free UI/audio thread isolation testing
// -----------------------------------------------------------------------------
class SpySfizzAdapter final : public ISfizzAdapter {
public:
    enum class CallOp {
        LoadFile,
        SetSampleRate,
        SetSamplesPerBlock,
        SetNumVoices,
        SendNoteOn,
        SendNoteOff,
        SendCc,
        AllSoundOff,
        SetFreewheeling,
        NumActiveVoices,
        RenderBlock
    };

    struct CallRecord {
        CallOp op;
        int arg1 = 0;
        int arg2 = 0;
        int arg3 = 0;
        std::thread::id threadId{};
    };

    bool loadFile(const std::string& pathUtf8) override {
        record(CallOp::LoadFile);
        loadedPath = pathUtf8;
        return !pathUtf8.empty();
    }

    void setSampleRate(float sr) override {
        record(CallOp::SetSampleRate, static_cast<int>(sr));
        sampleRate = sr;
    }

    void setSamplesPerBlock(int maxFrames) override {
        record(CallOp::SetSamplesPerBlock, maxFrames);
        samplesPerBlock = maxFrames;
    }

    void setNumVoices(int numVoices) override {
        record(CallOp::SetNumVoices, numVoices);
        maxVoices = numVoices;
    }

    void sendNoteOn(int delay, int note, int midiVelocity) override {
        record(CallOp::SendNoteOn, delay, note, midiVelocity);
        if (note >= 0 && note < 128) {
            if (midiVelocity > 0) {
                activeNotes[static_cast<size_t>(note)] = true;
                velocities[static_cast<size_t>(note)] = static_cast<float>(midiVelocity) / 127.0f;
            } else {
                activeNotes[static_cast<size_t>(note)] = false;
            }
        }
    }

    void sendNoteOff(int delay, int note, int midiVelocity) override {
        record(CallOp::SendNoteOff, delay, note, midiVelocity);
        if (note >= 0 && note < 128) {
            activeNotes[static_cast<size_t>(note)] = false;
        }
    }

    void sendCc(int delay, int cc, int value) override {
        record(CallOp::SendCc, delay, cc, value);
        if (cc == 123) {
            activeNotes.fill(false);
        }
    }

    void allSoundOff() override {
        record(CallOp::AllSoundOff);
        activeNotes.fill(false);
    }

    void setFreewheeling(bool enable) override {
        record(CallOp::SetFreewheeling, enable ? 1 : 0);
        freewheeling = enable;
    }

    int numActiveVoices() const override {
        recordConst(CallOp::NumActiveVoices);
        int count = 0;
        for (bool on : activeNotes) {
            if (on) {
                ++count;
            }
        }
        return count;
    }

    void renderBlock(float* leftOut, float* rightOut, int numFrames) override {
        record(CallOp::RenderBlock, numFrames);
        if (!leftOut || !rightOut || numFrames <= 0) {
            return;
        }
        for (int i = 0; i < numFrames; ++i) {
            float sample = 0.0f;
            for (int n = 0; n < 128; ++n) {
                if (activeNotes[static_cast<size_t>(n)]) {
                    const float freq = midiToFreqHz(n);
                    const double t = static_cast<double>(phaseSample_) / static_cast<double>(sampleRate);
                    constexpr double kTwoPi = 6.28318530717958647692;
                    sample += 0.25f * velocities[static_cast<size_t>(n)] *
                              static_cast<float>(std::sin(kTwoPi * freq * t));
                }
            }
            leftOut[i] = sample;
            rightOut[i] = sample;
            ++phaseSample_;
        }
    }

    void clearRecords() {
        std::lock_guard<std::mutex> lock(mutex_);
        records_.clear();
    }

    std::vector<CallRecord> snapshotRecords() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return records_;
    }

    std::string loadedPath;
    float sampleRate = 48000.0f;
    int samplesPerBlock = 512;
    int maxVoices = 64;
    bool freewheeling = false;
    std::array<bool, 128> activeNotes{};
    std::array<float, 128> velocities{};

private:
    void record(CallOp op, int a1 = 0, int a2 = 0, int a3 = 0) const {
        std::lock_guard<std::mutex> lock(mutex_);
        records_.push_back(CallRecord{op, a1, a2, a3, std::this_thread::get_id()});
    }

    void recordConst(CallOp op) const {
        record(op);
    }

    mutable std::mutex mutex_;
    mutable std::vector<CallRecord> records_;
    uint64_t phaseSample_ = 0;
};

// -----------------------------------------------------------------------------
// 1. SynthTypes & LoudnessMeter sanity
// -----------------------------------------------------------------------------
void testSynthTypes() {
    const float nanVal = std::numeric_limits<float>::quiet_NaN();
    const float infVal = std::numeric_limits<float>::infinity();

    CHECK(sanitizeSampleRate(nanVal) == 48000.0f);
    CHECK(sanitizeSampleRate(infVal) == 48000.0f);
    CHECK(sanitizeSampleRate(1000.0f) == 8000.0f);
    CHECK(sanitizeSampleRate(500000.0f) == 384000.0f);
    CHECK(sanitizeSampleRate(44100.0f) == 44100.0f);

    CHECK(clampFloat(nanVal, 0.2f, 0.9f) == 0.2f);
    CHECK(clampFloat(-1.0f, 0.0f, 1.0f) == 0.0f);
    CHECK(clampFloat(2.0f, 0.0f, 1.0f) == 1.0f);

    PianoParams defaults{};
    CHECK(std::abs(defaults.masterGain - 0.80f) < 1e-6f);
    CHECK(std::abs(defaults.reverbWet - 0.18f) < 1e-6f);

    const PianoParams dirty = sanitizePianoParams(PianoParams{nanVal, 2.5f});
    CHECK(dirty.masterGain == 0.0f);
    CHECK(dirty.reverbWet == 1.0f);

    CHECK(std::abs(midiToFreqHz(69) - 440.0f) < 1e-4f);
    CHECK(std::abs(midiToFreqHz(57) - 220.0f) < 1e-4f);
    CHECK(std::abs(midiToFreqHz(60) - 261.625565f) < 1e-3f);

    // R1 makeup gain constants & helper contract
    CHECK(PianoEngine::kMasterMakeupGain == 3.0f);
    CHECK(PianoEngine::effectiveMasterGain(0.0f) == 0.0f);
    CHECK(std::abs(PianoEngine::effectiveMasterGain(0.5f) - 1.5f) < 1e-6f);
    CHECK(std::abs(PianoEngine::effectiveMasterGain(1.0f) - 3.0f) < 1e-6f);
    CHECK(PianoEngine::effectiveMasterGain(nanVal) == 0.0f);
    CHECK(PianoEngine::effectiveMasterGain(-0.25f) == 0.0f);
    CHECK(std::abs(PianoEngine::effectiveMasterGain(2.0f) - 3.0f) < 1e-6f);
}

// -----------------------------------------------------------------------------
// 2. SpscEventQueue unit & concurrent SPSC stress test
// -----------------------------------------------------------------------------
void testSpscEventQueue() {
    SpscEventQueue<8> q;
    CHECK(q.kCapacity == 8);
    CHECK(q.empty());
    CHECK(q.sizeApprox() == 0);

    MidiEvent ev{};
    CHECK(!q.tryPop(ev));

    // FIFO ordering across all event types
    CHECK(q.tryPush(MidiEvent{MidiEventType::NoteOn, 60, 0.75f}));
    CHECK(q.tryPush(MidiEvent{MidiEventType::NoteOff, 60, 0.0f}));
    CHECK(q.tryPush(MidiEvent{MidiEventType::AllNotesOff, 0, 0.0f}));
    CHECK(q.tryPush(MidiEvent{MidiEventType::Panic, 0, 0.0f}));
    CHECK(!q.empty());
    CHECK(q.sizeApprox() == 4);

    std::vector<MidiEvent> drained;
    const size_t nDrained = q.drainAll([&](const MidiEvent& item) {
        drained.push_back(item);
    });
    CHECK(nDrained == 4);
    CHECK(q.empty());
    CHECK(q.sizeApprox() == 0);
    CHECK(drained.size() == 4);
    CHECK(drained[0].type == MidiEventType::NoteOn && drained[0].note == 60 && std::abs(drained[0].velocity - 0.75f) < 1e-6f);
    CHECK(drained[1].type == MidiEventType::NoteOff && drained[1].note == 60);
    CHECK(drained[2].type == MidiEventType::AllNotesOff);
    CHECK(drained[3].type == MidiEventType::Panic);

    // Wrap-around and full-queue overflow safety
    for (int cycle = 0; cycle < 5; ++cycle) {
        for (int i = 0; i < 6; ++i) {
            CHECK(q.tryPush(MidiEvent{MidiEventType::NoteOn, cycle * 10 + i, 0.5f}));
        }
        CHECK(q.sizeApprox() == 6);
        for (int i = 0; i < 4; ++i) {
            CHECK(q.tryPop(ev));
            CHECK(ev.note == cycle * 10 + i);
        }
        // 2 left; push 6 more -> exact full capacity 8
        for (int i = 6; i < 12; ++i) {
            CHECK(q.tryPush(MidiEvent{MidiEventType::NoteOn, cycle * 10 + i, 0.6f}));
        }
        CHECK(q.sizeApprox() == 8);
        // Overflow push must fail safely without corrupting queued items
        CHECK(!q.tryPush(MidiEvent{MidiEventType::Panic, 99, 1.0f}));
        CHECK(q.sizeApprox() == 8);

        for (int i = 4; i < 12; ++i) {
            CHECK(q.tryPop(ev));
            CHECK(ev.type == MidiEventType::NoteOn);
            CHECK(ev.note == cycle * 10 + i);
        }
        CHECK(q.empty());
    }

    // reset()
    CHECK(q.tryPush(MidiEvent{MidiEventType::NoteOn, 72, 0.9f}));
    q.reset();
    CHECK(q.empty());
    CHECK(!q.tryPop(ev));

    // Concurrent single-producer / single-consumer stress test (zero mutexes)
    SpscEventQueue<512> cq;
    constexpr int kTotalEvents = 200000;
    std::atomic<bool> producerDone{false};
    std::atomic<int> consumedCount{0};

    std::thread consumer([&]() {
        int expectedSeq = 0;
        while (expectedSeq < kTotalEvents) {
            if ((expectedSeq & 1) == 0) {
                MidiEvent item{};
                if (cq.tryPop(item)) {
                    if (item.note != expectedSeq ||
                        item.type != static_cast<MidiEventType>(expectedSeq % 4)) {
                        ++gFailures;
                        break;
                    }
                    ++expectedSeq;
                } else if (producerDone.load(std::memory_order_acquire) && cq.empty()) {
                    break;
                } else {
                    std::this_thread::yield();
                }
            } else {
                const size_t got = cq.drainAll([&](const MidiEvent& item) {
                    if (item.note != expectedSeq ||
                        item.type != static_cast<MidiEventType>(expectedSeq % 4)) {
                        ++gFailures;
                    }
                    ++expectedSeq;
                });
                if (got == 0) {
                    if (producerDone.load(std::memory_order_acquire) && cq.empty()) {
                        break;
                    }
                    std::this_thread::yield();
                }
            }
        }
        consumedCount.store(expectedSeq, std::memory_order_release);
    });

    std::thread producer([&]() {
        for (int seq = 0; seq < kTotalEvents; ++seq) {
            const MidiEvent item{
                static_cast<MidiEventType>(seq % 4),
                seq,
                static_cast<float>(seq % 127) / 127.0f
            };
            while (!cq.tryPush(item)) {
                std::this_thread::yield();
            }
        }
        producerDone.store(true, std::memory_order_release);
    });

    producer.join();
    consumer.join();
    CHECK(consumedCount.load() == kTotalEvents);
    CHECK(cq.empty());
}

// -----------------------------------------------------------------------------
// 3. Freeverb DSP verification
// -----------------------------------------------------------------------------
void testFreeverb() {
    Freeverb fv(48000.0f);
    CHECK(std::abs(fv.wetMix() - Freeverb::kDefaultWetMix) < 1e-6f);
    CHECK(fv.wetMix() >= Freeverb::kMinRecommendedWet && fv.wetMix() <= Freeverb::kMaxRecommendedWet);
    CHECK(fv.sampleRate() == 48000.0f);

    auto runImpulse = [&](float sr, float wetMix, size_t totalFrames) {
        Freeverb rev(sr);
        rev.setWetMix(wetMix);
        std::vector<float> buf(totalFrames * 2, 0.0f);
        buf[0] = 1.0f;
        buf[1] = 1.0f;
        rev.processStereo(buf.data(), totalFrames);
        return buf;
    };

    // Dry (wet=0.0f) vs Wet (wet=0.18f) impulse response
    constexpr size_t kFrames = 24000; // 0.5 s at 48 kHz
    const auto dryOut = runImpulse(48000.0f, 0.0f, kFrames);
    const auto wetOut = runImpulse(48000.0f, 0.18f, kFrames);
    const auto fullWetOut = runImpulse(48000.0f, 1.0f, kFrames);

    CHECK(std::abs(dryOut[0] - 1.0f) < 1e-6f && std::abs(dryOut[1] - 1.0f) < 1e-6f);
    CHECK(computeRms(dryOut, 2) == 0.0f);

    // Wet 0.18: frame 0 has 0.82 dry; post-impulse tail is non-zero, finite, stereo (L != R), and decaying
    CHECK(std::abs(wetOut[0] - 0.82f) < 1e-4f);
    bool stereoDiffers = false;
    for (size_t f = 0; f < kFrames; ++f) {
        const float l = wetOut[2 * f];
        const float r = wetOut[2 * f + 1];
        CHECK(std::isfinite(l) && std::isfinite(r));
        if (std::abs(l - r) > 1e-5f) {
            stereoDiffers = true;
        }
    }
    CHECK(stereoDiffers);

    const float earlyTailRms = computeRms(wetOut, 2000 * 2, 4000 * 2);
    const float lateTailRms = computeRms(wetOut, 18000 * 2, 6000 * 2);
    const float fullTailRms = computeRms(fullWetOut, 2000 * 2, 4000 * 2);
    CHECK(earlyTailRms > 1e-4f);
    CHECK(lateTailRms > 1e-5f);
    CHECK(lateTailRms < earlyTailRms);

    // Tail amplitude scales linearly with wetMix (18% of 100% wet)
    const float ratio = earlyTailRms / std::max(1e-7f, fullTailRms);
    CHECK(std::abs(ratio - 0.18f) < 0.01f);

    // NaN / Inf immunity & recovery
    {
        Freeverb nanVerb(48000.0f);
        std::vector<float> bad(128 * 2, 0.0f);
        bad[0] = std::numeric_limits<float>::quiet_NaN();
        bad[1] = std::numeric_limits<float>::infinity();
        bad[2] = -std::numeric_limits<float>::infinity();
        bad[3] = std::numeric_limits<float>::quiet_NaN();
        bad[4] = 0.5f;
        bad[5] = -0.5f;
        nanVerb.processStereo(bad.data(), 128);
        for (float s : bad) {
            CHECK(std::isfinite(s));
        }
    }

    // Sample-rate scaling across 44100, 48000, 96000
    {
        Freeverb srVerb(44100.0f);
        for (float sr : {44100.0f, 48000.0f, 96000.0f}) {
            srVerb.setSampleRate(sr);
            CHECK(srVerb.sampleRate() == sr);
            const size_t nFrames = static_cast<size_t>(sr * 0.25f);
            std::vector<float> buf(nFrames * 2, 0.0f);
            buf[0] = 0.8f;
            buf[1] = 0.8f;
            srVerb.processStereo(buf.data(), nFrames);
            for (float s : buf) {
                CHECK(std::isfinite(s));
            }
            CHECK(computeRms(buf, 2000) > 1e-4f);
        }
    }
}

// -----------------------------------------------------------------------------
// 4. PianoEngine + SpySfizzAdapter (thread isolation, FIFO, overflow, clear)
// -----------------------------------------------------------------------------
void testPianoEngineWithSpyAdapter() {
    auto spyPtr = std::make_unique<SpySfizzAdapter>();
    SpySfizzAdapter* spy = spyPtr.get();

    PianoEngine engine(48000.0f, std::move(spyPtr));
    CHECK(engine.loadInstrument("spy://SalamanderGrandPianoV3.sfz"));
    CHECK(engine.isInstrumentLoaded());

    // Clear initial setup calls before testing UI-thread isolation
    spy->clearRecords();

    // UI-thread operations MUST NEVER call ISfizzAdapter directly
    CHECK(engine.noteOn(60, 0.85f));
    CHECK(engine.noteOn(64, 0.50f));
    CHECK(engine.noteOff(60));
    engine.allNotesOff();
    engine.panic();
    engine.setParams(PianoParams{0.90f, 0.18f});
    engine.setSampleRate(44100.0f);
    CHECK(engine.activeVoiceCount() == 0);
    CHECK(engine.pendingEventCount() == 5);
    CHECK(spy->snapshotRecords().empty());

    // Reset queue and test exact FIFO ordering: noteOn(60); allNotesOff(); noteOn(64);
    engine.clearPendingEvents();
    CHECK(engine.pendingEventCount() == 0);
    CHECK(spy->snapshotRecords().empty());

    CHECK(engine.noteOn(60, 0.80f));
    engine.allNotesOff();
    CHECK(engine.noteOn(64, 0.80f));
    CHECK(engine.pendingEventCount() == 3);
    CHECK(spy->snapshotRecords().empty());

    std::thread audioThread([&]() {
        std::vector<float> out(512 * 2, 0.0f);
        engine.renderStereo(out.data(), 512);
        for (float s : out) {
            CHECK(std::isfinite(s) && s > -1.0f && s < 1.0f);
        }
        CHECK(computeRms(out) > 0.01f);
    });
    audioThread.join();

    CHECK(engine.pendingEventCount() == 0);
    CHECK(engine.activeVoiceCount() == 1);

    const auto recs = spy->snapshotRecords();
    // Expect: SetSampleRate(44100) -> SendNoteOn(60) -> SendNoteOff(60) -> SendCc(123,0) -> SendNoteOn(64) -> RenderBlock(512) -> NumActiveVoices
    bool sawNoteOn60 = false;
    bool sawAllOff = false;
    bool sawNoteOn64AfterAllOff = false;
    bool sawRenderAfterEvents = false;
    for (const auto& r : recs) {
        if (r.op == SpySfizzAdapter::CallOp::SendNoteOn && r.arg2 == 60) {
            sawNoteOn60 = true;
            CHECK(!sawAllOff && !sawRenderAfterEvents);
        } else if (r.op == SpySfizzAdapter::CallOp::SendCc && r.arg2 == 123) {
            CHECK(sawNoteOn60);
            sawAllOff = true;
            CHECK(!sawRenderAfterEvents);
        } else if (r.op == SpySfizzAdapter::CallOp::SendNoteOn && r.arg2 == 64) {
            CHECK(sawAllOff);
            sawNoteOn64AfterAllOff = true;
            CHECK(!sawRenderAfterEvents);
        } else if (r.op == SpySfizzAdapter::CallOp::RenderBlock) {
            CHECK(sawNoteOn64AfterAllOff);
            sawRenderAfterEvents = true;
        }
    }
    CHECK(sawNoteOn60 && sawAllOff && sawNoteOn64AfterAllOff && sawRenderAfterEvents);

    // Queue overflow + undroppable panic()
    spy->clearRecords();
    for (int i = 0; i < 600; ++i) {
        (void)engine.noteOn(48 + (i % 24), 0.8f);
    }
    engine.panic();
    CHECK(spy->snapshotRecords().empty());

    std::vector<float> postPanic(256 * 2, 0.0f);
    engine.renderStereo(postPanic.data(), 256);
    CHECK(engine.activeVoiceCount() == 0);
    CHECK(computeRms(postPanic) == 0.0f);

    // clearPendingEvents() drops queued events + overflow flags cleanly
    for (int i = 0; i < 600; ++i) {
        (void)engine.noteOn(48 + (i % 16), 0.8f);
    }
    engine.panic();
    engine.clearPendingEvents();
    spy->clearRecords();
    engine.renderStereo(postPanic.data(), 256);
    CHECK(engine.activeVoiceCount() == 0);
    CHECK(computeRms(postPanic) == 0.0f);
    for (const auto& r : spy->snapshotRecords()) {
        CHECK(r.op != SpySfizzAdapter::CallOp::SendNoteOn);
        CHECK(r.op != SpySfizzAdapter::CallOp::AllSoundOff);
    }

    // Subsequent noteOn after clearPendingEvents still plays
    CHECK(engine.noteOn(69, 0.85f));
    engine.renderStereo(postPanic.data(), 256);
    CHECK(engine.activeVoiceCount() == 1);
    CHECK(computeRms(postPanic) > 0.01f);

    // Concurrent UI producer / audio consumer thread-ID isolation check
    engine.panic();
    engine.renderStereo(postPanic.data(), 256);
    spy->clearRecords();

    std::atomic<bool> stopAudio{false};
    std::thread::id audioThreadId{};
    std::thread rtThread([&]() {
        audioThreadId = std::this_thread::get_id();
        std::vector<float> buf(256 * 2, 0.0f);
        while (!stopAudio.load(std::memory_order_acquire)) {
            engine.renderStereo(buf.data(), 256);
        }
    });

    for (int i = 0; i < 300; ++i) {
        const int note = 48 + (i % 24);
        (void)engine.noteOn(note, 0.75f);
        (void)engine.activeVoiceCount();
        if ((i % 4) == 0) {
            (void)engine.noteOff(note);
        }
        if ((i % 50) == 0) {
            engine.allNotesOff();
        }
    }
    stopAudio.store(true, std::memory_order_release);
    rtThread.join();

    for (const auto& r : spy->snapshotRecords()) {
        CHECK(r.threadId == audioThreadId);
    }
}

// -----------------------------------------------------------------------------
// 5. PianoEngine + RealSfizzAdapter with Salamander Grand Piano .sfz
// -----------------------------------------------------------------------------
void testPianoEngineWithRealSfizzAndSalamander() {
    const std::wstring sfzPath = locateTestSfzPath();
    CHECK(!sfzPath.empty());
    if (sfzPath.empty()) {
        std::printf("SKIP/FAIL: Salamander .sfz not found under assets/salamander/ or ISYNTH_SFZ_PATH.\n");
        return;
    }

    PianoEngine engine(48000.0f);
    engine.setFreewheeling(true);
    const bool loaded = engine.loadInstrumentWide(sfzPath);
    CHECK(loaded);
    CHECK(engine.isInstrumentLoaded());
    CHECK(!engine.loadedInstrumentPath().empty());
    if (!loaded) {
        return;
    }

    auto renderBlocks = [&](size_t totalFrames) {
        std::vector<float> out(totalFrames * 2, 0.0f);
        size_t offset = 0;
        while (offset < totalFrames) {
            const size_t chunk = std::min<size_t>(256, totalFrames - offset);
            engine.renderStereo(out.data() + offset * 2, chunk);
            offset += chunk;
        }
        for (float s : out) {
            CHECK(std::isfinite(s) && s > -1.0f && s < 1.0f);
        }
        return out;
    };

    // 1. Register checks: C2 (36), C4 (60), C6 (84)
    for (int midi : {36, 60, 84}) {
        CHECK(engine.noteOn(midi, 0.90f));
        const auto attackBuf = renderBlocks(9600); // 200 ms
        CHECK(engine.activeVoiceCount() >= 1);
        CHECK(computeRms(attackBuf) > 0.005f);

        CHECK(engine.noteOff(midi));
        const auto releaseBuf = renderBlocks(9600);
        CHECK(computeRms(releaseBuf) > 1e-5f);

        engine.panic();
        const auto silent = renderBlocks(256);
        CHECK(engine.activeVoiceCount() == 0);
        CHECK(computeRms(silent) == 0.0f);
    }

    // 2. Polyphonic Cmaj9 chord (C3+G3+D4+E4+B4)
    for (int midi : {48, 55, 62, 64, 71}) {
        CHECK(engine.noteOn(midi, 0.85f));
    }
    const auto chordBuf = renderBlocks(12000);
    CHECK(engine.activeVoiceCount() >= 5);
    CHECK(computeRms(chordBuf) > 0.01f);
    engine.panic();
    (void)renderBlocks(256);
    CHECK(engine.activeVoiceCount() == 0);

    // 3. Velocity dynamics (0.25f vs 0.95f on C4)
    CHECK(engine.noteOn(60, 0.25f));
    const auto softBuf = renderBlocks(9600);
    engine.panic();
    (void)renderBlocks(256);

    CHECK(engine.noteOn(60, 0.95f));
    const auto loudBuf = renderBlocks(9600);
    engine.panic();
    (void)renderBlocks(256);

    const float softRms = computeRms(softBuf);
    const float loudRms = computeRms(loudBuf);
    CHECK(softRms > 1e-4f);
    CHECK(loudRms > softRms * 1.5f);

    // 4. Freeverb 15-20% wet vs dry tail energy comparison on Salamander note release
    // Use high treble C6 (84) staccato so dry piano sample decays rapidly while Freeverb room tail persists
    auto renderStaccatoC6Tail = [&](float reverbWet) {
        engine.setParams(PianoParams{0.80f, reverbWet});
        CHECK(engine.noteOn(84, 0.90f));
        const auto hit = renderBlocks(1024);
        CHECK(computeRms(hit) > 0.003f);
        CHECK(engine.noteOff(84));
        (void)renderBlocks(16384); // ~340 ms release settle
        return renderBlocks(24000); // 0.5 s tail window
    };

    const auto dryTail = renderStaccatoC6Tail(0.0f);
    engine.panic();
    (void)renderBlocks(256);

    const auto wetTail = renderStaccatoC6Tail(Freeverb::kDefaultWetMix);
    engine.panic();
    (void)renderBlocks(256);

    // Verify stereo room decorrelation (L != R) and wet room tail persistence vs dry
    double diffSq = 0.0;
    for (size_t i = 0; i + 1 < wetTail.size(); i += 2) {
        const double d = static_cast<double>(wetTail[i]) - static_cast<double>(wetTail[i + 1]);
        diffSq += d * d;
    }
    const float stereoDiffRms = static_cast<float>(std::sqrt(diffSq / static_cast<double>(wetTail.size() / 2)));
    const float dryTailRms = computeRms(dryTail);
    const float wetTailRms = computeRms(wetTail);
    CHECK(stereoDiffRms > 1e-4f);
    CHECK(wetTailRms > dryTailRms);
}

// -----------------------------------------------------------------------------
// 6. R1 Loudness Calibration & Headroom (Salamander + LoudnessMeter)
// -----------------------------------------------------------------------------
void testLoudnessCalibrationAndHeadroom() {
    const float nanVal = std::numeric_limits<float>::quiet_NaN();
    CHECK(PianoEngine::kMasterMakeupGain == 3.0f);
    CHECK(PianoEngine::effectiveMasterGain(0.0f) == 0.0f);
    CHECK(std::abs(PianoEngine::effectiveMasterGain(0.5f) - 1.5f) < 1e-6f);
    CHECK(std::abs(PianoEngine::effectiveMasterGain(1.0f) - 3.0f) < 1e-6f);
    CHECK(PianoEngine::effectiveMasterGain(nanVal) == 0.0f);

    const std::wstring sfzPath = locateTestSfzPath();
    CHECK(!sfzPath.empty());
    if (sfzPath.empty()) {
        return;
    }

    PianoEngine engine(48000.0f);
    engine.setFreewheeling(true);
    const bool loaded = engine.loadInstrumentWide(sfzPath);
    CHECK(loaded);
    if (!loaded) {
        return;
    }

    struct LevelStats {
        float rms = 0.0f;
        float peak = 0.0f;
        double lufs = -120.0;
    };

    auto renderOneSecond = [&](const std::vector<int>& notes, float velocity, float masterGain) {
        engine.panic();
        {
            std::vector<float> clearBuf(256 * 2, 0.0f);
            engine.renderStereo(clearBuf.data(), 256);
        }
        engine.setParams(PianoParams{masterGain, Freeverb::kDefaultWetMix});
        for (int note : notes) {
            CHECK(engine.noteOn(note, velocity));
        }

        constexpr size_t kTotalFrames = 48000; // 1.0 s at 48 kHz
        std::vector<float> out(kTotalFrames * 2, 0.0f);
        size_t offset = 0;
        while (offset < kTotalFrames) {
            const size_t chunk = std::min<size_t>(256, kTotalFrames - offset);
            engine.renderStereo(out.data() + offset * 2, chunk);
            offset += chunk;
        }
        for (float s : out) {
            CHECK(std::isfinite(s) && s > -1.0f && s < 1.0f);
        }

        LevelStats stats{};
        stats.rms = computeRms(out);
        stats.peak = computePeak(out);
        stats.lufs = LoudnessMeter::measureLufs(out.data(), out.size(), 48000.0);

        engine.panic();
        {
            std::vector<float> clearBuf(256 * 2, 0.0f);
            engine.renderStereo(clearBuf.data(), 256);
        }
        return stats;
    };

    // 0% masterGain -> exact silence
    const LevelStats c4Gain0 = renderOneSecond({60}, 0.85f, 0.00f);
    CHECK(c4Gain0.rms == 0.0f);
    CHECK(c4Gain0.peak == 0.0f);

    // Single note C4 (MIDI 60, vel=0.85f): baseline 100% was 0.03225 RMS / -29.59 LUFS
    const LevelStats c4Gain50 = renderOneSecond({60}, 0.85f, 0.50f);
    const LevelStats c4Gain75 = renderOneSecond({60}, 0.85f, 0.75f);
    const LevelStats c4Gain80 = renderOneSecond({60}, 0.85f, 0.80f);
    const LevelStats c4Gain100 = renderOneSecond({60}, 0.85f, 1.00f);

    CHECK(c4Gain50.rms >= 0.03225f);
    CHECK(c4Gain50.lufs >= -29.59);
    CHECK(c4Gain75.rms >= 0.03225f);
    CHECK(c4Gain75.lufs >= -29.59);
    CHECK(c4Gain80.rms > c4Gain75.rms);
    CHECK(c4Gain100.rms > c4Gain75.rms * 1.25f);
    CHECK(c4Gain100.lufs - c4Gain75.lufs >= 2.0);
    CHECK(c4Gain100.lufs - c4Gain50.lufs >= 5.0);
    CHECK(c4Gain100.peak < 1.0f);

    // 4-note Cmaj7 chord (48, 52, 55, 59, vel=0.85f): baseline 100% was 0.04355 RMS / -26.35 LUFS
    const LevelStats cmaj7Gain50 = renderOneSecond({48, 52, 55, 59}, 0.85f, 0.50f);
    const LevelStats cmaj7Gain75 = renderOneSecond({48, 52, 55, 59}, 0.85f, 0.75f);
    const LevelStats cmaj7Gain80 = renderOneSecond({48, 52, 55, 59}, 0.85f, 0.80f);
    const LevelStats cmaj7Gain100 = renderOneSecond({48, 52, 55, 59}, 0.85f, 1.00f);

    CHECK(cmaj7Gain50.rms >= 0.04355f);
    CHECK(cmaj7Gain50.lufs >= -26.35);
    CHECK(cmaj7Gain75.rms >= 0.04355f);
    CHECK(cmaj7Gain75.lufs >= -26.35);
    CHECK(cmaj7Gain80.rms > cmaj7Gain75.rms);
    CHECK(cmaj7Gain100.rms > cmaj7Gain75.rms * 1.25f);
    CHECK(cmaj7Gain100.lufs - cmaj7Gain75.lufs >= 2.0);
    CHECK(cmaj7Gain100.lufs - cmaj7Gain50.lufs >= 5.0);
    CHECK(cmaj7Gain100.peak < 1.0f);

    // Dense fortissimo chord headroom check (soft limiter prevents digital clipping >= 1.0)
    const LevelStats fffChord = renderOneSecond({48, 52, 55, 59, 62, 67}, 1.00f, 1.00f);
    CHECK(fffChord.rms > cmaj7Gain100.rms);
    CHECK(fffChord.peak < 1.0f);

    // Velocity dynamics preserved at default 0.80f masterGain
    const LevelStats softC4 = renderOneSecond({60}, 0.25f, 0.80f);
    const LevelStats loudC4 = renderOneSecond({60}, 0.95f, 0.80f);
    CHECK(softC4.rms > 1e-4f);
    CHECK(loudC4.rms > softC4.rms * 1.5f);
}

} // namespace

int main() {
    testSynthTypes();
    testSpscEventQueue();
    testFreeverb();
    testPianoEngineWithSpyAdapter();
    testPianoEngineWithRealSfizzAndSalamander();
    testLoudnessCalibrationAndHeadroom();

    if (gFailures == 0) {
        std::printf("[PASS] All M2/M5 DSP tests passed.\n");
        return 0;
    }
    std::printf("[FAIL] %d DSP test(s) failed.\n", gFailures.load());
    return 1;
}
