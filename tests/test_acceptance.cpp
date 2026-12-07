#include "app/AppController.h"
#include "audio/AudioBackend.h"
#include "audio/WasapiAudioBackend.h"
#include "audio/WaveOutAudioBackend.h"
#include "chord/ChordRecognizer.h"
#include "dsp/Freeverb.h"
#include "dsp/LoudnessMeter.h"
#include "dsp/PianoEngine.h"
#include "dsp/SfizzAdapter.h"
#include "dsp/SynthTypes.h"
#include "gui/ControlPanelLayout.h"
#include "gui/MainWindow.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <mmreg.h>
#include <ks.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>
#include <audioclient.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace isynth;

int gFailures = 0;

void checkImpl(bool cond, const char* expr, int line, const char* detail = nullptr) {
    if (!cond) {
        if (detail != nullptr) {
            std::fprintf(stderr, "[ACCEPTANCE FAIL] line %d: %s (%s)\n", line, expr, detail);
        } else {
            std::fprintf(stderr, "[ACCEPTANCE FAIL] line %d: %s\n", line, expr);
        }
        ++gFailures;
    }
}

#define CHECK(expr) checkImpl((expr), #expr, __LINE__)
#define CHECK_MSG(expr, msg) checkImpl((expr), #expr, __LINE__, (msg))

float computeRms(const float* data, size_t count) {
    if (data == nullptr || count == 0) {
        return 0.0f;
    }
    double sumSq = 0.0;
    for (size_t i = 0; i < count; ++i) {
        const double v = static_cast<double>(data[i]);
        sumSq += v * v;
    }
    return static_cast<float>(std::sqrt(sumSq / static_cast<double>(count)));
}

float computeRms(const std::vector<float>& buf) {
    return computeRms(buf.data(), buf.size());
}

std::vector<float> renderStereoBlocks(app::AppController& ctrl, size_t totalFrames) {
    std::vector<float> out(totalFrames * 2, 0.0f);
    size_t offset = 0;
    while (offset < totalFrames) {
        const size_t chunk = std::min<size_t>(256, totalFrames - offset);
        ctrl.pianoEngine().renderStereo(out.data() + offset * 2, chunk);
        offset += chunk;
    }
    return out;
}

class SpySfizzAdapter final : public dsp::ISfizzAdapter {
public:
    enum class Op {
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

    struct Call {
        Op op;
        int a1 = 0;
        int a2 = 0;
        int a3 = 0;
        std::thread::id tid{};
    };

    bool loadFile(const std::string& pathUtf8) override {
        record(Op::LoadFile);
        return !pathUtf8.empty();
    }

    void setSampleRate(float sr) override {
        record(Op::SetSampleRate, static_cast<int>(sr));
        sampleRate_ = sr;
    }

    void setSamplesPerBlock(int maxFrames) override {
        record(Op::SetSamplesPerBlock, maxFrames);
    }

    void setNumVoices(int numVoices) override {
        record(Op::SetNumVoices, numVoices);
    }

    void sendNoteOn(int delay, int note, int midiVelocity) override {
        record(Op::SendNoteOn, delay, note, midiVelocity);
        if (note >= 0 && note < 128) {
            if (midiVelocity > 0) {
                active_[static_cast<size_t>(note)] = true;
                vel_[static_cast<size_t>(note)] = static_cast<float>(midiVelocity) / 127.0f;
            } else {
                active_[static_cast<size_t>(note)] = false;
            }
        }
    }

    void sendNoteOff(int delay, int note, int midiVelocity) override {
        record(Op::SendNoteOff, delay, note, midiVelocity);
        if (note >= 0 && note < 128) {
            active_[static_cast<size_t>(note)] = false;
        }
    }

    void sendCc(int delay, int cc, int value) override {
        record(Op::SendCc, delay, cc, value);
        if (cc == 123) {
            active_.fill(false);
        }
    }

    void allSoundOff() override {
        record(Op::AllSoundOff);
        active_.fill(false);
    }

    void setFreewheeling(bool enable) override {
        record(Op::SetFreewheeling, enable ? 1 : 0);
    }

    int numActiveVoices() const override {
        record(Op::NumActiveVoices);
        int count = 0;
        for (bool on : active_) {
            if (on) {
                ++count;
            }
        }
        return count;
    }

    void renderBlock(float* leftOut, float* rightOut, int numFrames) override {
        record(Op::RenderBlock, numFrames);
        if (!leftOut || !rightOut || numFrames <= 0) {
            return;
        }
        for (int i = 0; i < numFrames; ++i) {
            float s = 0.0f;
            for (int n = 0; n < 128; ++n) {
                if (active_[static_cast<size_t>(n)]) {
                    const float freq = dsp::midiToFreqHz(n);
                    const double t = static_cast<double>(phaseSample_) / static_cast<double>(sampleRate_);
                    constexpr double kTwoPi = 6.28318530717958647692;
                    s += 0.22f * vel_[static_cast<size_t>(n)] *
                         static_cast<float>(std::sin(kTwoPi * freq * t));
                }
            }
            leftOut[i] = s;
            rightOut[i] = s;
            ++phaseSample_;
        }
    }

    void clearLog() {
        std::lock_guard<std::mutex> lock(mutex_);
        log_.clear();
    }

    std::vector<Call> snapshotLog() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return log_;
    }

private:
    void record(Op op, int a1 = 0, int a2 = 0, int a3 = 0) const {
        std::lock_guard<std::mutex> lock(mutex_);
        log_.push_back(Call{op, a1, a2, a3, std::this_thread::get_id()});
    }

    float sampleRate_ = 48000.0f;
    std::array<bool, 128> active_{};
    std::array<float, 128> vel_{};
    uint64_t phaseSample_ = 0;
    mutable std::mutex mutex_;
    mutable std::vector<Call> log_;
};

