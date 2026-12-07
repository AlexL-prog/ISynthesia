#pragma once

#include "gui/PianoLayout.h"

#include <array>
#include <cstdint>

namespace isynth::gui {

class ControlPanelLayout {
public:
    enum class SliderId : uint8_t {
        MasterGain = 0,
        Count
    };

    enum class ButtonId : uint8_t {
        OctaveDown = 0,
        OctaveUp,
        Panic,
        Count
    };

    struct ControlHit {
        enum class Kind : uint8_t { None = 0, Slider, Button } kind = Kind::None;
        SliderId slider = SliderId::MasterGain;
        ButtonId button = ButtonId::OctaveDown;
    };

    void layout(float width, float height);

    float pianoTopOffset() const;
    RectF headerRect() const;
    RectF chordDisplayRect() const;
    RectF masterCardRect() const;

    static constexpr float kSliderThumbRadius = 7.0f;
    static constexpr float kSliderThumbStrokeWidth = 2.0f;
    static constexpr float sliderThumbOuterRadius() noexcept {
        return kSliderThumbRadius + 0.5f * kSliderThumbStrokeWidth;
    }

    RectF sliderLabelRect(SliderId id) const;
    RectF sliderTrackRect(SliderId id) const;
    RectF sliderValueRect(SliderId id) const;
    RectF buttonRect(ButtonId id) const;

    ControlHit hitTest(float x, float y) const;
    float sliderValueFromX(SliderId id, float x) const;

    static float sliderValueFromTrackX(SliderId id, float x, const RectF& track);
    static float sliderNormalizedFromValue(SliderId id, float value);

private:
    static constexpr size_t kSliderCount = static_cast<size_t>(SliderId::Count);
    static constexpr size_t kButtonCount = static_cast<size_t>(ButtonId::Count);

    std::array<RectF, kSliderCount> sliderLabels_{};
    std::array<RectF, kSliderCount> sliderTracks_{};
    std::array<RectF, kSliderCount> sliderValues_{};
    std::array<RectF, kSliderCount> sliderHitRects_{};
    std::array<RectF, kButtonCount> buttons_{};

    RectF headerRect_{};
    RectF chordRect_{};
    RectF masterCardRect_{};
    float pianoTopOffset_ = 300.0f;
};

} // namespace isynth::gui
