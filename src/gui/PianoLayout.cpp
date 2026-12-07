#include "gui/PianoLayout.h"

#include <algorithm>

namespace isynth::gui {

namespace {

bool isBlackSemitone(int semitone) {
    switch (semitone) {
    case 1:
    case 3:
    case 6:
    case 8:
    case 10:
        return true;
    default:
        return false;
    }
}

float blackKeyBoundaryOffset(int semitone, float blackWidth) {
    switch (semitone) {
    case 1:  return -0.58f * blackWidth; // C#
    case 3:  return -0.42f * blackWidth; // D#
    case 6:  return -0.60f * blackWidth; // F#
    case 8:  return -0.50f * blackWidth; // G#
    case 10: return -0.40f * blackWidth; // A#
    default: return -0.50f * blackWidth;
    }
}

} // namespace

void PianoLayout::layout(float width, float height, float topOffset, int baseOctave) {
    keys_.clear();

    const float padX = 16.0f;
    const float padBottom = 14.0f;
    const float availWidth = std::max(140.0f, width - padX * 2.0f);
    const float top = std::max(0.0f, topOffset);
    const float availHeight = std::max(80.0f, height - top - padBottom);

    bounds_ = RectF{padX, top, padX + availWidth, top + availHeight};

    constexpr int kWhiteKeysPerOctave = 7;
    constexpr int kTotalWhiteKeys = kNumOctaves * kWhiteKeysPerOctave;
    constexpr int kTotalKeys = kNumOctaves * 12;

    const float whiteW = availWidth / static_cast<float>(kTotalWhiteKeys);
    const float blackW = whiteW * 0.60f;
    const float blackH = availHeight * 0.61f;

    const int baseMidi = (baseOctave + 1) * 12;
    int whiteIndex = 0;

    std::vector<KeyRect> whiteKeys;
    std::vector<KeyRect> blackKeys;
    whiteKeys.reserve(kTotalWhiteKeys);
    blackKeys.reserve(kNumOctaves * 5);

    for (int i = 0; i < kTotalKeys; ++i) {
        const int midiNote = baseMidi + i;
        if (midiNote < 0 || midiNote > 127) {
            if (!isBlackSemitone(i % 12)) {
                ++whiteIndex;
            }
            continue;
        }

        const int semitone = i % 12;
        if (!isBlackSemitone(semitone)) {
            const float x0 = padX + static_cast<float>(whiteIndex) * whiteW;
            const float x1 = (whiteIndex == kTotalWhiteKeys - 1) ? (padX + availWidth) : (x0 + whiteW);
            whiteKeys.push_back(KeyRect{midiNote, false, x0, top, x1, top + availHeight});
            ++whiteIndex;
        } else {
            // Black key sits near the boundary after the preceding white key (whiteIndex)
            const float boundaryX = padX + static_cast<float>(whiteIndex) * whiteW;
            const float bx0 = boundaryX + blackKeyBoundaryOffset(semitone, blackW);
            const float bx1 = bx0 + blackW;
            blackKeys.push_back(KeyRect{midiNote, true, bx0, top, bx1, top + blackH});
        }
    }

    keys_.reserve(whiteKeys.size() + blackKeys.size());
    keys_.insert(keys_.end(), whiteKeys.begin(), whiteKeys.end());
    keys_.insert(keys_.end(), blackKeys.begin(), blackKeys.end());
}

const std::vector<KeyRect>& PianoLayout::keys() const {
    return keys_;
}

std::optional<int> PianoLayout::hitTest(float x, float y) const {
    // Black keys sit on top of white keys and must be tested first.
    for (const auto& k : keys_) {
        if (k.isBlack && x >= k.left && x <= k.right && y >= k.top && y <= k.bottom) {
            return k.midiNote;
        }
    }
    for (const auto& k : keys_) {
        if (!k.isBlack && x >= k.left && x <= k.right && y >= k.top && y <= k.bottom) {
            return k.midiNote;
        }
    }
    return std::nullopt;
}

std::optional<KeyRect> PianoLayout::keyRectForMidi(int midiNote) const {
    for (const auto& k : keys_) {
        if (k.midiNote == midiNote) {
            return k;
        }
    }
    return std::nullopt;
}

RectF PianoLayout::bounds() const {
    return bounds_;
}

} // namespace isynth::gui