// -----------------------------------------------------------------------------
// R1 & R4: Real Salamander .sfz loading, acoustic playback, and Freeverb 15-20% wet
// -----------------------------------------------------------------------------
void testR1AndR4SalamanderAndFreeverb() {
    app::AppController ctrl(true);
    ctrl.resize(1160.0f, 720.0f);

    CHECK(ctrl.isInstrumentLoaded());
    CHECK(ctrl.instrumentStatusText().find("Salamander") != std::string::npos);
    if (!ctrl.isInstrumentLoaded()) {
        std::fprintf(stderr, "[ACCEPTANCE FAIL] Salamander .sfz failed to load: %s\n",
                     ctrl.instrumentStatusText().c_str());
        return;
    }

    ctrl.pianoEngine().setFreewheeling(true);

    // 1. Single note A3 (MIDI 57, key 'N')
    CHECK(ctrl.handleKeyDown('N', false));
    CHECK(ctrl.activeNotes() == (std::vector<int>{57}));
    CHECK(ctrl.chordAnalysis().displayName == "A");

    const auto singleStereo = renderStereoBlocks(ctrl, 9600);
    for (float s : singleStereo) {
        CHECK(std::isfinite(s) && s > -1.0f && s < 1.0f);
    }
    CHECK(ctrl.pianoEngine().activeVoiceCount() >= 1);
    const float singleRms = computeRms(singleStereo);
    CHECK(singleRms > 0.005f);

    // 2. Add C#4 ('2'=61) and E4 ('E'=64) -> A major triad
    CHECK(ctrl.handleKeyDown('2', false));
    CHECK(ctrl.handleKeyDown('E', false));
    CHECK(ctrl.activeNotes() == (std::vector<int>{57, 61, 64}));
    CHECK(ctrl.chordAnalysis().displayName == "A");
    CHECK(ctrl.chordAnalysis().quality == "Major");

    const auto triadStereo = renderStereoBlocks(ctrl, 9600);
    for (float s : triadStereo) {
        CHECK(std::isfinite(s) && s > -1.0f && s < 1.0f);
    }
    CHECK(ctrl.pianoEngine().activeVoiceCount() >= 3);
    CHECK(computeRms(triadStereo) > 0.008f);

    ctrl.panic();
    const auto silenced = renderStereoBlocks(ctrl, 256);
    CHECK(ctrl.pianoEngine().activeVoiceCount() == 0);
    CHECK(computeRms(silenced) == 0.0f);

    // 3. Polyphonic Cmaj9 chord via keyboard (C3+G3+D4+E4+B4)
    CHECK(ctrl.handleKeyDown('Z', false));
    CHECK(ctrl.handleKeyDown('B', false));
    CHECK(ctrl.handleKeyDown('W', false));
    CHECK(ctrl.handleKeyDown('E', false));
    CHECK(ctrl.handleKeyDown('U', false));
    CHECK(ctrl.chordAnalysis().displayName == "Cmaj9");

    const auto cmaj9Stereo = renderStereoBlocks(ctrl, 12000);
    for (float s : cmaj9Stereo) {
        CHECK(std::isfinite(s) && s > -1.0f && s < 1.0f);
    }
    CHECK(ctrl.pianoEngine().activeVoiceCount() >= 5);
    CHECK(computeRms(cmaj9Stereo) > 0.01f);

    ctrl.panic();
    (void)renderStereoBlocks(ctrl, 256);
    CHECK(ctrl.pianoEngine().activeVoiceCount() == 0);

    // 4. R4: Default 15-20% wet Freeverb room reflections on Salamander output
    const dsp::PianoParams defaults = ctrl.pianoParams();
    CHECK(defaults.reverbWet >= dsp::Freeverb::kMinRecommendedWet);
    CHECK(defaults.reverbWet <= dsp::Freeverb::kMaxRecommendedWet);
    CHECK(std::abs(defaults.reverbWet - dsp::Freeverb::kDefaultWetMix) < 1e-5f);

    auto renderStaccatoC6Tail = [&](float reverbWet) {
        dsp::PianoParams p = ctrl.pianoParams();
        p.masterGain = 0.80f;
        p.reverbWet = reverbWet;
        ctrl.setPianoParams(p);

        CHECK(ctrl.pianoEngine().noteOn(84, 0.90f));
        const auto attack = renderStereoBlocks(ctrl, 1024);
        CHECK(computeRms(attack) > 0.003f);
        CHECK(ctrl.pianoEngine().noteOff(84));
        (void)renderStereoBlocks(ctrl, 16384); // settle release
        return renderStereoBlocks(ctrl, 24000); // 0.5 s tail
    };

    const auto dryTail = renderStaccatoC6Tail(0.0f);
    ctrl.panic();
    (void)renderStereoBlocks(ctrl, 256);

    const auto wetTail = renderStaccatoC6Tail(defaults.reverbWet);
    ctrl.panic();
    (void)renderStereoBlocks(ctrl, 256);

    double diffSq = 0.0;
    for (size_t i = 0; i + 1 < wetTail.size(); i += 2) {
        const double d = static_cast<double>(wetTail[i]) - static_cast<double>(wetTail[i + 1]);
        diffSq += d * d;
    }
    const float stereoDiffRms = static_cast<float>(std::sqrt(diffSq / static_cast<double>(wetTail.size() / 2)));
    CHECK(stereoDiffRms > 1e-4f);
    CHECK(computeRms(wetTail) > computeRms(dryTail));
}

// -----------------------------------------------------------------------------
// R2: Lock-free SPSC event queue isolation between UI and audio threads
// -----------------------------------------------------------------------------
void testR2LockFreeSpscIsolation() {
    auto spyPtr = std::make_unique<SpySfizzAdapter>();
    SpySfizzAdapter* spy = spyPtr.get();
    app::AppController ctrl(std::move(spyPtr));
    ctrl.resize(1160.0f, 720.0f);

    // Clear ctor initialization records
    spy->clearLog();

    // UI thread keyboard + mouse interactions MUST NOT invoke any ISfizzAdapter method directly
    CHECK(ctrl.handleKeyDown('Z', false)); // C3 (48)
    CHECK(ctrl.handleKeyDown('C', false)); // E3 (52)
    CHECK(ctrl.handleKeyDown('B', false)); // G3 (55)
    CHECK(ctrl.handleKeyUp('B'));          // release G3 (55)

    const auto c4Rect = ctrl.pianoLayout().keyRectForMidi(60);
    CHECK(c4Rect.has_value());
    const float cx = 0.5f * (c4Rect->left + c4Rect->right);
    const float cy = c4Rect->bottom - 16.0f;
    ctrl.handleMouseDown(cx, cy);
    ctrl.handleMouseUp(cx, cy);

    CHECK(spy->snapshotLog().empty());
    CHECK(ctrl.pianoEngine().pendingEventCount() == 6);
    // Reading activeVoiceCount() on UI thread never calls adapter->numActiveVoices()
    CHECK(ctrl.pianoEngine().activeVoiceCount() == 0);
    CHECK(spy->snapshotLog().empty());

    // Audio thread callback drains all queued events at start BEFORE renderBlock
    std::thread::id audioTid{};
    std::thread audioThread([&]() {
        audioTid = std::this_thread::get_id();
        std::vector<float> buf(512 * 2, 0.0f);
        ctrl.pianoEngine().renderStereo(buf.data(), 512);
        CHECK(computeRms(buf) > 0.01f);
    });
    audioThread.join();

    CHECK(ctrl.pianoEngine().pendingEventCount() == 0);
    CHECK(ctrl.pianoEngine().activeVoiceCount() == 2); // C3 (48) and E3 (52) remain held

    const auto log = spy->snapshotLog();
    CHECK(log.size() >= 8); // 6 events + RenderBlock + NumActiveVoices
    bool seenRender = false;
    int eventOpsBeforeRender = 0;
    for (const auto& c : log) {
        CHECK(c.tid == audioTid);
        if (c.op == SpySfizzAdapter::Op::RenderBlock) {
            seenRender = true;
        } else if (c.op == SpySfizzAdapter::Op::SendNoteOn ||
                   c.op == SpySfizzAdapter::Op::SendNoteOff) {
            CHECK(!seenRender);
            ++eventOpsBeforeRender;
        }
    }
    CHECK(seenRender);
    CHECK(eventOpsBeforeRender == 6);

    const size_t logCountBeforePanic = log.size();
    ctrl.panic();
    CHECK(ctrl.pianoEngine().pendingEventCount() >= 1);
    CHECK(spy->snapshotLog().size() == logCountBeforePanic);
    (void)renderStereoBlocks(ctrl, 256);
    CHECK(ctrl.pianoEngine().pendingEventCount() == 0);
    CHECK(ctrl.pianoEngine().activeVoiceCount() == 0);
}

