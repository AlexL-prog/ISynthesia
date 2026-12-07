#pragma once

#include <optional>
#include <vector>

namespace isynth::gui {

struct RectF {
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;

    float width() const { return right - left; }
    float height() const { return bottom - top; }
    bool contains(float x, float y) const {
        return x >= left && x <= right && y >= top && y <= bottom;
    }
};

struct KeyRect {
    int midiNote = 0;
    bool isBlack = false;
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;
};

class PianoLayout {
public:
    static constexpr int kNumOctaves = 3;

    void layout(float width, float height, float topOffset, int baseOctave);

    const std::vector<KeyRect>& keys() const;
    std::optional<int> hitTest(float x, float y) const;
    std::optional<KeyRect> keyRectForMidi(int midiNote) const;
    RectF bounds() const;

private:
    std::vector<KeyRect> keys_;
    RectF bounds_{};
};

} // namespace isynth::gui
