#include "gui/ControlPanelLayout.h"

#include <algorithm>
#include <cmath>

namespace isynth::gui {

namespace {

inline float clamp01(float v) {
    if (!std::isfinite(v)) {
        return 0.0f;
    }
    return std::max(0.0f, std::min(v, 1.0f));
}

struct SliderRange {
    float minVal;
    float maxVal;
    bool isLog;
};

SliderRange rangeForSlider(ControlPanelLayout::SliderId id) {
    using S = ControlPanelLayout::SliderId;
    switch (id) {
    case S::MasterGain: return {0.0f, 1.0f, false};
    case S::Count:      break;
    }
    return {0.0f, 1.0f, false};
}

} // namespace

void ControlPanelLayout::layout(float width, float height) {
    const float w = std::max(640.0f, width);
    const float h = std::max(440.0f, height);

    const float padX = 16.0f;
    const float innerW = w - padX * 2.0f;

    // Adapt vertical chrome if window is compact so piano always gets generous height
    const float scaleY = std::max(0.78f, std::min(1.0f, (h - 140.0f) / 560.0f));

    const float topY = 12.0f;
    const float headerH = 42.0f * scaleY + 4.0f * (1.0f - scaleY);
    headerRect_ = RectF{padX, topY, padX + innerW, topY + headerH};

    // Header buttons on the right: [Oct-] [Octave label gap] [Oct+] [Panic]
    const float btnH = std::max(26.0f, headerH - 10.0f);
    const float btnY = topY + (headerH - btnH) * 0.5f;
    const float panicW = 92.0f;
    const float octBtnW = 54.0f;
    const float octBadgeW = 72.0f;

    const float panicX1 = padX + innerW - 8.0f;
    const float panicX0 = panicX1 - panicW;
    buttons_[static_cast<size_t>(ButtonId::Panic)] = RectF{panicX0, btnY, panicX1, btnY + btnH};

    const float octUpX1 = panicX0 - 12.0f;
    const float octUpX0 = octUpX1 - octBtnW;
    buttons_[static_cast<size_t>(ButtonId::OctaveUp)] = RectF{octUpX0, btnY, octUpX1, btnY + btnH};

    const float octDownX1 = octUpX0 - octBadgeW;
    const float octDownX0 = octDownX1 - octBtnW;
    buttons_[static_cast<size_t>(ButtonId::OctaveDown)] = RectF{octDownX0, btnY, octDownX1, btnY + btnH};

    // Chord display card
    const float chordY0 = headerRect_.bottom + 10.0f * scaleY;
    const float chordH = 128.0f * scaleY;
    chordRect_ = RectF{padX, chordY0, padX + innerW, chordY0 + chordH};

    // Compact Piano & Master bar above the 3-octave piano
    const float masterY0 = chordRect_.bottom + 10.0f * scaleY;
    const float masterH = std::max(64.0f, 76.0f * scaleY);
    masterCardRect_ = RectF{padX, masterY0, padX + innerW, masterY0 + masterH};

    // MasterGain slider occupies the right section of masterCardRect_
    {
        const float sliderRegionLeft = masterCardRect_.left + masterCardRect_.width() * 0.56f;
        const float cardPadLeft = 14.0f;
        const float cardPadRight = 14.0f;
        const float labelW = 44.0f;
        const float valueGap = 18.0f;
        const float valueTextW = 38.0f;
        const float labelLeft = sliderRegionLeft + cardPadLeft;
        const float trackX0 = sliderRegionLeft + 70.0f;
        const float trackX1 = std::max(trackX0 + 60.0f, masterCardRect_.right - cardPadRight - valueTextW - valueGap);
        const float cy = masterCardRect_.top + masterH * 0.56f;
        const float trackH = 6.0f;
        const float textHalfH = 11.0f;
        const float valueLeft = trackX1 + valueGap;

        const size_t idx = static_cast<size_t>(SliderId::MasterGain);
        sliderLabels_[idx] = RectF{labelLeft, cy - textHalfH, labelLeft + labelW, cy + textHalfH};
        sliderTracks_[idx] = RectF{trackX0, cy - trackH * 0.5f, trackX1, cy + trackH * 0.5f};
        sliderValues_[idx] = RectF{valueLeft, cy - textHalfH, valueLeft + valueTextW, cy + textHalfH};
        sliderHitRects_[idx] = RectF{
            trackX0 - 8.0f,
            std::max(masterCardRect_.top + 4.0f, cy - 18.0f),
            trackX1 + 8.0f,
            std::min(masterCardRect_.bottom - 4.0f, cy + 18.0f)};
    }

    pianoTopOffset_ = masterY0 + masterH + 12.0f * scaleY;
}

float ControlPanelLayout::pianoTopOffset() const {
    return pianoTopOffset_;
}

RectF ControlPanelLayout::headerRect() const {
    return headerRect_;
}

RectF ControlPanelLayout::chordDisplayRect() const {
    return chordRect_;
}

RectF ControlPanelLayout::masterCardRect() const {
    return masterCardRect_;
}

RectF ControlPanelLayout::sliderLabelRect(SliderId id) const {
    const size_t idx = static_cast<size_t>(id);
    if (idx >= kSliderCount) {
        return RectF{};
    }
    return sliderLabels_[idx];
}

RectF ControlPanelLayout::sliderTrackRect(SliderId id) const {
    const size_t idx = static_cast<size_t>(id);
    if (idx >= kSliderCount) {
        return RectF{};
    }
    return sliderTracks_[idx];
}

RectF ControlPanelLayout::sliderValueRect(SliderId id) const {
    const size_t idx = static_cast<size_t>(id);
    if (idx >= kSliderCount) {
        return RectF{};
    }
    return sliderValues_[idx];
}

RectF ControlPanelLayout::buttonRect(ButtonId id) const {
    const size_t idx = static_cast<size_t>(id);
    if (idx >= kButtonCount) {
        return RectF{};
    }
    return buttons_[idx];
}

ControlPanelLayout::ControlHit ControlPanelLayout::hitTest(float x, float y) const {
    for (size_t i = 0; i < kButtonCount; ++i) {
        if (buttons_[i].contains(x, y)) {
            ControlHit hit;
            hit.kind = ControlHit::Kind::Button;
            hit.button = static_cast<ButtonId>(i);
            return hit;
        }
    }
    for (size_t i = 0; i < kSliderCount; ++i) {
        if (sliderHitRects_[i].contains(x, y)) {
            ControlHit hit;
            hit.kind = ControlHit::Kind::Slider;
            hit.slider = static_cast<SliderId>(i);
            return hit;
        }
    }
    return ControlHit{};
}

float ControlPanelLayout::sliderValueFromX(SliderId id, float x) const {
    return sliderValueFromTrackX(id, x, sliderTrackRect(id));
}

float ControlPanelLayout::sliderValueFromTrackX(SliderId id, float x, const RectF& track) {
    const float trackWidth = track.right - track.left;
    const float norm = (trackWidth > 0.0f) ? clamp01((x - track.left) / trackWidth) : 0.0f;
    const SliderRange r = rangeForSlider(id);
    if (r.isLog) {
        return r.minVal * std::pow(r.maxVal / r.minVal, norm);
    }
    return r.minVal + norm * (r.maxVal - r.minVal);
}

float ControlPanelLayout::sliderNormalizedFromValue(SliderId id, float value) {
    const SliderRange r = rangeForSlider(id);
    const float clamped = std::max(r.minVal, std::min(value, r.maxVal));
    if (r.isLog) {
        return clamp01(std::log(clamped / r.minVal) / std::log(r.maxVal / r.minVal));
    }
    const float span = r.maxVal - r.minVal;
    return (span > 0.0f) ? clamp01((clamped - r.minVal) / span) : 0.0f;
}

} // namespace isynth::gui