// -----------------------------------------------------------------------------
// R3: Low-latency audio buffer configuration (256 or 512 frames, never 2048+)
// -----------------------------------------------------------------------------
void testR3LowLatencyAudioBuffers() {
    CHECK(audio::AudioBackend::kDefaultBufferFrames == 256u);
    CHECK(audio::sanitizeBufferFrames(128u) == 256u);
    CHECK(audio::sanitizeBufferFrames(256u) == 256u);
    CHECK(audio::sanitizeBufferFrames(512u) == 512u);
    CHECK(audio::sanitizeBufferFrames(2048u) == 512u);

    auto silenceCb = [](float* out, size_t frames) {
        std::fill_n(out, frames * 2, 0.0f);
    };

    // 1. WasapiAudioBackend checks
    {
        audio::WasapiAudioBackend wasapi;
        const bool started = wasapi.start(silenceCb, 48000, 256);
        CHECK(wasapi.requestedBufferFrames() == 256u);
        if (started) {
            CHECK(wasapi.isRunning());
            CHECK(wasapi.bufferFrames() > 0u);
            CHECK(wasapi.bufferFrames() < 2048u);
            wasapi.stop();
        }
        CHECK(!wasapi.isRunning());
    }

    // 2. WaveOutAudioBackend checks at 256 and 512 frames
    for (uint32_t req : {256u, 512u}) {
        audio::WaveOutAudioBackend waveOut;
        const bool started = waveOut.start(silenceCb, 48000, req);
        CHECK(waveOut.requestedBufferFrames() == req);
        if (started) {
            CHECK(waveOut.isRunning());
            CHECK(waveOut.bufferFrames() == req);
            waveOut.stop();
        }
        CHECK(!waveOut.isRunning());
    }

    // 3. AppController audio lifecycle & status text check (using SpySfizzAdapter for speed)
    {
        app::AppController ctrl(std::make_unique<SpySfizzAdapter>());
        const bool started = ctrl.startAudio();
        const std::string status = ctrl.audioStatusText();
        CHECK(!status.empty());
        if (started) {
            const uint32_t req = ctrl.requestedAudioBufferFrames();
            const uint32_t actual = ctrl.audioBufferFrames();
            CHECK(req == 256u || req == 512u);
            CHECK(actual > 0u && actual < 2048u);
            CHECK(status.find("Audio:") != std::string::npos);
            CHECK(status.find("f)") != std::string::npos);
        } else {
            CHECK(status.find("Silent") != std::string::npos);
        }
        ctrl.stopAudio();
        CHECK(ctrl.audioStatusText() == "Silent Mode (No Audio Device)");
    }
}

