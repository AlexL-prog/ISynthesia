#include "app/AppController.h"
#include "dsp/SfizzAdapter.h"
#include "dsp/SynthTypes.h"
#include "gui/ControlPanelLayout.h"
#include "gui/MainWindow.h"
#include "gui/PracticeLayout.h"
#include "practice/PracticeTypes.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

using namespace isynth;

int gFailures = 0;

void check(bool cond, const char* expr, int line) {
    if (!cond) {
        std::fprintf(stderr, "[PRACTICE GUI FAIL] line %d: %s\n", line, expr);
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

private:
    float sampleRate_ = 48000.0f;
    std::array<bool, 128> active_{};
    std::array<float, 128> vel_{};
    uint64_t phaseSample_ = 0;
    int noteOnCalls_ = 0;
    int noteOffCalls_ = 0;
};

void clickRectCenter(app::AppController& ctrl, const gui::RectF& r) {
    const float cx = 0.5f * (r.left + r.right);
    const float cy = 0.5f * (r.top + r.bottom);
    ctrl.handleMouseDown(cx, cy);
    ctrl.handleMouseUp(cx, cy);
}

void winClickDip(gui::MainWindow& win, float dipX, float dipY) {
    const POINT pt = win.dipToClientPixels(dipX, dipY);
    SendMessageW(win.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(pt.x, pt.y));
    SendMessageW(win.hwnd(), WM_LBUTTONUP, 0, MAKELPARAM(pt.x, pt.y));
}

void winClickRectCenter(gui::MainWindow& win, const gui::RectF& r) {
    winClickDip(win, 0.5f * (r.left + r.right), 0.5f * (r.top + r.bottom));
}

uint32_t virtualKeyForOffset(int offset) {
    switch (offset) {
    case 0:  return 'Z';
    case 1:  return 'S';
    case 2:  return 'X';
    case 3:  return 'D';
    case 4:  return 'C';
    case 5:  return 'V';
    case 6:  return 'G';
    case 7:  return 'B';
    case 8:  return 'H';
    case 9:  return 'N';
    case 10: return 'J';
    case 11: return 'M';
    case 12: return 'Q';
    case 13: return '2';
    case 14: return 'W';
    case 15: return '3';
    case 16: return 'E';
    case 17: return 'R';
    case 18: return '5';
    case 19: return 'T';
    case 20: return '6';
    case 21: return 'Y';
    case 22: return '7';
    case 23: return 'U';
    case 24: return 'I';
    case 25: return '9';
    case 26: return 'O';
    case 27: return '0';
    case 28: return 'P';
    case 29: return VK_OEM_4;
    case 30: return VK_OEM_PLUS;
    case 31: return VK_OEM_6;
    default: return 0;
    }
}

void testPracticeToggleAndFreePlayPreservation() {
    app::AppController ctrl(std::make_unique<SpySfizzAdapter>());
    ctrl.resize(1160.0f, 720.0f);

    CHECK(!ctrl.isPracticeMode());
    CHECK(!ctrl.practiceSession().isRunning());
    const float freePlayPianoTop = ctrl.pianoLayout().bounds().top;
    CHECK(freePlayPianoTop >= ctrl.controlPanelLayout().pianoTopOffset());

    // Free play chord + gain slider work normally before entering Practice Mode
    CHECK(ctrl.handleKeyDown('Z', false));
    CHECK(ctrl.handleKeyDown('C', false));
    CHECK(ctrl.handleKeyDown('B', false));
    CHECK(ctrl.chordAnalysis().displayName == "C");
    ctrl.handleKeyUp('Z');
    ctrl.handleKeyUp('C');
    ctrl.handleKeyUp('B');
    CHECK(!ctrl.chordAnalysis().hasChord);

    // Toggle Practice Mode ON via header button
    const auto toggleBtn = ctrl.practiceLayout().buttonRect(gui::PracticeLayout::ControlId::TogglePracticeMode);
    CHECK(toggleBtn.width() > 60.0f && toggleBtn.height() >= 24.0f);
    clickRectCenter(ctrl, toggleBtn);

    CHECK(ctrl.isPracticeMode());
    CHECK(ctrl.practiceSession().isRunning());
    CHECK(ctrl.practiceLayout().openDropdown() == gui::PracticeLayout::DropdownKind::None);
    CHECK(ctrl.pianoLayout().bounds().top >= ctrl.practiceLayout().pianoTopOffset());
    CHECK(ctrl.pianoLayout().bounds().top > ctrl.practiceLayout().grandStaffRect().bottom);

    // Toggle Practice Mode OFF via header button
    clickRectCenter(ctrl, ctrl.practiceLayout().buttonRect(gui::PracticeLayout::ControlId::TogglePracticeMode));

    CHECK(!ctrl.isPracticeMode());
    CHECK(!ctrl.practiceSession().isRunning());
    CHECK(std::fabs(ctrl.pianoLayout().bounds().top - freePlayPianoTop) < 0.5f);

    // Free play slider & chord recognition remain intact after toggling back
    const auto gainTrack = ctrl.controlPanelLayout().sliderTrackRect(gui::ControlPanelLayout::SliderId::MasterGain);
    ctrl.handleMouseDown(gainTrack.left + 6.0f, 0.5f * (gainTrack.top + gainTrack.bottom));
    CHECK(ctrl.mouseDragMode() == app::AppController::MouseDragMode::Slider);
    CHECK(ctrl.pianoParams().masterGain < 0.20f);
    ctrl.handleMouseUp(0.0f, 0.0f);

    CHECK(ctrl.handleKeyDown('Z', false));
    CHECK(ctrl.chordAnalysis().displayName == "C");
    ctrl.handleKeyUp('Z');
}

void testPracticeControlsAndDropdowns() {
    using PL = gui::PracticeLayout;
    using PC = practice::PracticeConfig;
    (void)sizeof(PC);

    app::AppController ctrl(std::make_unique<SpySfizzAdapter>());
    ctrl.resize(1160.0f, 720.0f);

    // Set baseOctave to 6 before entering Practice Mode -> must clamp to <= 4
    ctrl.handleKeyDown(VK_RIGHT, false);
    ctrl.handleKeyDown(VK_RIGHT, false);
    ctrl.handleKeyDown(VK_RIGHT, false);
    CHECK(ctrl.baseOctave() == 6);

    clickRectCenter(ctrl, ctrl.practiceLayout().buttonRect(PL::ControlId::TogglePracticeMode));
    CHECK(ctrl.isPracticeMode());
    CHECK(ctrl.baseOctave() == 4);
    CHECK(ctrl.practiceSession().config().baseOctave == 4);

    // Attempting OctaveUp (both button and VK_RIGHT) in Practice Mode keeps baseOctave <= 4
    clickRectCenter(ctrl, ctrl.controlPanelLayout().buttonRect(gui::ControlPanelLayout::ButtonId::OctaveUp));
    CHECK(ctrl.baseOctave() == 4);
    ctrl.handleKeyDown(VK_RIGHT, false);
    CHECK(ctrl.baseOctave() == 4);

    // OctaveDown moves to 3 and syncs PracticeSession
    clickRectCenter(ctrl, ctrl.controlPanelLayout().buttonRect(gui::ControlPanelLayout::ButtonId::OctaveDown));
    CHECK(ctrl.baseOctave() == 3);
    CHECK(ctrl.practiceSession().config().baseOctave == 3);

    // Hidden free-play MasterGain slider rect must be ignored in Practice Mode
    const float gainBefore = ctrl.pianoParams().masterGain;
    const auto hiddenTrack = ctrl.controlPanelLayout().sliderTrackRect(gui::ControlPanelLayout::SliderId::MasterGain);
    ctrl.handleMouseDown(hiddenTrack.left + 4.0f, 0.5f * (hiddenTrack.top + hiddenTrack.bottom));
    CHECK(ctrl.mouseDragMode() != app::AppController::MouseDragMode::Slider);
    CHECK(std::fabs(ctrl.pianoParams().masterGain - gainBefore) < 1e-6f);
    ctrl.handleMouseUp(0.0f, 0.0f);

    // Practice Volume +/- buttons adjust masterGain cleanly
    clickRectCenter(ctrl, ctrl.practiceLayout().buttonRect(PL::ControlId::VolumeDown));
    CHECK(std::fabs(ctrl.pianoParams().masterGain - (gainBefore - 0.10f)) < 1e-4f);
    clickRectCenter(ctrl, ctrl.practiceLayout().buttonRect(PL::ControlId::VolumeUp));
    CHECK(std::fabs(ctrl.pianoParams().masterGain - gainBefore) < 1e-4f);

    // BPM -5 / +5 and clamping [40, 200]
    const int initialBpm = ctrl.practiceSession().config().bpm;
    clickRectCenter(ctrl, ctrl.practiceLayout().buttonRect(PL::ControlId::BpmUp));
    CHECK(ctrl.practiceSession().config().bpm == initialBpm + 5);
    clickRectCenter(ctrl, ctrl.practiceLayout().buttonRect(PL::ControlId::BpmDown));
    CHECK(ctrl.practiceSession().config().bpm == initialBpm);
    for (int i = 0; i < 40; ++i) {
        clickRectCenter(ctrl, ctrl.practiceLayout().buttonRect(PL::ControlId::BpmDown));
    }
    CHECK(ctrl.practiceSession().config().bpm == practice::kMinBpm);
    for (int i = 0; i < 40; ++i) {
        clickRectCenter(ctrl, ctrl.practiceLayout().buttonRect(PL::ControlId::BpmUp));
    }
    CHECK(ctrl.practiceSession().config().bpm == practice::kMaxBpm);

    // Wait vs Continuous mode toggle
    CHECK(ctrl.practiceSession().config().mode == practice::PracticeModeKind::Wait);
    clickRectCenter(ctrl, ctrl.practiceLayout().buttonRect(PL::ControlId::ModeWaitToggle));
    CHECK(ctrl.practiceSession().config().mode == practice::PracticeModeKind::Continuous);
    clickRectCenter(ctrl, ctrl.practiceLayout().buttonRect(PL::ControlId::ModeWaitToggle));
    CHECK(ctrl.practiceSession().config().mode == practice::PracticeModeKind::Wait);

    // Difficulty dropdown (all 4 levels)
    for (int i = 0; i < 4; ++i) {
        clickRectCenter(ctrl, ctrl.practiceLayout().buttonRect(PL::ControlId::DifficultyDropdown));
        CHECK(ctrl.practiceLayout().openDropdown() == PL::DropdownKind::Difficulty);
        CHECK(ctrl.practiceLayout().dropdownItemCount() == 4);
        const auto items = ctrl.practiceLayout().dropdownItemRects();
        CHECK(items.size() == 4u);
        clickRectCenter(ctrl, items[static_cast<size_t>(i)]);
        CHECK(ctrl.practiceLayout().openDropdown() == PL::DropdownKind::None);
        CHECK(static_cast<int>(ctrl.practiceSession().config().difficulty) == i);
    }

    // Time signature dropdown (explicitly check 2/4, 4/4, 3/8)
    for (auto ts : {practice::TimeSignatureKind::TwoFour,
                    practice::TimeSignatureKind::FourFour,
                    practice::TimeSignatureKind::ThreeEight}) {
        clickRectCenter(ctrl, ctrl.practiceLayout().buttonRect(PL::ControlId::TimeSigDropdown));
        CHECK(ctrl.practiceLayout().openDropdown() == PL::DropdownKind::TimeSignature);
        CHECK(ctrl.practiceLayout().dropdownItemCount() == 5);
        const auto items = ctrl.practiceLayout().dropdownItemRects();
        clickRectCenter(ctrl, items[static_cast<size_t>(ts)]);
        CHECK(ctrl.practiceLayout().openDropdown() == PL::DropdownKind::None);
        CHECK(ctrl.practiceSession().config().timeSignature == ts);
        CHECK(ctrl.practiceSession().exercise().timeSignature.kind == ts);
    }

    // Key dropdown: 13 items, index 0 MUST be "Random", followed by 12 keys
    clickRectCenter(ctrl, ctrl.practiceLayout().buttonRect(PL::ControlId::KeyDropdown));
    CHECK(ctrl.practiceLayout().openDropdown() == PL::DropdownKind::Key);
    CHECK(ctrl.practiceLayout().dropdownItemCount() == 13);
    CHECK(std::strcmp(ctrl.practiceLayout().dropdownItemLabel(0), "Random") == 0);
    CHECK(std::strcmp(ctrl.practiceLayout().dropdownItemLabel(1), "C") == 0);
    CHECK(std::strcmp(ctrl.practiceLayout().dropdownItemLabel(7), "F#") == 0);
    CHECK(std::strcmp(ctrl.practiceLayout().dropdownItemLabel(12), "B") == 0);

    // Select F# (index 7)
    {
        const auto items = ctrl.practiceLayout().dropdownItemRects();
        CHECK(items.size() == 13u);
        clickRectCenter(ctrl, items[7]);
        CHECK(ctrl.practiceLayout().openDropdown() == PL::DropdownKind::None);
        CHECK(ctrl.practiceSession().config().keySelection == practice::KeySelection::FSharp);
        CHECK(ctrl.practiceSession().exercise().resolvedKey == practice::ResolvedKey::FSharp);
    }

    // Select Random (index 0) and verify seed advances
    const uint32_t seedBeforeRandom = ctrl.practiceSession().config().randomKeySeed;
    clickRectCenter(ctrl, ctrl.practiceLayout().buttonRect(PL::ControlId::KeyDropdown));
    {
        const auto items = ctrl.practiceLayout().dropdownItemRects();
        clickRectCenter(ctrl, items[0]);
    }
    CHECK(ctrl.practiceSession().config().keySelection == practice::KeySelection::Random);
    CHECK(ctrl.practiceSession().config().randomKeySeed != seedBeforeRandom);

    // Progression dropdown (all 5 entries)
    for (int i = 0; i < 5; ++i) {
        clickRectCenter(ctrl, ctrl.practiceLayout().buttonRect(PL::ControlId::ProgressionDropdown));
        CHECK(ctrl.practiceLayout().openDropdown() == PL::DropdownKind::Progression);
        CHECK(ctrl.practiceLayout().dropdownItemCount() == 5);
        const auto items = ctrl.practiceLayout().dropdownItemRects();
        clickRectCenter(ctrl, items[static_cast<size_t>(i)]);
        CHECK(static_cast<int>(ctrl.practiceSession().config().progression) == i);
    }

    // Outside-click dismisses open dropdown without triggering piano keys
    clickRectCenter(ctrl, ctrl.practiceLayout().buttonRect(PL::ControlId::KeyDropdown));
    CHECK(ctrl.practiceLayout().openDropdown() == PL::DropdownKind::Key);
    const auto c3Rect = ctrl.pianoLayout().keyRectForMidi(48);
    CHECK(c3Rect.has_value());
    clickRectCenter(ctrl, gui::RectF{c3Rect->left, c3Rect->bottom - 20.0f, c3Rect->right, c3Rect->bottom - 5.0f});
    CHECK(ctrl.practiceLayout().openDropdown() == PL::DropdownKind::None);
    CHECK(ctrl.activeNotes().empty());

    // Focus loss dismisses open dropdown
    clickRectCenter(ctrl, ctrl.practiceLayout().buttonRect(PL::ControlId::DifficultyDropdown));
    CHECK(ctrl.practiceLayout().openDropdown() == PL::DropdownKind::Difficulty);
    ctrl.handleFocusLost();
    CHECK(ctrl.practiceLayout().openDropdown() == PL::DropdownKind::None);

    // Play/Pause and Restart
    CHECK(ctrl.practiceSession().isRunning());
    clickRectCenter(ctrl, ctrl.practiceLayout().buttonRect(PL::ControlId::PlayPause));
    CHECK(!ctrl.practiceSession().isRunning());
    clickRectCenter(ctrl, ctrl.practiceLayout().buttonRect(PL::ControlId::PlayPause));
    CHECK(ctrl.practiceSession().isRunning());

    ctrl.updatePractice(0.5);
    const double beatBeforeRestart = ctrl.practiceSession().playheadBeat();
    clickRectCenter(ctrl, ctrl.practiceLayout().buttonRect(PL::ControlId::Restart));
    CHECK(ctrl.practiceSession().isRunning());
    CHECK(ctrl.practiceSession().playheadBeat() < beatBeforeRestart);
}

void testLayoutNonOverlapAndScrolling() {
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
        app::AppController ctrl(std::make_unique<SpySfizzAdapter>());
        ctrl.resize(sz.w, sz.h);
        ctrl.setPracticeMode(true);

        const auto& cp = ctrl.controlPanelLayout();
        const auto& pl = ctrl.practiceLayout();
        const auto& piano = ctrl.pianoLayout();

        const auto hdr = cp.headerRect();
        const auto octDown = cp.buttonRect(gui::ControlPanelLayout::ButtonId::OctaveDown);
        const auto practiceBtn = pl.practiceToggleRect();
        const auto controlsCard = pl.practiceControlsRect();
        const auto staffCard = pl.grandStaffRect();

        // Header button sits cleanly left of Oct- inside header
        CHECK(hdr.contains(0.5f * (practiceBtn.left + practiceBtn.right),
                           0.5f * (practiceBtn.top + practiceBtn.bottom)));
        CHECK(practiceBtn.right < octDown.left);
        CHECK(practiceBtn.left > hdr.left + 150.0f);

        // Strict top-to-bottom non-overlapping stack above piano
        CHECK(controlsCard.top > hdr.bottom);
        CHECK(staffCard.top > controlsCard.bottom);
        CHECK(staffCard.bottom < pl.pianoTopOffset());
        CHECK(piano.bounds().top >= pl.pianoTopOffset());
        CHECK(piano.bounds().bottom <= sz.h);
        CHECK(!piano.keys().empty());

        // C1 (step 7, Bass) and C6 (step 42, Treble) fit strictly inside staffCard
        const float c6Y = pl.diatonicStepToY(practice::Clef::Treble, 42);
        const float c1Y = pl.diatonicStepToY(practice::Clef::Bass, 7);
        CHECK(c6Y > pl.staffHeaderStripRect().bottom);
        CHECK(c1Y < staffCard.bottom);

        // Right-to-left scrolling geometry: as playheadBeat increases, note X strictly decreases
        const float xAtMinus2 = pl.beatToX(4.0, -2.0);
        const float xAt0 = pl.beatToX(4.0, 0.0);
        const float xAt4 = pl.beatToX(4.0, 4.0);
        CHECK(xAtMinus2 > xAt0);
        CHECK(xAt0 > xAt4);
        CHECK(std::fabs(xAt4 - pl.hitZoneX()) < 1e-4f);
    }
}

