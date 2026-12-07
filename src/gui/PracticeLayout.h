#pragma once

#include "gui/ControlPanelLayout.h"
#include "gui/PianoLayout.h"
#include "practice/PracticeTypes.h"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace isynth::gui {

class PracticeLayout {
public:
    enum class ControlId : uint8_t {
        TogglePracticeMode = 0, // Header button: switches Free Play <-> Practice Mode
        ModeWaitToggle,         // Wait Mode vs Continuous (Non-Wait)
        BpmDown,                // -5 BPM
        BpmUp,                  // +5 BPM
        DifficultyDropdown,     // Opens 4-difficulty selector
        TimeSigDropdown,        // Opens time signature selector
        KeyDropdown,            // Opens key selector ("Random" at index 0, then 12 keys)
        ProgressionDropdown,    // Opens progression selector
        PlayPause,              // Start / Pause scrolling
        Restart,                // Restart exercise & reset counters
        VolumeDown,             // -10% master gain while in Practice mode
        VolumeUp,               // +10% master gain while in Practice mode
        Count
    };

    enum class DropdownKind : uint8_t {
        None = 0,
        Difficulty,
        TimeSignature,
        Key,
        Progression
    };

    void layout(float width, float height, const ControlPanelLayout& controlPanel, bool practiceMode);

    RectF practiceToggleRect() const;
    RectF buttonRect(ControlId id) const;
    RectF practiceControlsRect() const;
    RectF grandStaffRect() const;
    float pianoTopOffset() const;

    RectF bpmValueRect() const;
    RectF volumeLabelRect() const;
    RectF volumeValueRect() const;

    // Grand staff internal geometry
    RectF staffHeaderStripRect() const;
    RectF clefHeaderRect() const;
    RectF timelineClipRect() const;
    float staffLineSpacing() const;
    float trebleTopY() const;
    float trebleBottomY() const;
    float bassTopY() const;
    float bassBottomY() const;
    float hitZoneX() const;
    RectF hitZoneRect() const;
    float pixelsPerBeat() const;

    float beatToX(double beat, double playheadBeat) const;
    float diatonicStepToY(practice::Clef clef, int diatonicStep) const;

    // Dropdown state & geometry
    DropdownKind openDropdown() const;
    void setOpenDropdown(DropdownKind kind);
    void toggleDropdown(DropdownKind kind);
    void closeDropdown();

    int dropdownItemCount() const;
    const char* dropdownItemLabel(int index) const;
    RectF dropdownPanelRect() const;
    std::vector<RectF> dropdownItemRects() const;
    int hitTestDropdown(float x, float y) const;

    static DropdownKind dropdownForControl(ControlId id);

    std::optional<ControlId> hitTest(float x, float y, bool practiceMode) const;

private:
    static constexpr size_t kControlCount = static_cast<size_t>(ControlId::Count);

    void updateDropdownGeometry();

    std::array<RectF, kControlCount> buttons_{};
    RectF practiceControlsRect_{};
    RectF grandStaffRect_{};
    float pianoTopOffset_ = 300.0f;

    RectF bpmValueRect_{};
    RectF volumeLabelRect_{};
    RectF volumeValueRect_{};

    RectF staffHeaderStripRect_{};
    RectF clefHeaderRect_{};
    RectF timelineClipRect_{};
    float staffLineSpacing_ = 8.0f;
    float trebleTopY_ = 0.0f;
    float trebleBottomY_ = 0.0f;
    float bassTopY_ = 0.0f;
    float bassBottomY_ = 0.0f;
    float hitZoneX_ = 0.0f;
    RectF hitZoneRect_{};
    float pixelsPerBeat_ = 76.0f;

    DropdownKind openDropdown_ = DropdownKind::None;
    RectF dropdownPanelRect_{};
    std::vector<RectF> dropdownItemRects_;
};

} // namespace isynth::gui