// -----------------------------------------------------------------------------
// Regression: Win32 MainWindow, mouse/keyboard arbitration, & stuck-note safety
// -----------------------------------------------------------------------------
void testWin32MainWindowInteractionAndNoStuckNotes() {
    using CP = gui::ControlPanelLayout;
    app::AppController ctrl(std::make_unique<SpySfizzAdapter>());
    gui::MainWindow win(ctrl, false);

    CHECK(win.create(L"\x0406Synthesia Acceptance", 1160, 720, false));
    CHECK(win.hwnd() != nullptr);

    RECT client{};
    GetClientRect(win.hwnd(), &client);
    SendMessageW(
        win.hwnd(),
        WM_SIZE,
        SIZE_RESTORED,
        MAKELPARAM(client.right - client.left, client.bottom - client.top));
    CHECK(win.renderOnce());

    // Keyboard C3 + E3 + G3 ('Z', 'C', 'B')
    SendMessageW(win.hwnd(), WM_KEYDOWN, 'Z', 1);
    SendMessageW(win.hwnd(), WM_KEYDOWN, 'C', 1);
    SendMessageW(win.hwnd(), WM_KEYDOWN, 'B', 1);
    CHECK(ctrl.activeNotes() == (std::vector<int>{48, 52, 55}));
    CHECK(ctrl.chordAnalysis().displayName == "C");

    // Key repeat on 'Z' (bit 30 set) must not leak voices
    SendMessageW(win.hwnd(), WM_KEYDOWN, 'Z', (1LL << 30) | 1);
    (void)renderStereoBlocks(ctrl, 512);
    CHECK(ctrl.pianoEngine().activeVoiceCount() == 3);

    // Click black key Bb3 (MIDI 58) -> C7
    const auto bb3Rect = ctrl.pianoLayout().keyRectForMidi(58);
    CHECK(bb3Rect.has_value() && bb3Rect->isBlack);
    const POINT bbPt = win.dipToClientPixels(
        0.5f * (bb3Rect->left + bb3Rect->right),
        0.5f * (bb3Rect->top + bb3Rect->bottom));
    SendMessageW(win.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(bbPt.x, bbPt.y));
    CHECK(ctrl.activeNotes() == (std::vector<int>{48, 52, 55, 58}));
    CHECK(ctrl.chordAnalysis().displayName == "C7");
    CHECK(computeRms(renderStereoBlocks(ctrl, 1024)) > 0.01f);
    CHECK(ctrl.pianoEngine().activeVoiceCount() == 4);

    // Glissando drag from Bb3 (58) to B3 (59) -> Cmaj7
    const auto b3Rect = ctrl.pianoLayout().keyRectForMidi(59);
    CHECK(b3Rect.has_value() && !b3Rect->isBlack);
    const POINT b3Pt = win.dipToClientPixels(
        0.5f * (b3Rect->left + b3Rect->right),
        b3Rect->bottom - 18.0f);
    SendMessageW(win.hwnd(), WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(b3Pt.x, b3Pt.y));
    CHECK(ctrl.activeNotes() == (std::vector<int>{48, 52, 55, 59}));
    CHECK(ctrl.chordAnalysis().displayName == "Cmaj7");

    // Drag off piano onto MasterGain slider: must NOT move slider while in PianoKey drag mode
    const float gainBeforeDrag = ctrl.pianoParams().masterGain;
    const auto gainTrack = ctrl.controlPanelLayout().sliderTrackRect(CP::SliderId::MasterGain);
    const POINT gainPt = win.dipToClientPixels(
        gainTrack.left + 8.0f,
        0.5f * (gainTrack.top + gainTrack.bottom));
    SendMessageW(win.hwnd(), WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(gainPt.x, gainPt.y));
    CHECK(std::fabs(ctrl.pianoParams().masterGain - gainBeforeDrag) < 1e-4f);

    // Release mouse -> back to C triad
    SendMessageW(win.hwnd(), WM_LBUTTONUP, 0, MAKELPARAM(gainPt.x, gainPt.y));
    CHECK(ctrl.activeNotes() == (std::vector<int>{48, 52, 55}));
    CHECK(ctrl.chordAnalysis().displayName == "C");

    // Simultaneous keyboard + mouse overlap on C4 (MIDI 60): 'Q' + click C4
    const auto c4Rect = ctrl.pianoLayout().keyRectForMidi(60);
    CHECK(c4Rect.has_value());
    const POINT c4Pt = win.dipToClientPixels(
        0.5f * (c4Rect->left + c4Rect->right),
        c4Rect->bottom - 18.0f);
    SendMessageW(win.hwnd(), WM_KEYDOWN, 'Q', 1);
    SendMessageW(win.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(c4Pt.x, c4Pt.y));
    CHECK(ctrl.activeNotes() == (std::vector<int>{48, 52, 55, 60}));
    SendMessageW(win.hwnd(), WM_LBUTTONUP, 0, MAKELPARAM(c4Pt.x, c4Pt.y));
    CHECK(ctrl.activeNotes() == (std::vector<int>{48, 52, 55, 60})); // 'Q' still held
    SendMessageW(win.hwnd(), WM_KEYUP, 'Q', 1);
    CHECK(ctrl.activeNotes() == (std::vector<int>{48, 52, 55}));

    // Octave shift while holding 'Z' (48): clicking OctaveUp moves baseOctave to 4, releasing 'Z' releases 48
    const auto octUpRect = ctrl.controlPanelLayout().buttonRect(CP::ButtonId::OctaveUp);
    const POINT octUpPt = win.dipToClientPixels(
        0.5f * (octUpRect.left + octUpRect.right),
        0.5f * (octUpRect.top + octUpRect.bottom));
    SendMessageW(win.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(octUpPt.x, octUpPt.y));
    SendMessageW(win.hwnd(), WM_LBUTTONUP, 0, MAKELPARAM(octUpPt.x, octUpPt.y));
    CHECK(ctrl.baseOctave() == 4);
    SendMessageW(win.hwnd(), WM_KEYUP, 'Z', 1);
    CHECK(ctrl.activeNotes() == (std::vector<int>{52, 55}));

    // Alt-modified WM_SYSKEYDOWN must not trigger musical notes
    SendMessageW(win.hwnd(), WM_SYSKEYDOWN, 'Z', (1LL << 29) | 1);
    CHECK(ctrl.activeNotes() == (std::vector<int>{52, 55}));

    // Focus loss clears all remaining held notes
    SendMessageW(win.hwnd(), WM_CAPTURECHANGED, 0, 0);
    SendMessageW(win.hwnd(), WM_KILLFOCUS, 0, 0);
    CHECK(ctrl.activeNotes().empty());
    CHECK(!ctrl.chordAnalysis().hasChord);
    CHECK(ctrl.chordAnalysis().displayName == "No Chord");

    // Panic button test
    SendMessageW(win.hwnd(), WM_KEYDOWN, 'Z', 1);
    SendMessageW(win.hwnd(), WM_KEYDOWN, 'C', 1);
    (void)renderStereoBlocks(ctrl, 256);
    CHECK(ctrl.pianoEngine().activeVoiceCount() == 2);

    const auto panicRect = ctrl.controlPanelLayout().buttonRect(CP::ButtonId::Panic);
    const POINT panicPt = win.dipToClientPixels(
        0.5f * (panicRect.left + panicRect.right),
        0.5f * (panicRect.top + panicRect.bottom));
    SendMessageW(win.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(panicPt.x, panicPt.y));
    SendMessageW(win.hwnd(), WM_LBUTTONUP, 0, MAKELPARAM(panicPt.x, panicPt.y));
    CHECK(ctrl.activeNotes().empty());
    CHECK(!ctrl.chordAnalysis().hasChord);
    CHECK(computeRms(renderStereoBlocks(ctrl, 512)) == 0.0f);
    CHECK(ctrl.pianoEngine().activeVoiceCount() == 0);

    win.destroy();
    CHECK(win.hwnd() == nullptr);
}

// -----------------------------------------------------------------------------
// Regression: Extended Chord Recognition Matrix & Incremental Progression
// -----------------------------------------------------------------------------
void expectChord(const std::vector<int>& notes,
                 const std::string& expectedDisplay,
                 bool expectedIsInversion,
                 bool expectedIsSlash,
                 const std::string& expectedInversionText) {
    const auto a = chord::ChordRecognizer::analyzeNotes(notes);
    CHECK_MSG(a.hasChord, expectedDisplay.c_str());
    CHECK_MSG(a.displayName == expectedDisplay,
              ("expected " + expectedDisplay + ", got " + a.displayName).c_str());
    CHECK_MSG(a.isInversion == expectedIsInversion, expectedDisplay.c_str());
    CHECK_MSG(a.isSlashChord == expectedIsSlash, expectedDisplay.c_str());
    if (!expectedInversionText.empty()) {
        CHECK_MSG(a.inversionText == expectedInversionText,
                  ("expected inv " + expectedInversionText + ", got " + a.inversionText).c_str());
    }
}

