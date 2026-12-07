#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace isynth::dsp {

struct PianoParams {
    float masterGain = 0.80f; // clamped [0.0f, 1.0f]
    float reverbWet  = 0.18f; // room reflections wet mix, default 18% (nominal 0.15f..0.20f)
};

inline float clampFloat(float v, float lo, float hi) {
    if (std::isnan(v)) return lo;
    return std::max(lo, std::min(v, hi));
}

inline float sanitizeSampleRate(float sr) {
    if (!std::isfinite(sr)) return 48000.0f;
    return clampFloat(sr, 8000.0f, 384000.0f);
}

inline PianoParams sanitizePianoParams(PianoParams p) {
    p.masterGain = clampFloat(p.masterGain, 0.0f, 1.0f);
    p.reverbWet  = clampFloat(p.reverbWet, 0.0f, 1.0f);
    return p;
}

inline float midiToFreqHz(int midiNote) {
    return 440.0f * std::pow(2.0f, static_cast<float>(midiNote - 69) / 12.0f);
}

} // namespace isynth::dsp