void testMainWindowRenderOnceInPracticeMode() {
    app::AppController ctrl(std::make_unique<SpySfizzAdapter>());
    gui::MainWindow win(ctrl, false);
    CHECK(win.create(L"\x0406Synthesia Practice Render Test", 1160, 720, false));
    CHECK(win.hwnd() != nullptr);

    RECT client{};
    GetClientRect(win.hwnd(), &client);
    SendMessageW(
        win.hwnd(),
        WM_SIZE,
        SIZE_RESTORED,
        MAKELPARAM(client.right - client.left, client.bottom - client.top));

    CHECK(win.renderOnce());

    // Enter Practice Mode via real Win32 mouse click on [Practice]
    winClickRectCenter(win, ctrl.practiceLayout().buttonRect(gui::PracticeLayout::ControlId::TogglePracticeMode));
    CHECK(ctrl.isPracticeMode());
    CHECK(win.renderOnce());

    // Configure F# key + RoyalRoadVariant so key signature sharps & accidentals render
    ctrl.practiceSession().setKeySelection(practice::KeySelection::FSharp);
    ctrl.practiceSession().setProgression(practice::ProgressionType::RoyalRoadVariant);
    ctrl.practiceSession().setMode(practice::PracticeModeKind::Wait);
    ctrl.practiceSession().restart(true);
    CHECK(win.renderOnce());

    // Advance until Wait pauses at target hit zone
    ctrl.updatePractice(5.0);
    CHECK(ctrl.practiceSession().isWaitingAtTarget());
    CHECK(win.renderOnce());

    // Satisfy first target event so Hit feedback renders
    const auto targets = ctrl.practiceSession().expectedTargetMidiNotes();
    CHECK(!targets.empty());
    for (int m : targets) {
        ctrl.practiceSession().onNoteOn(m);
    }
    CHECK(ctrl.practiceSession().feedback().kind == practice::FeedbackKind::Hit);
    CHECK(win.renderOnce());

    // Switch to Continuous and trigger Miss feedback render
    ctrl.practiceSession().setMode(practice::PracticeModeKind::Continuous);
    ctrl.practiceSession().restart(true);
    ctrl.updatePractice(5.0);
    CHECK(ctrl.practiceSession().stats().missCount > 0);
    CHECK(win.renderOnce());

    // Open Key dropdown and render overlay menu
    winClickRectCenter(win, ctrl.practiceLayout().buttonRect(gui::PracticeLayout::ControlId::KeyDropdown));
    CHECK(ctrl.practiceLayout().openDropdown() == gui::PracticeLayout::DropdownKind::Key);
    CHECK(ctrl.practiceLayout().dropdownItemCount() == 13);
    CHECK(win.renderOnce());

    win.destroy();
    CHECK(win.hwnd() == nullptr);
}

