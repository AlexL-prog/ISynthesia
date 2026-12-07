#include "dsp/Freeverb.h"
#include "dsp/SynthTypes.h"

#include <algorithm>
#include <cmath>

namespace isynth::dsp {

namespace {

constexpr float kReferenceSampleRate = 44100.0f;
constexpr float kFixedGain = 0.015f;
constexpr float kScaleWet = 3.0f;
constexpr float kScaleDamp = 0.40f;
constexpr float kScaleRoom = 0.28f;
constexpr float kOffsetRoom = 0.70f;
constexpr float kAllpassFeedback = 0.5f;
constexpr int kStereoSpread = 23;
constexpr float kDenormalThreshold = 1e-20f;

constexpr std::array<int, 8> kCombTunings = {
    1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617
};

constexpr std::array<int, 4> kAllpassTunings = {
    556, 441, 341, 225
};

inline float flushDenormalAndNan(float v) noexcept {
    if (!std::isfinite(v) || std::abs(v) < kDenormalThreshold) {
        return 0.0f;
    }
    return v;
}

inline size_t scaledDelayLength(int tuningAt44100, float sampleRate) noexcept {
    const double scaled = static_cast<double>(tuningAt44100) *
                          (static_cast<double>(sampleRate) / static_cast<double>(kReferenceSampleRate));
    const long rounded = std::lround(scaled);
    return static_cast<size_t>(std::max(1L, rounded));
}

} // namespace

void Freeverb::CombFilter::allocate(size_t maxLen) {
    buffer.assign(std::max<size_t>(1, maxLen), 0.0f);
    activeLength = buffer.size();
    index = 0;
    filterStore = 0.0f;
}

void Freeverb::CombFilter::configure(size_t len) {
    activeLength = std::max<size_t>(1, std::min(len, buffer.size()));
    index = 0;
    filterStore = 0.0f;
}

void Freeverb::CombFilter::clear() {
    std::fill(buffer.begin(), buffer.end(), 0.0f);
    index = 0;
    filterStore = 0.0f;
}

float Freeverb::CombFilter::process(float input, float feedback, float damp1, float damp2) noexcept {
    const float output = flushDenormalAndNan(buffer[index]);

    filterStore = flushDenormalAndNan(output * damp2 + filterStore * damp1);
    buffer[index] = flushDenormalAndNan(input + filterStore * feedback);

    ++index;
    if (index >= activeLength) {
        index = 0;
    }
    return output;
}

void Freeverb::AllpassFilter::allocate(size_t maxLen) {
    buffer.assign(std::max<size_t>(1, maxLen), 0.0f);
    activeLength = buffer.size();
    index = 0;
}

void Freeverb::AllpassFilter::configure(size_t len) {
    activeLength = std::max<size_t>(1, std::min(len, buffer.size()));
    index = 0;
}

void Freeverb::AllpassFilter::clear() {
    std::fill(buffer.begin(), buffer.end(), 0.0f);
    index = 0;
}

float Freeverb::AllpassFilter::process(float input) noexcept {
    const float bufOut = flushDenormalAndNan(buffer[index]);
    const float output = -input + bufOut;
    buffer[index] = flushDenormalAndNan(input + bufOut * kAllpassFeedback);

    ++index;
    if (index >= activeLength) {
        index = 0;
    }
    return output;
}

Freeverb::Freeverb(float sampleRate) {
    // Pre-allocate all delay buffers once up to kMaxSupportedSampleRate so
    // subsequent setSampleRate() calls on the audio thread perform zero heap allocations.
    for (size_t i = 0; i < kNumCombs; ++i) {
        const size_t maxL = scaledDelayLength(kCombTunings[i], kMaxSupportedSampleRate) + 1;
        const size_t maxR = scaledDelayLength(kCombTunings[i] + kStereoSpread, kMaxSupportedSampleRate) + 1;
        combL_[i].allocate(maxL);
        combR_[i].allocate(maxR);
    }
    for (size_t i = 0; i < kNumAllpasses; ++i) {
        const size_t maxL = scaledDelayLength(kAllpassTunings[i], kMaxSupportedSampleRate) + 1;
        const size_t maxR = scaledDelayLength(kAllpassTunings[i] + kStereoSpread, kMaxSupportedSampleRate) + 1;
        allpassL_[i].allocate(maxL);
        allpassR_[i].allocate(maxR);
    }

    configureSampleRate(sanitizeSampleRate(sampleRate));
    updateParameters();
}

void Freeverb::configureSampleRate(float sr) {
    sampleRate_ = sr;
    for (size_t i = 0; i < kNumCombs; ++i) {
        combL_[i].configure(scaledDelayLength(kCombTunings[i], sr));
        combR_[i].configure(scaledDelayLength(kCombTunings[i] + kStereoSpread, sr));
    }
    for (size_t i = 0; i < kNumAllpasses; ++i) {
        allpassL_[i].configure(scaledDelayLength(kAllpassTunings[i], sr));
        allpassR_[i].configure(scaledDelayLength(kAllpassTunings[i] + kStereoSpread, sr));
    }
    reset();
}

void Freeverb::setSampleRate(float sampleRate) {
    const float sr = sanitizeSampleRate(sampleRate);
    if (sr == sampleRate_) {
        return;
    }
    configureSampleRate(sr);
}

float Freeverb::sampleRate() const {
    return sampleRate_;
}

void Freeverb::setWetMix(float wet) {
    wetMix_ = clampFloat(wet, 0.0f, 1.0f);
    updateParameters();
}

float Freeverb::wetMix() const {
    return wetMix_;
}

void Freeverb::setRoomSize(float roomSize) {
    roomSize_ = clampFloat(roomSize, 0.0f, 1.0f);
    updateParameters();
}

float Freeverb::roomSize() const {
    return roomSize_;
}

void Freeverb::setDamping(float damp) {
    damping_ = clampFloat(damp, 0.0f, 1.0f);
    updateParameters();
}

float Freeverb::damping() const {
    return damping_;
}

void Freeverb::setWidth(float width) {
    width_ = clampFloat(width, 0.0f, 1.0f);
    updateParameters();
}

float Freeverb::width() const {
    return width_;
}

void Freeverb::updateParameters() {
    feedback_ = kOffsetRoom + kScaleRoom * roomSize_;
    damp1_ = damping_ * kScaleDamp;
    damp2_ = 1.0f - damp1_;

    const float wetScaled = wetMix_ * kScaleWet;
    wet1_ = wetScaled * (width_ * 0.5f + 0.5f);
    wet2_ = wetScaled * ((1.0f - width_) * 0.5f);
    dry_ = 1.0f - wetMix_;
}

void Freeverb::reset() {
    for (auto& comb : combL_) {
        comb.clear();
    }
    for (auto& comb : combR_) {
        comb.clear();
    }
    for (auto& allpass : allpassL_) {
        allpass.clear();
    }
    for (auto& allpass : allpassR_) {
        allpass.clear();
    }
}

void Freeverb::processStereo(float* interleavedStereo, size_t numFrames) {
    processStereo(interleavedStereo, interleavedStereo, numFrames);
}

void Freeverb::processStereo(const float* interleavedIn, float* interleavedOut, size_t numFrames) {
    if (interleavedIn == nullptr || interleavedOut == nullptr || numFrames == 0) {
        return;
    }

    for (size_t f = 0; f < numFrames; ++f) {
        const float rawL = interleavedIn[2 * f];
        const float rawR = interleavedIn[2 * f + 1];
        const float inL = std::isfinite(rawL) ? rawL : 0.0f;
        const float inR = std::isfinite(rawR) ? rawR : 0.0f;

        const float input = (inL + inR) * kFixedGain;

        float wetL = 0.0f;
        float wetR = 0.0f;
        for (size_t i = 0; i < kNumCombs; ++i) {
            wetL += combL_[i].process(input, feedback_, damp1_, damp2_);
            wetR += combR_[i].process(input, feedback_, damp1_, damp2_);
        }

        for (size_t i = 0; i < kNumAllpasses; ++i) {
            wetL = allpassL_[i].process(wetL);
            wetR = allpassR_[i].process(wetR);
        }

        float outL = wetL * wet1_ + wetR * wet2_ + inL * dry_;
        float outR = wetR * wet1_ + wetL * wet2_ + inR * dry_;

        if (!std::isfinite(outL) || !std::isfinite(outR)) {
            reset();
            outL = inL * dry_;
            outR = inR * dry_;
        }

        interleavedOut[2 * f] = outL;
        interleavedOut[2 * f + 1] = outR;
    }
}

} // namespace isynth::dsp
