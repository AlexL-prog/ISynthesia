#include "gui/PracticeLayout.h"

#include <algorithm>
#include <cmath>

namespace isynth::gui {

void PracticeLayout::layout(float width, float height, const ControlPanelLayout& controlPanel, bool practiceMode) {
    const float w = std::max(640.0f, width);
    const float h = std::max(440.0f, height);

    const RectF octDown = controlPanel.buttonRect(ControlPanelLayout::ButtonId::OctaveDown);
    buttons_[static_cast<size_t>(ControlId::TogglePracticeMode)] = RectF{
        octDown.left - 114.0f,
        octDown.top,
        octDown.left - 10.0f,
        octDown.bottom
    };

    if (!practiceMode) {
        for (size_t i = 1; i < kControlCount; ++i) {
            buttons_[i] = RectF{};
        }
        practiceControlsRect_ = RectF{};
        grandStaffRect_ = RectF{};
        bpmValueRect_ = RectF{};
        volumeLabelRect_ = RectF{};
        volumeValueRect_ = RectF{};
        staffHeaderStripRect_ = RectF{};
        clefHeaderRect_ = RectF{};
        timelineClipRect_ = RectF{};
        hitZoneRect_ = RectF{};
        pianoTopOffset_ = controlPanel.pianoTopOffset();
        openDropdown_ = DropdownKind::None;
        updateDropdownGeometry();
        return;
    }

    const float t = std::clamp((h - 520.0f) / 200.0f, 0.0f, 1.0f);
    const float wScale = std::clamp((w - 800.0f) / 360.0f, 0.0f, 1.0f);

    const RectF hdr = controlPanel.headerRect();
    const float padX = hdr.left;
    const float rightEdge = hdr.right;

    // Practice controls card below headerRect
    const float gap1 = 6.0f + 2.0f * t;
    const float controlsTop = hdr.bottom + gap1;
    const float controlsH = 56.0f + 12.0f * t;
    practiceControlsRect_ = RectF{padX, controlsTop, rightEdge, controlsTop + controlsH};

    // Two clean compact rows inside practiceControlsRect_ so all controls fit with zero overlap at 800..1600px
    const float padInX = 10.0f;
    const float padInY = 4.0f + 1.0f * t;
    const float rowGap = 4.0f;
    const float rowH = (controlsH - 2.0f * padInY - rowGap) * 0.5f;
    const float row1Top = controlsTop + padInY;
    const float row1Bot = row1Top + rowH;
    const float row2Top = row1Bot + rowGap;
    const float row2Bot = row2Top + rowH;

    const float leftX = padX + padInX;
    const float rightX = rightEdge - padInX;
    const float usableW = std::max(300.0f, rightX - leftX);

    // Row 1: [Mode]  [-] [90 BPM] [+]  [Difficulty v]  [Time v]  [Key v]
    {
        const float gap = 8.0f;
        const float modeW = 108.0f + 12.0f * wScale;
        const float bpmBtnW = 26.0f;
        const float bpmValW = 60.0f;
        const float timeW = 92.0f + 12.0f * wScale;
        const float keyW = 108.0f + 16.0f * wScale;

        const float fixedW = modeW + gap + (bpmBtnW + 2.0f + bpmValW + 2.0f + bpmBtnW) + gap + gap + timeW + gap + keyW;
        const float diffW = std::clamp(usableW - fixedW, 120.0f, 320.0f);

        float x = leftX;
        buttons_[static_cast<size_t>(ControlId::ModeWaitToggle)] = RectF{x, row1Top, x + modeW, row1Bot};
        x += modeW + gap;

        buttons_[static_cast<size_t>(ControlId::BpmDown)] = RectF{x, row1Top, x + bpmBtnW, row1Bot};
        x += bpmBtnW + 2.0f;

        bpmValueRect_ = RectF{x, row1Top, x + bpmValW, row1Bot};
        x += bpmValW + 2.0f;

        buttons_[static_cast<size_t>(ControlId::BpmUp)] = RectF{x, row1Top, x + bpmBtnW, row1Bot};
        x += bpmBtnW + gap;

        buttons_[static_cast<size_t>(ControlId::DifficultyDropdown)] = RectF{x, row1Top, x + diffW, row1Bot};
        x += diffW + gap;

        buttons_[static_cast<size_t>(ControlId::TimeSigDropdown)] = RectF{x, row1Top, x + timeW, row1Bot};
        x += timeW + gap;

        buttons_[static_cast<size_t>(ControlId::KeyDropdown)] = RectF{x, row1Top, std::min(rightX, x + keyW), row1Bot};
    }

    // Row 2: [Progression v]  [Play/Pause]  [Restart]        Vol [-] [80%] [+]
    {
        const float gap = 8.0f;
        const float progW = 228.0f + 48.0f * wScale;
        const float playW = 84.0f + 10.0f * wScale;
        const float restartW = 84.0f + 10.0f * wScale;

        const float volBtnW = 26.0f;
        const float volValW = 44.0f;
        const float volLabelW = 30.0f;

        float vx = rightX;
        buttons_[static_cast<size_t>(ControlId::VolumeUp)] = RectF{vx - volBtnW, row2Top, vx, row2Bot};
        vx -= (volBtnW + 2.0f);

        volumeValueRect_ = RectF{vx - volValW, row2Top, vx, row2Bot};
        vx -= (volValW + 2.0f);

        buttons_[static_cast<size_t>(ControlId::VolumeDown)] = RectF{vx - volBtnW, row2Top, vx, row2Bot};
        vx -= (volBtnW + 4.0f);

        volumeLabelRect_ = RectF{vx - volLabelW, row2Top, vx, row2Bot};

        float x = leftX;
        const float maxLeftEnd = volumeLabelRect_.left - gap;
        const float clampedProgW = std::min(progW, std::max(120.0f, maxLeftEnd - playW - restartW - 2.0f * gap));
        buttons_[static_cast<size_t>(ControlId::ProgressionDropdown)] = RectF{x, row2Top, x + clampedProgW, row2Bot};
        x += clampedProgW + gap;

        buttons_[static_cast<size_t>(ControlId::PlayPause)] = RectF{x, row2Top, x + playW, row2Bot};
        x += playW + gap;

        buttons_[static_cast<size_t>(ControlId::Restart)] = RectF{x, row2Top, std::min(maxLeftEnd, x + restartW), row2Bot};
    }

    // Grand staff card below practiceControlsRect_
    const float gap2 = 6.0f + 2.0f * t;
    const float staffTop = practiceControlsRect_.bottom + gap2;
    const float staffH = 186.0f + 62.0f * t;
    grandStaffRect_ = RectF{padX, staffTop, rightEdge, staffTop + staffH};

    const float gap3 = 8.0f + 2.0f * t;
    pianoTopOffset_ = grandStaffRect_.bottom + gap3;

    // Grand staff internal geometry (22.0 * spacing asymmetric vertical budget)
    const float headerStripH = 24.0f + 2.0f * t;
    staffHeaderStripRect_ = RectF{
        grandStaffRect_.left,
        grandStaffRect_.top,
        grandStaffRect_.right,
        grandStaffRect_.top + headerStripH
    };

    const float staffAreaTop = staffHeaderStripRect_.bottom;
    const float staffAreaH = grandStaffRect_.bottom - staffAreaTop;
    staffLineSpacing_ = std::clamp(staffAreaH / 22.0f, 7.2f, 10.5f);

    const float usedStaffH = 22.0f * staffLineSpacing_;
    const float extraPad = std::max(0.0f, (staffAreaH - usedStaffH) * 0.5f);

    trebleTopY_ = staffAreaTop + extraPad + 3.0f * staffLineSpacing_;
    trebleBottomY_ = trebleTopY_ + 4.0f * staffLineSpacing_;
    bassTopY_ = trebleBottomY_ + 5.0f * staffLineSpacing_;
    bassBottomY_ = bassTopY_ + 4.0f * staffLineSpacing_;

    const float clefHeaderW = 136.0f;
    clefHeaderRect_ = RectF{
        grandStaffRect_.left,
        staffAreaTop,
        grandStaffRect_.left + clefHeaderW,
        grandStaffRect_.bottom
    };

    timelineClipRect_ = RectF{
        clefHeaderRect_.right,
        staffAreaTop,
        grandStaffRect_.right - 14.0f,
        grandStaffRect_.bottom
    };

    hitZoneX_ = timelineClipRect_.left + 38.0f;
    hitZoneRect_ = RectF{
        hitZoneX_ - 14.0f,
        trebleTopY_ - staffLineSpacing_,
        hitZoneX_ + 14.0f,
        bassBottomY_ + staffLineSpacing_
    };

    pixelsPerBeat_ = std::clamp((timelineClipRect_.width() - 48.0f) / 8.0f, 64.0f, 96.0f);

    updateDropdownGeometry();
}

RectF PracticeLayout::practiceToggleRect() const {
    return buttons_[static_cast<size_t>(ControlId::TogglePracticeMode)];
}

RectF PracticeLayout::buttonRect(ControlId id) const {
    const size_t idx = static_cast<size_t>(id);
    if (idx >= kControlCount) {
        return RectF{};
    }
    return buttons_[idx];
}

RectF PracticeLayout::practiceControlsRect() const {
    return practiceControlsRect_;
}

RectF PracticeLayout::grandStaffRect() const {
    return grandStaffRect_;
}

float PracticeLayout::pianoTopOffset() const {
    return pianoTopOffset_;
}

RectF PracticeLayout::bpmValueRect() const {
    return bpmValueRect_;
}

RectF PracticeLayout::volumeLabelRect() const {
    return volumeLabelRect_;
}

RectF PracticeLayout::volumeValueRect() const {
    return volumeValueRect_;
}

RectF PracticeLayout::staffHeaderStripRect() const {
    return staffHeaderStripRect_;
}

RectF PracticeLayout::clefHeaderRect() const {
    return clefHeaderRect_;
}

RectF PracticeLayout::timelineClipRect() const {
    return timelineClipRect_;
}

float PracticeLayout::staffLineSpacing() const {
    return staffLineSpacing_;
}

float PracticeLayout::trebleTopY() const {
    return trebleTopY_;
}

float PracticeLayout::trebleBottomY() const {
    return trebleBottomY_;
}

float PracticeLayout::bassTopY() const {
    return bassTopY_;
}

float PracticeLayout::bassBottomY() const {
    return bassBottomY_;
}

float PracticeLayout::hitZoneX() const {
    return hitZoneX_;
}

RectF PracticeLayout::hitZoneRect() const {
    return hitZoneRect_;
}

float PracticeLayout::pixelsPerBeat() const {
    return pixelsPerBeat_;
}

float PracticeLayout::beatToX(double beat, double playheadBeat) const {
    return hitZoneX_ + static_cast<float>((beat - playheadBeat) * static_cast<double>(pixelsPerBeat_));
}

float PracticeLayout::diatonicStepToY(practice::Clef clef, int diatonicStep) const {
    const float halfSpace = 0.5f * staffLineSpacing_;
    if (clef == practice::Clef::Treble) {
        // E4 (step 30) sits on trebleBottomY_
        return trebleBottomY_ - static_cast<float>(diatonicStep - 30) * halfSpace;
    }
    // G2 (step 18) sits on bassBottomY_
    return bassBottomY_ - static_cast<float>(diatonicStep - 18) * halfSpace;
}

PracticeLayout::DropdownKind PracticeLayout::openDropdown() const {
    return openDropdown_;
}

void PracticeLayout::setOpenDropdown(DropdownKind kind) {
    openDropdown_ = kind;
    updateDropdownGeometry();
}

void PracticeLayout::toggleDropdown(DropdownKind kind) {
    if (openDropdown_ == kind) {
        openDropdown_ = DropdownKind::None;
    } else {
        openDropdown_ = kind;
    }
    updateDropdownGeometry();
}

void PracticeLayout::closeDropdown() {
    openDropdown_ = DropdownKind::None;
    updateDropdownGeometry();
}

int PracticeLayout::dropdownItemCount() const {
    switch (openDropdown_) {
    case DropdownKind::Difficulty:
        return static_cast<int>(practice::PracticeDifficulty::Count);
    case DropdownKind::TimeSignature:
        return static_cast<int>(practice::TimeSignatureKind::Count);
    case DropdownKind::Key:
        return static_cast<int>(practice::KeySelection::Count);
    case DropdownKind::Progression:
        return static_cast<int>(practice::ProgressionType::Count);
    case DropdownKind::None:
    default:
        return 0;
    }
}

const char* PracticeLayout::dropdownItemLabel(int index) const {
    const int count = dropdownItemCount();
    if (index < 0 || index >= count) {
        return "";
    }
    switch (openDropdown_) {
    case DropdownKind::Difficulty:
        return practice::difficultyLabel(static_cast<practice::PracticeDifficulty>(index));
    case DropdownKind::TimeSignature:
        return practice::timeSignatureLabel(static_cast<practice::TimeSignatureKind>(index));
    case DropdownKind::Key:
        return practice::keySelectionLabel(static_cast<practice::KeySelection>(index));
    case DropdownKind::Progression:
        return practice::progressionLabel(static_cast<practice::ProgressionType>(index));
    case DropdownKind::None:
    default:
        return "";
    }
}

RectF PracticeLayout::dropdownPanelRect() const {
    return dropdownPanelRect_;
}

std::vector<RectF> PracticeLayout::dropdownItemRects() const {
    return dropdownItemRects_;
}

int PracticeLayout::hitTestDropdown(float x, float y) const {
    if (openDropdown_ == DropdownKind::None) {
        return -1;
    }
    for (size_t i = 0; i < dropdownItemRects_.size(); ++i) {
        if (dropdownItemRects_[i].contains(x, y)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

PracticeLayout::DropdownKind PracticeLayout::dropdownForControl(ControlId id) {
    switch (id) {
    case ControlId::DifficultyDropdown:  return DropdownKind::Difficulty;
    case ControlId::TimeSigDropdown:     return DropdownKind::TimeSignature;
    case ControlId::KeyDropdown:         return DropdownKind::Key;
    case ControlId::ProgressionDropdown: return DropdownKind::Progression;
    default:                             return DropdownKind::None;
    }
}

std::optional<PracticeLayout::ControlId> PracticeLayout::hitTest(float x, float y, bool practiceMode) const {
    if (buttons_[static_cast<size_t>(ControlId::TogglePracticeMode)].contains(x, y)) {
        return ControlId::TogglePracticeMode;
    }
    if (!practiceMode) {
        return std::nullopt;
    }
    for (size_t i = 1; i < kControlCount; ++i) {
        if (buttons_[i].contains(x, y)) {
            return static_cast<ControlId>(i);
        }
    }
    return std::nullopt;
}

void PracticeLayout::updateDropdownGeometry() {
    dropdownItemRects_.clear();
    dropdownPanelRect_ = RectF{};

    const int count = dropdownItemCount();
    if (count <= 0) {
        return;
    }

    ControlId triggerId = ControlId::DifficultyDropdown;
    float minWidth = 140.0f;
    switch (openDropdown_) {
    case DropdownKind::Difficulty:
        triggerId = ControlId::DifficultyDropdown;
        minWidth = 230.0f;
        break;
    case DropdownKind::TimeSignature:
        triggerId = ControlId::TimeSigDropdown;
        minWidth = 104.0f;
        break;
    case DropdownKind::Key:
        triggerId = ControlId::KeyDropdown;
        minWidth = 114.0f;
        break;
    case DropdownKind::Progression:
        triggerId = ControlId::ProgressionDropdown;
        minWidth = 210.0f;
        break;
    case DropdownKind::None:
    default:
        return;
    }

    const RectF trigger = buttonRect(triggerId);
    if (trigger.width() <= 0.0f || trigger.height() <= 0.0f) {
        return;
    }

    const float panelW = std::max(trigger.width(), minWidth);
    const float maxRight = (practiceControlsRect_.width() > 0.0f)
        ? practiceControlsRect_.right
        : (trigger.left + panelW);
    const float panelLeft = std::max(practiceControlsRect_.left, std::min(trigger.left, maxRight - panelW));
    const float panelRight = panelLeft + panelW;

    const float itemH = (count > 8) ? 21.0f : 24.0f;
    const float padY = 4.0f;
    const float panelTop = trigger.bottom + 3.0f;
    const float panelH = padY * 2.0f + static_cast<float>(count) * itemH;

    dropdownPanelRect_ = RectF{panelLeft, panelTop, panelRight, panelTop + panelH};
    dropdownItemRects_.reserve(static_cast<size_t>(count));

    for (int i = 0; i < count; ++i) {
        const float iy0 = panelTop + padY + static_cast<float>(i) * itemH;
        dropdownItemRects_.push_back(RectF{panelLeft + 4.0f, iy0, panelRight - 4.0f, iy0 + itemH});
    }
}

} // namespace isynth::gui