void testExtendedChordRecognitionMatrix() {
    {
        const auto empty = chord::ChordRecognizer::analyzeNotes({});
        CHECK(!empty.hasChord && empty.displayName == "No Chord");
        const auto oct = chord::ChordRecognizer::analyzeNotes({36, 48, 60, 72});
        CHECK(oct.hasChord && oct.isSingleNote && oct.displayName == "C");
    }

    expectChord({48, 55}, "C5", false, false, "Root Position");
    expectChord({60, 64, 67}, "C", false, false, "Root Position");
    expectChord({60, 63, 67}, "Cm", false, false, "Root Position");
    expectChord({60, 63, 66}, "Cdim", false, false, "Root Position");
    expectChord({60, 64, 68}, "Caug", false, false, "Root Position");
    expectChord({60, 62, 67}, "Csus2", false, false, "Root Position");
    expectChord({60, 65, 67}, "Csus4", false, false, "Root Position");
    expectChord({58, 62, 65}, "Bb", false, false, "Root Position");
    expectChord({54, 57, 61}, "F#m", false, false, "Root Position");

    expectChord({60, 64, 67, 69}, "C6", false, false, "Root Position");
    expectChord({57, 60, 64, 66}, "Am6", false, false, "Root Position");
    expectChord({60, 64, 67, 69, 74}, "C6/9", false, false, "Root Position");
    expectChord({55, 59, 62, 65}, "G7", false, false, "Root Position");
    expectChord({60, 64, 67, 71}, "Cmaj7", false, false, "Root Position");
    expectChord({62, 65, 69, 72}, "Dm7", false, false, "Root Position");
    expectChord({60, 63, 67, 71}, "Cm(maj7)", false, false, "Root Position");
    expectChord({59, 62, 65, 68}, "Bdim7", false, false, "Root Position");
    expectChord({54, 57, 60, 64}, "F#m7b5", false, false, "Root Position");
    expectChord({60, 64, 68, 70}, "Caug7", false, false, "Root Position");
    expectChord({60, 64, 68, 71}, "Cmaj7#5", false, false, "Root Position");
    expectChord({55, 60, 62, 65}, "G7sus4", false, false, "Root Position");
    expectChord({60, 62, 67, 70}, "C7sus2", false, false, "Root Position");

    expectChord({60, 64, 67, 74}, "Cadd9", false, false, "Root Position");
    expectChord({60, 63, 67, 74}, "Cm(add9)", false, false, "Root Position");
    expectChord({60, 64, 65, 67}, "Cadd11", false, false, "Root Position");

    expectChord({60, 64, 67, 70, 74}, "C9", false, false, "Root Position");
    expectChord({60, 64, 70, 74}, "C9", false, false, "Root Position");
    expectChord({60, 64, 67, 71, 74}, "Cmaj9", false, false, "Root Position");
    expectChord({60, 63, 70, 74}, "Cm9", false, false, "Root Position");
    expectChord({55, 60, 62, 65, 69}, "G9sus4", false, false, "Root Position");

    expectChord({55, 59, 65, 68}, "G7b9", false, false, "Root Position");
    expectChord({55, 59, 65, 70}, "G7#9", false, false, "Root Position");
    expectChord({55, 59, 62, 65, 73}, "G7#11", false, false, "Root Position");
    expectChord({55, 59, 62, 65, 75}, "G7b13", false, false, "Root Position");
    expectChord({55, 59, 65, 68, 75}, "G7alt", false, false, "Root Position");

    expectChord({48, 52, 58, 65}, "C11", false, false, "Root Position");
    expectChord({50, 53, 57, 60, 64, 67}, "Dm11", false, false, "Root Position");
    expectChord({48, 52, 59, 65}, "Cmaj11", false, false, "Root Position");
    expectChord({48, 52, 55, 59, 66}, "Cmaj7#11", false, false, "Root Position");

    expectChord({55, 59, 65, 76}, "G13", false, false, "Root Position");
    expectChord({48, 52, 59, 69}, "Cmaj13", false, false, "Root Position");
    expectChord({50, 53, 60, 71}, "Dm13", false, false, "Root Position");
    expectChord({55, 60, 65, 76}, "G13sus4", false, false, "Root Position");

    expectChord({52, 55, 60}, "C/E", true, true, "1st Inversion");
    expectChord({55, 60, 64}, "C/G", true, true, "2nd Inversion");
    expectChord({58, 60, 64, 67}, "C7/Bb", true, true, "3rd Inversion");
    expectChord({59, 60, 64}, "Cmaj7/B", true, true, "3rd Inversion");
    expectChord({53, 60, 64, 67}, "C/F", false, true, "Slash Bass");
    expectChord({54, 60, 64, 67}, "C/F#", false, true, "Slash Bass");
    expectChord({55, 62, 66, 69}, "D/G", false, true, "Slash Bass");

    // Incremental AppController progression using fast SpySfizzAdapter
    app::AppController ctrl(std::make_unique<SpySfizzAdapter>());
    CHECK(ctrl.handleKeyDown('Z', false)); // C3
    CHECK(ctrl.chordAnalysis().displayName == "C");
    CHECK(ctrl.handleKeyDown('C', false)); // E3
    CHECK(ctrl.chordAnalysis().displayName == "C (no5)");
    CHECK(ctrl.handleKeyDown('B', false)); // G3
    CHECK(ctrl.chordAnalysis().displayName == "C");
    CHECK(ctrl.handleKeyDown('M', false)); // B3
    CHECK(ctrl.chordAnalysis().displayName == "Cmaj7");
    CHECK(ctrl.handleKeyDown('W', false)); // D4
    CHECK(ctrl.chordAnalysis().displayName == "Cmaj9");

    CHECK(ctrl.handleKeyUp('W'));
    CHECK(ctrl.chordAnalysis().displayName == "Cmaj7");
    CHECK(ctrl.handleKeyUp('M'));
    CHECK(ctrl.chordAnalysis().displayName == "C");
    CHECK(ctrl.handleKeyUp('Z'));
    CHECK(ctrl.chordAnalysis().displayName == "Em (no5)");
    CHECK(ctrl.handleKeyUp('C'));
    CHECK(ctrl.chordAnalysis().displayName == "G");
    CHECK(ctrl.handleKeyUp('B'));
    CHECK(!ctrl.chordAnalysis().hasChord);
    CHECK(ctrl.chordAnalysis().displayName == "No Chord");
}

