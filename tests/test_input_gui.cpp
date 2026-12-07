#include "app/AppController.h"
#include "dsp/SfizzAdapter.h"
#include "dsp/SynthTypes.h"
#include "gui/ControlPanelLayout.h"
#include "gui/MainWindow.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace {

using namespace isynth;

int gFailures = 0;

void check(bool cond, const char* expr, int line) {
    if (!cond) {
        std::fprintf(stderr, "[FAIL] line %d: %s\n", line, expr);
        ++gFailures;
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

float computeRms(const std::vector<float>& samples) {
    if (samples.empty()) {
        return 0.0f;
    }
    double sumSq = 0.0;
    for (float s : samples) {
        sumSq += static_cast<double>(s) * static_cast<double>(s);
    }
    return static_cast<float>(std::sqrt(sumSq / static_cast<double>(samples.size())));
}

class SpySfizzAdapter final : public dsp::ISfizzAdapter {
public:
    bool loadFile(const std::string& pathUtf8) override {
        return !pathUtf8.empty();
    }

    void setSampleRate(float sr) override {
        sampleRate_ = sr;
    }

    void setSamplesPerBlock(int maxFrames) override {
        (void)maxFrames;
    }

    void setNumVoices(int numVoices) override {
        (void)numVoices;
    }

    void sendNoteOn(int delay, int note, int midiVelocity) override {
        (void)delay;
        ++noteOnCalls_;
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
        (void)delay;
        (void)midiVelocity;
        ++noteOffCalls_;
        if (note >= 0 && note < 128) {
            active_[static_cast<size_t>(note)] = false;
        }
    }

    void sendCc(int delay, int cc, int value) override {
        (void)delay;
        (void)value;
        if (cc == 123) {
            active_.fill(false);
        }
    }

    void allSoundOff() override {
        ++allSoundOffCalls_;
        active_.fill(false);
    }

    void setFreewheeling(bool enable) override {
        (void)enable;
    }

    int numActiveVoices() const override {
        int count = 0;
        for (bool on : active_) {
            if (on) {
                ++count;
            }
        }
        return count;
    }

    void renderBlock(float* leftOut, float* rightOut, int numFrames) override {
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

    int noteOnCalls() const { return noteOnCalls_; }
    int noteOffCalls() const { return noteOffCalls_; }
    int allSoundOffCalls() const { return allSoundOffCalls_; }

private:
    float sampleRate_ = 48000.0f;
    std::array<bool, 128> active_{};
    std::array<float, 128> vel_{};
    uint64_t phaseSample_ = 0;
    int noteOnCalls_ = 0;
    int noteOffCalls_ = 0;
    int allSoundOffCalls_ = 0;
};

void drainFrames(dsp::PianoEngine& engine, size_t totalFrames) {
    std::vector<float> buf(totalFrames * 2, 0.0f);
    engine.renderStereo(buf.data(), totalFrames);
}

void testControlPanelLayoutContract() {
    using CP = gui::ControlPanelLayout;
    static_assert(static_cast<size_t>(CP::SliderId::Count) == 1, "Only MasterGain slider must exist");
    static_assert(static_cast<size_t>(CP::ButtonId::Count) == 3, "Only OctaveDown, OctaveUp, Panic buttons must exist");

    CP::ControlHit defaultHit{};
    CHECK(defaultHit.kind == CP::ControlHit::Kind::None);
    CHECK(defaultHit.slider == CP::SliderId::MasterGain);
    CHECK(defaultHit.button == CP::ButtonId::OctaveDown);

    CP layout;
    layout.layout(1160.0f, 720.0f);
    const auto hdr = layout.headerRect();
    const auto chord = layout.chordDisplayRect();
    const auto master = layout.masterCardRect();
    CHECK(hdr.width() > 500.0f && hdr.height() > 24.0f);
    CHECK(chord.top > hdr.bottom && chord.height() > 80.0f);
    CHECK(master.top > chord.bottom && master.height() >= 60.0f);
    CHECK(layout.pianoTopOffset() > master.bottom);

    for (auto btn : {CP::ButtonId::OctaveDown, CP::ButtonId::OctaveUp, CP::ButtonId::Panic}) {
        const auto r = layout.buttonRect(btn);
        CHECK(r.width() > 20.0f && r.height() > 20.0f);
        const auto hit = layout.hitTest(0.5f * (r.left + r.right), 0.5f * (r.top + r.bottom));
        CHECK(hit.kind == CP::ControlHit::Kind::Button);
        CHECK(hit.button == btn);
    }

    const auto track = layout.sliderTrackRect(CP::SliderId::MasterGain);
    CHECK(track.width() >= 60.0f);
    CHECK(master.contains(0.5f * (track.left + track.right), 0.5f * (track.top + track.bottom)));
    const auto sliderHit = layout.hitTest(0.5f * (track.left + track.right), 0.5f * (track.top + track.bottom));
    CHECK(sliderHit.kind == CP::ControlHit::Kind::Slider);
    CHECK(sliderHit.slider == CP::SliderId::MasterGain);

    // Linear round-trip for MasterGain
    const float midX = 0.5f * (track.left + track.right);
    const float midVal = CP::sliderValueFromTrackX(CP::SliderId::MasterGain, midX, track);
    CHECK(std::fabs(midVal - 0.5f) < 0.01f);
    CHECK(std::fabs(CP::sliderNormalizedFromValue(CP::SliderId::MasterGain, midVal) - 0.5f) < 0.01f);
    CHECK(std::fabs(CP::sliderValueFromTrackX(CP::SliderId::MasterGain, track.left - 20.0f, track) - 0.0f) < 1e-6f);
    CHECK(std::fabs(CP::sliderValueFromTrackX(CP::SliderId::MasterGain, track.right + 20.0f, track) - 1.0f) < 1e-6f);
}

void testKeyboardChordAndAudio() {
    auto spyPtr = std::make_unique<SpySfizzAdapter>();
    SpySfizzAdapter* spy = spyPtr.get();
    app::AppController ctrl(std::move(spyPtr));
    CHECK(ctrl.baseOctave() == 3);

    // Z=48(C3), C=52(E3), B=55(G3) -> queued into SPSC, not yet sent to adapter
    CHECK(ctrl.handleKeyDown('Z', false));
    CHECK(ctrl.handleKeyDown('C', false));
    CHECK(ctrl.handleKeyDown('B', false));
    CHECK(spy->noteOnCalls() == 0);
    CHECK(ctrl.pianoEngine().pendingEventCount() == 3);

    const auto notes = ctrl.activeNotes();
    CHECK(notes == (std::vector<int>{48, 52, 55}));
    const auto chord = ctrl.chordAnalysis();
    CHECK(chord.hasChord);
    CHECK(chord.displayName == "C");

    std::vector<float> audio(2048 * 2, 0.0f);
    ctrl.pianoEngine().renderStereo(audio.data(), 2048);
    CHECK(spy->noteOnCalls() == 3);
    CHECK(ctrl.pianoEngine().pendingEventCount() == 0);
    CHECK(ctrl.pianoEngine().activeVoiceCount() == 3);
    CHECK(computeRms(audio) > 0.01f);

    // Release keys -> queued NoteOffs drained on next render
    CHECK(ctrl.handleKeyUp('Z'));
    CHECK(ctrl.handleKeyUp('C'));
    CHECK(ctrl.handleKeyUp('B'));
    CHECK(ctrl.activeNotes().empty());
    CHECK(!ctrl.chordAnalysis().hasChord);
    CHECK(spy->noteOffCalls() == 0);

    drainFrames(ctrl.pianoEngine(), 512);
    CHECK(spy->noteOffCalls() == 3);
    CHECK(ctrl.pianoEngine().activeVoiceCount() == 0);

    // Freeverb room tail decays smoothly after note release down to silence
    std::vector<float> earlyTail(1024 * 2, 0.0f);
    ctrl.pianoEngine().renderStereo(earlyTail.data(), 1024);
    const float earlyTailRms = computeRms(earlyTail);
    CHECK(earlyTailRms > 1e-4f);

    drainFrames(ctrl.pianoEngine(), 240000); // 5.0 s decay
    std::vector<float> silent(1024 * 2, 0.0f);
    ctrl.pianoEngine().renderStereo(silent.data(), 1024);
    CHECK(computeRms(silent) < 1e-5f);
}

void testBlackOverWhiteHitAndMouseGlissando() {
    app::AppController ctrl(std::make_unique<SpySfizzAdapter>());
    ctrl.resize(1160.0f, 720.0f);

    const auto cSharpRect = ctrl.pianoLayout().keyRectForMidi(49); // C#3
    CHECK(cSharpRect.has_value());
    CHECK(cSharpRect->isBlack);

    const float bx = 0.5f * (cSharpRect->left + cSharpRect->right);
    const float by = 0.5f * (cSharpRect->top + cSharpRect->bottom);
    const auto hit = ctrl.pianoLayout().hitTest(bx, by);
    CHECK(hit.has_value() && *hit == 49);

    ctrl.handleMouseDown(bx, by);
    CHECK(ctrl.activeNotes() == (std::vector<int>{49}));
    CHECK(ctrl.chordAnalysis().displayName == "C#");

    std::vector<float> audio(1024 * 2, 0.0f);
    ctrl.pianoEngine().renderStereo(audio.data(), 1024);
    CHECK(computeRms(audio) > 0.005f);

    // Glissando drag to D3 (50) white key bottom region
    const auto d3Rect = ctrl.pianoLayout().keyRectForMidi(50);
    CHECK(d3Rect.has_value());
    const float dx = 0.5f * (d3Rect->left + d3Rect->right);
    const float dy = d3Rect->bottom - 20.0f;
    ctrl.handleMouseMove(dx, dy, true);
    CHECK(ctrl.activeNotes() == (std::vector<int>{50}));
    CHECK(ctrl.chordAnalysis().displayName == "D");

    ctrl.handleMouseUp(dx, dy);
    CHECK(ctrl.activeNotes().empty());
    drainFrames(ctrl.pianoEngine(), 512);
    CHECK(ctrl.pianoEngine().activeVoiceCount() == 0);
}

void testStuckNotePrevention() {
    app::AppController ctrl(std::make_unique<SpySfizzAdapter>());
    ctrl.resize(1160.0f, 720.0f);

    // 1. Key repeat must not duplicate voices or retrigger
    CHECK(ctrl.handleKeyDown('Z', false));
    CHECK(ctrl.handleKeyDown('Z', true));
    CHECK(ctrl.handleKeyDown('Z', true));
    drainFrames(ctrl.pianoEngine(), 512);
    CHECK(ctrl.pianoEngine().activeVoiceCount() == 1);
    CHECK(ctrl.activeNotes() == (std::vector<int>{48}));

    // 2. Octave shift while holding Z (C3=48): releasing Z after octaveUp releases 48, not 60
    CHECK(ctrl.handleKeyDown(VK_RIGHT, false));
    CHECK(ctrl.baseOctave() == 4);
    CHECK(ctrl.activeNotes() == (std::vector<int>{48}));
    CHECK(ctrl.handleKeyUp('Z'));
    CHECK(ctrl.activeNotes().empty());

    // Reset back to octave 3
    CHECK(ctrl.handleKeyDown(VK_LEFT, false));
    CHECK(ctrl.baseOctave() == 3);

    // 3. Overlapping keyboard keys Q and ',' both map to C4 (60)
    CHECK(ctrl.handleKeyDown('Q', false));
    CHECK(ctrl.handleKeyDown(VK_OEM_COMMA, false));
    CHECK(ctrl.activeNotes() == (std::vector<int>{60}));
    CHECK(ctrl.handleKeyUp('Q'));
    CHECK(ctrl.activeNotes() == (std::vector<int>{60}));
    CHECK(ctrl.handleKeyUp(VK_OEM_COMMA));
    CHECK(ctrl.activeNotes().empty());

    // 4. Simultaneous keyboard + mouse on same note (C4 = 60)
    const auto c4Rect = ctrl.pianoLayout().keyRectForMidi(60);
    CHECK(c4Rect.has_value());
    const float cx = 0.5f * (c4Rect->left + c4Rect->right);
    const float cy = c4Rect->bottom - 20.0f;

    CHECK(ctrl.handleKeyDown('Q', false));
    ctrl.handleMouseDown(cx, cy);
    CHECK(ctrl.activeNotes() == (std::vector<int>{60}));
    ctrl.handleMouseUp(cx, cy);
    CHECK(ctrl.activeNotes() == (std::vector<int>{60})); // Still held by 'Q'
    CHECK(ctrl.handleKeyUp('Q'));
    CHECK(ctrl.activeNotes().empty());

    // 5. Focus lost clears all held keyboard + mouse notes
    CHECK(ctrl.handleKeyDown('Z', false));
    ctrl.handleMouseDown(cx, cy);
    CHECK(ctrl.activeNotes() == (std::vector<int>{48, 60}));
    ctrl.handleFocusLost();
    CHECK(ctrl.activeNotes().empty());
    drainFrames(ctrl.pianoEngine(), 512);
    CHECK(ctrl.pianoEngine().activeVoiceCount() == 0);
}

void testMasterGainSliderAndDragArbitration() {
    using CP = gui::ControlPanelLayout;
    auto spyPtr = std::make_unique<SpySfizzAdapter>();
    SpySfizzAdapter* spy = spyPtr.get();
    app::AppController ctrl(std::move(spyPtr));
    ctrl.resize(1160.0f, 720.0f);

    const auto gainTrack = ctrl.controlPanelLayout().sliderTrackRect(CP::SliderId::MasterGain);
    const auto c3Rect = ctrl.pianoLayout().keyRectForMidi(48);
    CHECK(c3Rect.has_value());

    // Drag MasterGain slider down onto piano area: must update masterGain and NEVER play piano keys
    ctrl.handleMouseDown(gainTrack.left + 8.0f, 0.5f * (gainTrack.top + gainTrack.bottom));
    CHECK(ctrl.mouseDragMode() == app::AppController::MouseDragMode::Slider);
    const float lowGain = ctrl.pianoParams().masterGain;
    CHECK(lowGain < 0.25f);

    ctrl.handleMouseMove(gainTrack.right - 4.0f, c3Rect->bottom - 15.0f, true);
    CHECK(ctrl.activeNotes().empty());
    CHECK(ctrl.pianoParams().masterGain > 0.90f);
    ctrl.handleMouseUp(0.0f, 0.0f);
    CHECK(ctrl.mouseDragMode() == app::AppController::MouseDragMode::None);

    // Drag from piano key up onto MasterGain slider: must NOT move slider
    const float lockedGain = ctrl.pianoParams().masterGain;
    ctrl.handleMouseDown(0.5f * (c3Rect->left + c3Rect->right), c3Rect->bottom - 15.0f);
    CHECK(ctrl.mouseDragMode() == app::AppController::MouseDragMode::PianoKey);
    CHECK(ctrl.activeNotes() == (std::vector<int>{48}));
    ctrl.handleMouseMove(gainTrack.left + 2.0f, 0.5f * (gainTrack.top + gainTrack.bottom), true);
    CHECK(std::fabs(ctrl.pianoParams().masterGain - lockedGain) < 1e-4f);
    ctrl.handleMouseUp(0.0f, 0.0f);
    CHECK(ctrl.activeNotes().empty());

    // Panic button clears notes, chord, and silences voices via SPSC queue
    CHECK(ctrl.handleKeyDown('Z', false));
    drainFrames(ctrl.pianoEngine(), 512);
    CHECK(ctrl.pianoEngine().activeVoiceCount() == 1);

    const auto panicBtn = ctrl.controlPanelLayout().buttonRect(CP::ButtonId::Panic);
    ctrl.handleMouseDown(0.5f * (panicBtn.left + panicBtn.right), 0.5f * (panicBtn.top + panicBtn.bottom));
    ctrl.handleMouseUp(0.0f, 0.0f);
    CHECK(ctrl.activeNotes().empty());
    CHECK(!ctrl.chordAnalysis().hasChord);

    std::vector<float> postPanic(256 * 2, 0.0f);
    ctrl.pianoEngine().renderStereo(postPanic.data(), 256);
    CHECK(spy->allSoundOffCalls() >= 1);
    CHECK(ctrl.pianoEngine().activeVoiceCount() == 0);
    CHECK(computeRms(postPanic) < 1e-6f);
}

void testRealWin32MainWindowDispatch() {
    // 1. Missing-instrument status rendering with autoLoadInstrument = false
    {
        app::AppController unloadedCtrl(false);
        CHECK(!unloadedCtrl.isInstrumentLoaded());
        CHECK(!unloadedCtrl.instrumentStatusText().empty());

        gui::MainWindow unloadedWin(unloadedCtrl, false);
        CHECK(unloadedWin.create(L"\x0406Synthesia Unloaded Test", 1160, 720, false));
        CHECK(unloadedWin.renderOnce());
        unloadedWin.destroy();
    }

    // 2. Full Win32 message dispatch with SpySfizzAdapter
    app::AppController ctrl(std::make_unique<SpySfizzAdapter>());
    gui::MainWindow win(ctrl, false);

    CHECK(win.create(L"\x0406Synthesia Test", 1160, 720, false));
    CHECK(win.hwnd() != nullptr);

    RECT client{};
    GetClientRect(win.hwnd(), &client);
    SendMessageW(
        win.hwnd(),
        WM_SIZE,
        SIZE_RESTORED,
        MAKELPARAM(client.right - client.left, client.bottom - client.top));

    CHECK(win.renderOnce());

    // Dispatch WM_KEYDOWN for Z, C, B -> C major triad
    SendMessageW(win.hwnd(), WM_KEYDOWN, 'Z', 1);
    SendMessageW(win.hwnd(), WM_KEYDOWN, 'C', 1);
    SendMessageW(win.hwnd(), WM_KEYDOWN, 'B', 1);
    CHECK(ctrl.chordAnalysis().displayName == "C");

    std::vector<float> audio(1024 * 2, 0.0f);
    ctrl.pianoEngine().renderStereo(audio.data(), 1024);
    CHECK(computeRms(audio) > 0.01f);

    // Click B3 (MIDI 59) via dipToClientPixels -> Cmaj7
    const auto b3Rect = ctrl.pianoLayout().keyRectForMidi(59);
    CHECK(b3Rect.has_value());
    const POINT pt = win.dipToClientPixels(0.5f * (b3Rect->left + b3Rect->right), b3Rect->bottom - 18.0f);
    SendMessageW(win.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(pt.x, pt.y));
    CHECK(ctrl.chordAnalysis().displayName == "Cmaj7");

    SendMessageW(win.hwnd(), WM_LBUTTONUP, 0, MAKELPARAM(pt.x, pt.y));
    CHECK(ctrl.chordAnalysis().displayName == "C");

    // Verify Alt-modified WM_SYSKEYDOWN is NOT swallowed as a musical note
    SendMessageW(win.hwnd(), WM_SYSKEYDOWN, 'Q', (1LL << 29));
    CHECK(ctrl.activeNotes() == (std::vector<int>{48, 52, 55}));

    // Verify WM_CAPTURECHANGED + WM_KILLFOCUS clear held state cleanly
    SendMessageW(win.hwnd(), WM_CAPTURECHANGED, 0, 0);
    SendMessageW(win.hwnd(), WM_KILLFOCUS, 0, 0);
    CHECK(ctrl.activeNotes().empty());

    ctrl.panic();
    std::vector<float> silent(512 * 2, 0.0f);
    ctrl.pianoEngine().renderStereo(silent.data(), 512);
    CHECK(computeRms(silent) < 1e-5f);

    win.destroy();
    CHECK(win.hwnd() == nullptr);
}

void testMasterOutputVolumeRowSpacing() {
    using CP = gui::ControlPanelLayout;
    static_assert(CP::kSliderThumbRadius == 7.0f, "Thumb radius contract");
    static_assert(CP::kSliderThumbStrokeWidth == 2.0f, "Thumb stroke contract");
    static_assert(CP::sliderThumbOuterRadius() == 8.0f, "Thumb outer radius contract");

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

        // R3 geometry & spacing assertions
        CHECK(labelRect.width() > 30.0f && labelRect.height() >= 20.0f);
        CHECK(valueRect.width() > 30.0f && valueRect.height() >= 20.0f);
        CHECK(trackRect.width() >= 60.0f);

        CHECK(labelRect.left >= splitX + 12.0f);
        CHECK(trackRect.left > labelRect.right);
        CHECK(trackRect.left - labelRect.left < 78.0f);
        CHECK(trackRect.left - thumbOuterR > labelRect.right);
        CHECK(valueRect.left - (trackRect.right + thumbOuterR) >= 8.0f);
        CHECK(valueRect.right <= master.right - 12.0f);

        // Vertical bounds inside masterCardRect
        CHECK(labelRect.top >= master.top && labelRect.bottom <= master.bottom);
        CHECK(trackRect.top >= master.top && trackRect.bottom <= master.bottom);
        CHECK(valueRect.top >= master.top && valueRect.bottom <= master.bottom);

        // Hit rects must not overlap labelRect or valueRect
        const float labelCy = 0.5f * (labelRect.top + labelRect.bottom);
        const float valueCy = 0.5f * (valueRect.top + valueRect.bottom);
        CHECK(layout.hitTest(labelRect.left + 1.0f, labelCy).kind == CP::ControlHit::Kind::None);
        CHECK(layout.hitTest(labelRect.right - 1.0f, labelCy).kind == CP::ControlHit::Kind::None);
        CHECK(layout.hitTest(valueRect.left + 1.0f, valueCy).kind == CP::ControlHit::Kind::None);
        CHECK(layout.hitTest(valueRect.right - 1.0f, valueCy).kind == CP::ControlHit::Kind::None);

        // Track ends still hit the slider cleanly
        const float trackCy = 0.5f * (trackRect.top + trackRect.bottom);
        const auto leftHit = layout.hitTest(trackRect.left, trackCy);
        const auto rightHit = layout.hitTest(trackRect.right, trackCy);
        CHECK(leftHit.kind == CP::ControlHit::Kind::Slider && leftHit.slider == CP::SliderId::MasterGain);
        CHECK(rightHit.kind == CP::ControlHit::Kind::Slider && rightHit.slider == CP::SliderId::MasterGain);

        // Header, chord card, buttons, and piano layout remain intact
        CHECK(hdr.width() > 500.0f && hdr.height() > 24.0f);
        CHECK(chord.top > hdr.bottom && chord.height() > 80.0f);
        CHECK(master.top > chord.bottom && master.height() >= 60.0f);
        CHECK(layout.pianoTopOffset() > master.bottom);

        for (auto btn : {CP::ButtonId::OctaveDown, CP::ButtonId::OctaveUp, CP::ButtonId::Panic}) {
            const auto br = layout.buttonRect(btn);
            CHECK(hdr.contains(0.5f * (br.left + br.right), 0.5f * (br.top + br.bottom)));
        }

        gui::PianoLayout piano;
        piano.layout(sz.w, sz.h, layout.pianoTopOffset(), 3);
        CHECK(piano.bounds().top >= layout.pianoTopOffset());
        CHECK(!piano.keys().empty());
    }

    // Verify MainWindow::renderOnce() succeeds cleanly at 1160x720 and 800x520
    for (const auto& sz : {ViewportSize{1160.0f, 720.0f}, ViewportSize{800.0f, 520.0f}}) {
        app::AppController ctrl(std::make_unique<SpySfizzAdapter>());
        dsp::PianoParams p = ctrl.pianoParams();
        p.masterGain = 1.0f; // Test 100% thumb + "100%" text rendering path
        ctrl.setPianoParams(p);

        gui::MainWindow win(ctrl, false);
        CHECK(win.create(L"\x0406Synthesia Spacing Test", static_cast<int>(sz.w), static_cast<int>(sz.h), false));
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
    testControlPanelLayoutContract();
    testKeyboardChordAndAudio();
    testBlackOverWhiteHitAndMouseGlissando();
    testStuckNotePrevention();
    testMasterGainSliderAndDragArbitration();
    testRealWin32MainWindowDispatch();
    testMasterOutputVolumeRowSpacing();

    if (gFailures == 0) {
        std::printf("[PASS] All input & GUI tests passed.\n");
        return 0;
    }
    std::fprintf(stderr, "[FAIL] %d check(s) failed.\n", gFailures);
    return 1;
}