void testEndToEndWin32WaitAndContinuousGameplay() {
    auto spyPtr = std::make_unique<SpySfizzAdapter>();
    SpySfizzAdapter* spy = spyPtr.get();
    app::AppController ctrl(std::move(spyPtr));
    gui::MainWindow win(ctrl, false);

    CHECK(win.create(L"\x0406Synthesia Practice E2E Test", 1160, 720, false));
    RECT client{};
    GetClientRect(win.hwnd(), &client);
    SendMessageW(
        win.hwnd(),
        WM_SIZE,
        SIZE_RESTORED,
        MAKELPARAM(client.right - client.left, client.bottom - client.top));

    // Toggle Practice Mode ON via Win32 click
    winClickRectCenter(win, ctrl.practiceLayout().buttonRect(gui::PracticeLayout::ControlId::TogglePracticeMode));
    CHECK(ctrl.isPracticeMode());

    // Select deterministic C major, SingleNotePlusBass, 4/4, RoyalRoadVariant, Wait mode, 90 BPM
    ctrl.practiceSession().setMode(practice::PracticeModeKind::Wait);
    ctrl.practiceSession().setBpm(90);
    ctrl.practiceSession().setDifficulty(practice::PracticeDifficulty::SingleNotePlusBass);
    ctrl.practiceSession().setTimeSignature(practice::TimeSignatureKind::FourFour);
    ctrl.practiceSession().setKeySelection(practice::KeySelection::C);
    ctrl.practiceSession().setProgression(practice::ProgressionType::RoyalRoadVariant);
    ctrl.practiceSession().restart(true);

    // Verify WM_TIMER message advances playheadBeat in Practice Mode
    const double beatBeforeTimer = ctrl.practiceSession().playheadBeat();
    Sleep(25);
    SendMessageW(win.hwnd(), WM_TIMER, 1, 0);
    CHECK(ctrl.practiceSession().playheadBeat() > beatBeforeTimer);

    // Advance into Wait pause at event 0 (beatStart == 0.0)
    ctrl.updatePractice(5.0);
    CHECK(ctrl.practiceSession().isWaitingAtTarget());
    CHECK(std::fabs(ctrl.practiceSession().playheadBeat() - ctrl.practiceSession().exercise().events[0].beatStart) < 1e-6);

    const auto targetNotes = ctrl.practiceSession().expectedTargetMidiNotes();
    CHECK(targetNotes.size() >= 2u);

    const int baseMidi = (ctrl.baseOctave() + 1) * 12;
    const int note0 = targetNotes[0];
    const int note1 = targetNotes[1];
    const uint32_t vk0 = virtualKeyForOffset(note0 - baseMidi);
    CHECK(vk0 != 0);

    // Play note 0 via Win32 WM_KEYDOWN
    SendMessageW(win.hwnd(), WM_KEYDOWN, vk0, 1);
    CHECK(ctrl.practiceSession().isWaitingAtTarget()); // Still waiting for note 1
    CHECK(ctrl.practiceSession().stats().hitCount == 0);

    // Play note 1 via Win32 WM_LBUTTONDOWN on the piano key
    const auto key1Rect = ctrl.pianoLayout().keyRectForMidi(note1);
    CHECK(key1Rect.has_value());
    const float clickY = key1Rect->isBlack
        ? 0.5f * (key1Rect->top + key1Rect->bottom)
        : (key1Rect->bottom - 18.0f);
    const POINT pt1 = win.dipToClientPixels(0.5f * (key1Rect->left + key1Rect->right), clickY);
    SendMessageW(win.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(pt1.x, pt1.y));

    // Wait-mode target should now register HIT and resume scrolling
    CHECK(!ctrl.practiceSession().isWaitingAtTarget());
    CHECK(ctrl.practiceSession().stats().hitCount == 1);
    CHECK(ctrl.practiceSession().feedback().kind == practice::FeedbackKind::Hit);

    // Audio must flow through SPSC -> SpySfizzAdapter
    std::vector<float> audio(1024 * 2, 0.0f);
    ctrl.pianoEngine().renderStereo(audio.data(), 1024);
    CHECK(spy->noteOnCalls() >= 2);
    CHECK(computeRms(audio) > 0.005f);

    // Release inputs cleanly
    SendMessageW(win.hwnd(), WM_LBUTTONUP, 0, MAKELPARAM(pt1.x, pt1.y));
    SendMessageW(win.hwnd(), WM_KEYUP, vk0, 1);
    std::vector<float> releaseBuf(512 * 2, 0.0f);
    ctrl.pianoEngine().renderStereo(releaseBuf.data(), 512);
    CHECK(ctrl.pianoEngine().activeVoiceCount() == 0);

    // Confirm scrolling resumed after Wait hit
    const double beatAfterHit = ctrl.practiceSession().playheadBeat();
    ctrl.updatePractice(0.1);
    CHECK(ctrl.practiceSession().playheadBeat() > beatAfterHit);

    // Switch to Continuous (Non-Waiting) mode via UI button click & Restart
    winClickRectCenter(win, ctrl.practiceLayout().buttonRect(gui::PracticeLayout::ControlId::ModeWaitToggle));
    CHECK(ctrl.practiceSession().config().mode == practice::PracticeModeKind::Continuous);
    winClickRectCenter(win, ctrl.practiceLayout().buttonRect(gui::PracticeLayout::ControlId::Restart));
    CHECK(ctrl.practiceSession().stats().hitCount == 0);
    CHECK(ctrl.practiceSession().stats().missCount == 0);

    // Scroll to event 0 beatStart in Continuous mode (lead-in is 2.0 beats; at 90 BPM -> 1.5 beats/sec)
    const double ev0Beat = ctrl.practiceSession().exercise().events[0].beatStart;
    const double beatsPerSec = 90.0 / 60.0;
    const double dtToEv0 = (ev0Beat - ctrl.practiceSession().playheadBeat()) / beatsPerSec;
    ctrl.updatePractice(dtToEv0);

    // Hit event 0 via WM_KEYDOWN
    const auto contTargets = ctrl.practiceSession().expectedTargetMidiNotes();
    std::vector<uint32_t> pressedVks;
    for (int m : contTargets) {
        const uint32_t vk = virtualKeyForOffset(m - baseMidi);
        CHECK(vk != 0);
        SendMessageW(win.hwnd(), WM_KEYDOWN, vk, 1);
        pressedVks.push_back(vk);
    }
    for (uint32_t vk : pressedVks) {
        SendMessageW(win.hwnd(), WM_KEYUP, vk, 1);
    }
    CHECK(ctrl.practiceSession().stats().hitCount == 1);
    CHECK(ctrl.practiceSession().stats().missCount == 0);

    // Let event 1 scroll past hit window unplayed -> must register Miss
    const double ev1Beat = ctrl.practiceSession().exercise().events[1].beatStart;
    const double dtPastEv1 =
        (ev1Beat + ctrl.practiceSession().hitWindowBeats() + 0.08 - ctrl.practiceSession().playheadBeat()) / beatsPerSec;
    ctrl.updatePractice(dtPastEv1);
    CHECK(ctrl.practiceSession().stats().missCount == 1);
    CHECK(ctrl.practiceSession().feedback().kind == practice::FeedbackKind::Miss);

    win.destroy();
    CHECK(win.hwnd() == nullptr);
}

} // namespace

int main() {
    testPracticeToggleAndFreePlayPreservation();
    testPracticeControlsAndDropdowns();
    testLayoutNonOverlapAndScrolling();
    testMainWindowRenderOnceInPracticeMode();
    testEndToEndWin32WaitAndContinuousGameplay();

    if (gFailures == 0) {
        std::printf("[PASS] All practice GUI & integration tests passed.\n");
        return 0;
    }
    std::fprintf(stderr, "[FAIL] %d check(s) failed.\n", gFailures);
    return 1;
}
