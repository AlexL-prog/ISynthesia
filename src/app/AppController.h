#pragma once

#include "audio/AudioBackend.h"
#include "chord/ChordRecognizer.h"
#include "chord/ChordTypes.h"
#include "dsp/PianoEngine.h"
#include "dsp/SfizzAdapter.h"
#include "dsp/SynthTypes.h"
#include "gui/ControlPanelLayout.h"
#include "gui/PianoLayout.h"
#include "gui/PracticeLayout.h"
#include "input/KeyboardPianoController.h"
#include "practice/PracticeSession.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace isynth::app {

class AppController {
public:
    enum class MouseDragMode : uint8_t {
        None = 0,
        PianoKey,
        Slider,
        Button
    };

    explicit AppController(bool autoLoadInstrument = true);
    explicit AppController(std::unique_ptr<dsp::ISfizzAdapter> sfizzAdapter);
    ~AppController();

    AppController(const AppController&) = delete;
    AppController& operator=(const AppController&) = delete;

    static std::wstring locateDefaultSfzPath();
    bool loadDefaultInstrument();
    bool loadInstrumentWide(const std::wstring& sfzPath);
    bool isInstrumentLoaded() const;
    std::string instrumentStatusText() const;

    bool startAudio();
    void stopAudio();
    std::string audioStatusText() const;
    uint32_t audioBufferFrames() const;
    uint32_t requestedAudioBufferFrames() const;
    std::string audioBackendName() const;
    uint32_t audioSampleRate() const;

    bool handleKeyDown(uint32_t vk, bool isRepeat);
    bool handleKeyUp(uint32_t vk);

    void handleMouseDown(float x, float y);
    void handleMouseMove(float x, float y, bool leftButtonDown);
    void handleMouseUp(float x, float y);
    void handleFocusLost();

    void resize(float width, float height);

    void setPianoParams(const dsp::PianoParams& params);
    dsp::PianoParams pianoParams() const;

    chord::ChordAnalysis chordAnalysis() const;
    std::vector<int> activeNotes() const;
    int baseOctave() const;
    void panic();

    dsp::PianoEngine& pianoEngine();
    const dsp::PianoEngine& pianoEngine() const;
    const gui::PianoLayout& pianoLayout() const;
    const gui::ControlPanelLayout& controlPanelLayout() const;
    MouseDragMode mouseDragMode() const;

    bool isPracticeMode() const;
    void setPracticeMode(bool enabled);
    void updatePractice(double dtSeconds);
    practice::PracticeSession& practiceSession();
    const practice::PracticeSession& practiceSession() const;
    const gui::PracticeLayout& practiceLayout() const;

private:
    void applySliderValue(gui::ControlPanelLayout::SliderId id, float value);
    void handleButtonAction(gui::ControlPanelLayout::ButtonId id);
    void handlePracticeAction(gui::PracticeLayout::ControlId id);
    void applyDropdownSelection(gui::PracticeLayout::DropdownKind kind, int index);
    void relayoutPiano();

    dsp::PianoEngine pianoEngine_;
    chord::ChordRecognizer chordRecognizer_;
    input::KeyboardPianoController keyboardController_;
    gui::PianoLayout pianoLayout_;
    gui::ControlPanelLayout controlPanelLayout_;
    gui::PracticeLayout practiceLayout_;
    practice::PracticeSession practiceSession_;
    std::unique_ptr<audio::AudioBackend> audio_;

    bool practiceMode_ = false;
    float viewportWidth_ = 1160.0f;
    float viewportHeight_ = 720.0f;
    MouseDragMode dragMode_ = MouseDragMode::None;
    gui::ControlPanelLayout::SliderId activeSlider_ = gui::ControlPanelLayout::SliderId::MasterGain;
    std::string lastLoadFailureText_;
};

} // namespace isynth::app