// -----------------------------------------------------------------------------
// R1 Acceptance: Loudness Calibration & Headroom (Salamander + LoudnessMeter)
// -----------------------------------------------------------------------------
void testR1LoudnessCalibrationAndHeadroom() {
    const float nanVal = std::numeric_limits<float>::quiet_NaN();
    CHECK(dsp::PianoEngine::kMasterMakeupGain == 3.0f);
    CHECK(dsp::PianoEngine::effectiveMasterGain(0.0f) == 0.0f);
    CHECK(std::abs(dsp::PianoEngine::effectiveMasterGain(0.5f) - 1.5f) < 1e-6f);
    CHECK(std::abs(dsp::PianoEngine::effectiveMasterGain(1.0f) - 3.0f) < 1e-6f);
    CHECK(dsp::PianoEngine::effectiveMasterGain(nanVal) == 0.0f);

    app::AppController ctrl(true);
    ctrl.resize(1160.0f, 720.0f);
    CHECK(ctrl.isInstrumentLoaded());
    if (!ctrl.isInstrumentLoaded()) {
        return;
    }
    ctrl.pianoEngine().setFreewheeling(true);

    struct LevelStats {
        float rms = 0.0f;
        float peak = 0.0f;
        double lufs = -120.0;
    };

    auto computePeak = [](const std::vector<float>& buf) {
        float peak = 0.0f;
        for (float s : buf) {
            const float a = std::abs(s);
            if (a > peak) {
                peak = a;
            }
        }
        return peak;
    };

    auto renderOneSecond = [&](const std::vector<int>& notes, float velocity, float masterGain) {
        ctrl.panic();
        (void)renderStereoBlocks(ctrl, 256);

        dsp::PianoParams p = ctrl.pianoParams();
        p.masterGain = masterGain;
        p.reverbWet = dsp::Freeverb::kDefaultWetMix;
        ctrl.setPianoParams(p);

        for (int note : notes) {
            CHECK(ctrl.pianoEngine().noteOn(note, velocity));
        }

        const auto buf = renderStereoBlocks(ctrl, 48000); // 1.0 s at 48 kHz
        for (float s : buf) {
            CHECK(std::isfinite(s) && s > -1.0f && s < 1.0f);
        }

        LevelStats stats{};
        stats.rms = computeRms(buf);
        stats.peak = computePeak(buf);
        stats.lufs = dsp::LoudnessMeter::measureLufs(buf.data(), buf.size(), 48000.0);

        ctrl.panic();
        (void)renderStereoBlocks(ctrl, 256);
        return stats;
    };

    // Single note C4 (MIDI 60, vel=0.85f): previous 100% baseline = 0.03225 RMS / -29.59 LUFS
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

    // Cmaj7 chord (48, 52, 55, 59, vel=0.85f): previous 100% baseline = 0.04355 RMS / -26.35 LUFS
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

    // Velocity dynamics preserved at default 0.80f
    const LevelStats softC4 = renderOneSecond({60}, 0.25f, 0.80f);
    const LevelStats loudC4 = renderOneSecond({60}, 0.95f, 0.80f);
    CHECK(softC4.rms > 1e-4f);
    CHECK(loudC4.rms > softC4.rms * 1.5f);
}

// -----------------------------------------------------------------------------
// R2 Acceptance: Windows System Volume & Volume Mixer Responsiveness
// -----------------------------------------------------------------------------
struct ScopedComInit {
    HRESULT hr = E_FAIL;
    bool shouldUninit = false;
    ScopedComInit() {
        hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        shouldUninit = (hr == S_OK || hr == S_FALSE);
    }
    ~ScopedComInit() {
        if (shouldUninit) {
            CoUninitialize();
        }
    }
    bool usable() const {
        return SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE;
    }
};

template <typename T>
void releaseComPtr(T*& ptr) {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

bool hasWindowsRenderEndpoint() {
    IMMDeviceEnumerator* enumerator = nullptr;
    HRESULT hr = CoCreateInstance(
        __uuidof(MMDeviceEnumerator),
        nullptr,
        CLSCTX_ALL,
        __uuidof(IMMDeviceEnumerator),
        reinterpret_cast<void**>(&enumerator));
    if (FAILED(hr) || !enumerator) {
        return false;
    }

    IMMDevice* device = nullptr;
    hr = enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &device);
    if (FAILED(hr) || !device) {
        releaseComPtr(device);
        hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
    }
    const bool exists = SUCCEEDED(hr) && device != nullptr;
    releaseComPtr(device);
    releaseComPtr(enumerator);
    return exists;
}

enum class LoopbackFormat {
    Unsupported,
    Float32,
    Pcm16,
    Pcm24Packed,
    Pcm24In32,
    Pcm32
};

LoopbackFormat detectLoopbackFormat(const WAVEFORMATEX* wfx) {
    if (!wfx) {
        return LoopbackFormat::Unsupported;
    }
    if (wfx->wFormatTag == WAVE_FORMAT_IEEE_FLOAT && wfx->wBitsPerSample == 32) {
        return LoopbackFormat::Float32;
    }
    if (wfx->wFormatTag == WAVE_FORMAT_PCM) {
        if (wfx->wBitsPerSample == 16) return LoopbackFormat::Pcm16;
        if (wfx->wBitsPerSample == 24) return LoopbackFormat::Pcm24Packed;
        if (wfx->wBitsPerSample == 32) return LoopbackFormat::Pcm32;
    }
    if (wfx->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
        wfx->cbSize >= (sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX))) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wfx);
        if (IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT) && wfx->wBitsPerSample == 32) {
            return LoopbackFormat::Float32;
        }
        if (IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_PCM)) {
            if (wfx->wBitsPerSample == 16) return LoopbackFormat::Pcm16;
            if (wfx->wBitsPerSample == 24) return LoopbackFormat::Pcm24Packed;
            if (wfx->wBitsPerSample == 32) {
                return (ext->Samples.wValidBitsPerSample == 24) ? LoopbackFormat::Pcm24In32 : LoopbackFormat::Pcm32;
            }
        }
    }
    return LoopbackFormat::Unsupported;
}

struct LoopbackStats {
    float peak = 0.0f;
    float rms = 0.0f;
    size_t totalFrames = 0;
};

LoopbackStats captureLoopbackWindow(IAudioCaptureClient* captureClient,
                                    const WAVEFORMATEX* wfx,
                                    LoopbackFormat fmt,
                                    DWORD settleMs,
                                    DWORD measureMs) {
    auto drainPackets = [&](bool accumulate, double& sumSq, float& peak, size_t& totalSamples, size_t& totalFrames) {
        UINT32 packetFrames = 0;
        while (SUCCEEDED(captureClient->GetNextPacketSize(&packetFrames)) && packetFrames > 0) {
            BYTE* data = nullptr;
            UINT32 numFrames = 0;
            DWORD flags = 0;
            const HRESULT hr = captureClient->GetBuffer(&data, &numFrames, &flags, nullptr, nullptr);
            if (FAILED(hr)) {
                break;
            }
            if (accumulate && numFrames > 0) {
                const UINT16 chCount = std::max<UINT16>(1u, wfx->nChannels);
                const size_t nSamples = static_cast<size_t>(numFrames) * chCount;
                totalFrames += numFrames;
                totalSamples += nSamples;
                if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || data == nullptr) {
                    // Silent packet contributes 0.0f samples
                } else {
                    for (size_t i = 0; i < nSamples; ++i) {
                        float sample = 0.0f;
                        switch (fmt) {
                        case LoopbackFormat::Float32:
                            sample = reinterpret_cast<const float*>(data)[i];
                            break;
                        case LoopbackFormat::Pcm16:
                            sample = static_cast<float>(reinterpret_cast<const int16_t*>(data)[i]) / 32768.0f;
                            break;
                        case LoopbackFormat::Pcm24Packed: {
                            const BYTE* p = data + i * 3;
                            int32_t v = static_cast<int32_t>(p[0]) |
                                        (static_cast<int32_t>(p[1]) << 8) |
                                        (static_cast<int32_t>(p[2]) << 16);
                            if (v & 0x00800000) {
                                v |= static_cast<int32_t>(0xFF000000u);
                            }
                            sample = static_cast<float>(v) / 8388608.0f;
                            break;
                        }
                        case LoopbackFormat::Pcm24In32: {
                            const int32_t v = reinterpret_cast<const int32_t*>(data)[i] >> 8;
                            sample = static_cast<float>(v) / 8388608.0f;
                            break;
                        }
                        case LoopbackFormat::Pcm32:
                            sample = static_cast<float>(static_cast<double>(reinterpret_cast<const int32_t*>(data)[i]) / 2147483648.0);
                            break;
                        case LoopbackFormat::Unsupported:
                            break;
                        }
                        if (std::isfinite(sample)) {
                            const float a = std::abs(sample);
                            if (a > peak) {
                                peak = a;
                            }
                            sumSq += static_cast<double>(sample) * static_cast<double>(sample);
                        }
                    }
                }
            }
            captureClient->ReleaseBuffer(numFrames);
        }
    };

    double dummySum = 0.0;
    float dummyPeak = 0.0f;
    size_t dummySamples = 0;
    size_t dummyFrames = 0;
    const ULONGLONG settleStart = GetTickCount64();
    while (GetTickCount64() - settleStart < settleMs) {
        drainPackets(false, dummySum, dummyPeak, dummySamples, dummyFrames);
        Sleep(10);
    }
    drainPackets(false, dummySum, dummyPeak, dummySamples, dummyFrames);

    double sumSq = 0.0;
    float peak = 0.0f;
    size_t totalSamples = 0;
    size_t totalFrames = 0;
    const ULONGLONG measureStart = GetTickCount64();
    while (GetTickCount64() - measureStart < measureMs) {
        drainPackets(true, sumSq, peak, totalSamples, totalFrames);
        Sleep(10);
    }
    drainPackets(true, sumSq, peak, totalSamples, totalFrames);

    LoopbackStats stats{};
    stats.peak = peak;
    stats.rms = (totalSamples > 0)
        ? static_cast<float>(std::sqrt(sumSq / static_cast<double>(totalSamples)))
        : 0.0f;
    stats.totalFrames = totalFrames;
    return stats;
}

void testR2WindowsSystemVolumeAndMixer() {
    // 1. WaveOutAudioBackend sessionStatus() & setSampleRateChangedCallback()
    {
        audio::WaveOutAudioBackend waveOut;
        waveOut.setSampleRateChangedCallback([](uint32_t) {});
        const audio::AudioSessionStatus st = waveOut.sessionStatus();
        CHECK(st.isSharedMode);
        CHECK(st.usesMultimediaEndpoint);
    }

    ScopedComInit comInit;
    CHECK(comInit.usable());
    const bool hasEndpoint = hasWindowsRenderEndpoint();

    // 2. AppController::startAudio() session invariants & clean stopAudio()
    {
        app::AppController ctrl(std::make_unique<SpySfizzAdapter>());
        const bool started = ctrl.startAudio();
        if (hasEndpoint) {
            CHECK(started);
        }
        if (started) {
            CHECK(ctrl.audioBufferFrames() > 0u && ctrl.audioBufferFrames() < 2048u);
            CHECK(ctrl.audioSampleRate() > 0u);
            CHECK(ctrl.audioStatusText().find("Audio:") != std::string::npos);
        }
        ctrl.stopAudio();
        CHECK(ctrl.audioStatusText() == "Silent Mode (No Audio Device)");
    }

    if (!hasEndpoint) {
        std::printf("[SKIP] No Windows audio render endpoint found; skipping live WASAPI loopback assertions.\n");
        return;
    }

    // 3. Live WasapiAudioBackend session status, mixer persistence, & WASAPI loopback scaling
    audio::WasapiAudioBackend wasapi;
    std::atomic<uint64_t> phaseSample{0};
    auto sineCb = [&](float* out, size_t numFrames) {
        const uint32_t sr = std::max<uint32_t>(8000u, wasapi.sampleRate());
        const double step = (2.0 * 3.14159265358979323846 * 440.0) / static_cast<double>(sr);
        uint64_t idx = phaseSample.load(std::memory_order_relaxed);
        for (size_t i = 0; i < numFrames; ++i) {
            const float s = 0.025f * static_cast<float>(std::sin(step * static_cast<double>(idx++)));
            out[i * 2] = s;
            out[i * 2 + 1] = s;
        }
        phaseSample.store(idx, std::memory_order_relaxed);
    };

    const bool wasapiStarted = wasapi.start(sineCb, 48000, 256);
    CHECK(wasapiStarted);
    if (!wasapiStarted) {
        return;
    }
    CHECK(wasapi.isRunning());

    const audio::AudioSessionStatus initialStatus = wasapi.sessionStatus();
    CHECK(initialStatus.isSharedMode);
    CHECK(initialStatus.usesMultimediaEndpoint);
    CHECK(initialStatus.sessionVolumeAvailable);

    struct SessionVolumeGuard {
        audio::WasapiAudioBackend& backend;
        float volume;
        bool muted;
        ~SessionVolumeGuard() {
            if (backend.isRunning()) {
                (void)backend.setSessionVolumeForTest(volume, muted);
            }
            backend.stop();
        }
    } guard{wasapi, initialStatus.sessionVolume, initialStatus.sessionMuted};

    // Always verify sessionStatus() tracks setSessionVolumeForTest and is never overwritten across active render cycles
    auto verifySessionStatePersists = [&](float targetVol, bool targetMuted) {
        CHECK(wasapi.setSessionVolumeForTest(targetVol, targetMuted));
        const audio::AudioSessionStatus immediate = wasapi.sessionStatus();
        CHECK(immediate.sessionVolumeAvailable);
        CHECK(std::abs(immediate.sessionVolume - targetVol) < 0.02f);
        CHECK(immediate.sessionMuted == targetMuted);

        Sleep(120); // Allow multiple WASAPI render cycles
        const audio::AudioSessionStatus sustained = wasapi.sessionStatus();
        CHECK(std::abs(sustained.sessionVolume - targetVol) < 0.02f);
        CHECK(sustained.sessionMuted == targetMuted);
    };

    // Open WASAPI AUDCLNT_STREAMFLAGS_LOOPBACK capture on eMultimedia if endpoint is audible
    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDevice* device = nullptr;
    IAudioClient* loopClient = nullptr;
    IAudioCaptureClient* captureClient = nullptr;
    WAVEFORMATEX* loopFmt = nullptr;
    bool loopbackReady = false;
    LoopbackFormat fmtKind = LoopbackFormat::Unsupported;

    const bool endpointAudible = initialStatus.usesMultimediaEndpoint &&
                                 initialStatus.endpointVolumeAvailable &&
                                 !initialStatus.endpointMuted &&
                                 initialStatus.endpointVolume > 0.01f;

    if (endpointAudible) {
        if (SUCCEEDED(CoCreateInstance(
                __uuidof(MMDeviceEnumerator),
                nullptr,
                CLSCTX_ALL,
                __uuidof(IMMDeviceEnumerator),
                reinterpret_cast<void**>(&enumerator))) && enumerator) {
            if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &device)) && device) {
                if (SUCCEEDED(device->Activate(
                        __uuidof(IAudioClient),
                        CLSCTX_ALL,
                        nullptr,
                        reinterpret_cast<void**>(&loopClient))) && loopClient) {
                    if (SUCCEEDED(loopClient->GetMixFormat(&loopFmt)) && loopFmt) {
                        fmtKind = detectLoopbackFormat(loopFmt);
                        if (fmtKind != LoopbackFormat::Unsupported) {
                            const HRESULT hrInit = loopClient->Initialize(
                                AUDCLNT_SHAREMODE_SHARED,
                                AUDCLNT_STREAMFLAGS_LOOPBACK,
                                2000000,
                                0,
                                loopFmt,
                                nullptr);
                            if (SUCCEEDED(hrInit)) {
                                if (SUCCEEDED(loopClient->GetService(
                                        __uuidof(IAudioCaptureClient),
                                        reinterpret_cast<void**>(&captureClient))) && captureClient) {
                                    if (SUCCEEDED(loopClient->Start())) {
                                        loopbackReady = true;
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    verifySessionStatePersists(1.0f, false);
    LoopbackStats statsFull{};
    if (loopbackReady) {
        statsFull = captureLoopbackWindow(captureClient, loopFmt, fmtKind, 100, 220);
        CHECK(statsFull.totalFrames > 0);
    }

    verifySessionStatePersists(0.25f, false);
    LoopbackStats statsQuarter{};
    if (loopbackReady) {
        statsQuarter = captureLoopbackWindow(captureClient, loopFmt, fmtKind, 100, 220);
        CHECK(statsQuarter.totalFrames > 0);
    }

    verifySessionStatePersists(0.0f, true);
    LoopbackStats statsMuted{};
    if (loopbackReady) {
        statsMuted = captureLoopbackWindow(captureClient, loopFmt, fmtKind, 100, 220);
        CHECK(statsMuted.totalFrames > 0);
    }

    if (loopbackReady) {
        loopClient->Stop();
        CHECK(statsQuarter.peak > 0.0f);
        CHECK(statsFull.peak > statsQuarter.peak * 2.0f);
        CHECK(statsFull.rms > statsQuarter.rms * 2.0f);
        CHECK(statsMuted.peak < statsQuarter.peak * 0.25f);
    }

    if (loopFmt) {
        CoTaskMemFree(loopFmt);
        loopFmt = nullptr;
    }
    releaseComPtr(captureClient);
    releaseComPtr(loopClient);
    releaseComPtr(device);
    releaseComPtr(enumerator);
}

// -----------------------------------------------------------------------------
// R3 Acceptance: MASTER OUTPUT Volume Row Spacing & Clean MainWindow Rendering
// -----------------------------------------------------------------------------
void testR3MasterOutputVolumeRowSpacing() {
    using CP = gui::ControlPanelLayout;
    struct ViewportSize {
        float w;
        float h;
    };
    constexpr ViewportSize kSizes[] = {
        {800.0f, 520.0f},
        {1160.0f, 720.0f},
        {1600.0f, 900.0f}
    };

    for (const auto& sz : kSizes) {
        CP layout;
        layout.layout(sz.w, sz.h);

        const auto hdr = layout.headerRect();
        const auto chord = layout.chordDisplayRect();
        const auto master = layout.masterCardRect();
        const auto labelRect = layout.sliderLabelRect(CP::SliderId::MasterGain);
        const auto trackRect = layout.sliderTrackRect(CP::SliderId::MasterGain);
        const auto valueRect = layout.sliderValueRect(CP::SliderId::MasterGain);

        const float splitX = master.left + master.width() * 0.56f;
        const float thumbOuterR = CP::sliderThumbOuterRadius();

        CHECK(labelRect.left >= splitX + 12.0f);
        CHECK(trackRect.left > labelRect.right);
        CHECK(trackRect.left - labelRect.left < 78.0f);
        CHECK(trackRect.left - thumbOuterR > labelRect.right);
        CHECK(valueRect.left - (trackRect.right + thumbOuterR) >= 8.0f);
        CHECK(valueRect.right <= master.right - 12.0f);

        const float labelCy = 0.5f * (labelRect.top + labelRect.bottom);
        const float valueCy = 0.5f * (valueRect.top + valueRect.bottom);
        CHECK(layout.hitTest(0.5f * (labelRect.left + labelRect.right), labelCy).kind == CP::ControlHit::Kind::None);
        CHECK(layout.hitTest(0.5f * (valueRect.left + valueRect.right), valueCy).kind == CP::ControlHit::Kind::None);

        CHECK(hdr.width() > 500.0f);
        CHECK(chord.top > hdr.bottom);
        CHECK(master.top > chord.bottom);
        CHECK(layout.pianoTopOffset() > master.bottom);
        for (auto btn : {CP::ButtonId::OctaveDown, CP::ButtonId::OctaveUp, CP::ButtonId::Panic}) {
            CHECK(layout.buttonRect(btn).width() > 20.0f);
        }
    }

    for (const auto& sz : {ViewportSize{1160.0f, 720.0f}, ViewportSize{800.0f, 520.0f}}) {
        app::AppController ctrl(std::make_unique<SpySfizzAdapter>());
        dsp::PianoParams p = ctrl.pianoParams();
        p.masterGain = 1.0f;
        ctrl.setPianoParams(p);

        gui::MainWindow win(ctrl, false);
        CHECK(win.create(L"\x0406Synthesia R3 Acceptance", static_cast<int>(sz.w), static_cast<int>(sz.h), false));
        RECT client{};
        GetClientRect(win.hwnd(), &client);
        SendMessageW(
            win.hwnd(),
            WM_SIZE,
            SIZE_RESTORED,
            MAKELPARAM(client.right - client.left, client.bottom - client.top));
        CHECK(win.renderOnce());
        win.destroy();
    }
}

} // namespace

int main() {
    testR1AndR4SalamanderAndFreeverb();
    testR2LockFreeSpscIsolation();
    testR3LowLatencyAudioBuffers();
    testWin32MainWindowInteractionAndNoStuckNotes();
    testExtendedChordRecognitionMatrix();
    testR1LoudnessCalibrationAndHeadroom();
    testR2WindowsSystemVolumeAndMixer();
    testR3MasterOutputVolumeRowSpacing();

    if (gFailures == 0) {
        std::printf("[PASS] All acceptance tests passed.\n");
        return 0;
    }
    std::fprintf(stderr, "[FAIL] %d acceptance check(s) failed.\n", gFailures);
    return 1;
}
