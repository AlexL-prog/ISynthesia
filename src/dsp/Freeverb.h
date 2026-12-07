#pragma once

#include <array>
#include <cstddef>
#include <vector>

namespace isynth::dsp {

class Freeverb {
public:
    static constexpr float kDefaultWetMix = 0.18f;   // 18% wet (within required 15-20%)
    static constexpr float kMinRecommendedWet = 0.15f;
    static constexpr float kMaxRecommendedWet = 0.20f;
    static constexpr float kDefaultRoomSize = 0.72f;
    static constexpr float kDefaultDamping = 0.48f;
    static constexpr float kDefaultWidth = 0.85f;
    static constexpr float kMaxSupportedSampleRate = 384000.0f;

    explicit Freeverb(float sampleRate = 48000.0f);

    void setSampleRate(float sampleRate);
    float sampleRate() const;

    void setWetMix(float wet);      // clamped [0.0f, 1.0f]; dry = 1.0f - wet
    float wetMix() const;

    void setRoomSize(float roomSize); // default ~0.72f (natural room, avoids excessive boom)
    float roomSize() const;

    void setDamping(float damp);      // default ~0.48f
    float damping() const;

    void setWidth(float width);       // default ~0.85f
    float width() const;

    void reset();
    void processStereo(float* interleavedStereo, size_t numFrames);
    void processStereo(const float* interleavedIn, float* interleavedOut, size_t numFrames);

private:
    static constexpr size_t kNumCombs = 8;
    static constexpr size_t kNumAllpasses = 4;

    struct CombFilter {
        std::vector<float> buffer;
        size_t activeLength = 1;
        size_t index = 0;
        float filterStore = 0.0f;

        void allocate(size_t maxLen);
        void configure(size_t len);
        void clear();
        float process(float input, float feedback, float damp1, float damp2) noexcept;
    };

    struct AllpassFilter {
        std::vector<float> buffer;
        size_t activeLength = 1;
        size_t index = 0;

        void allocate(size_t maxLen);
        void configure(size_t len);
        void clear();
        float process(float input) noexcept;
    };

    void configureSampleRate(float sr);
    void updateParameters();

    float sampleRate_ = 48000.0f;
    float wetMix_ = kDefaultWetMix;
    float roomSize_ = kDefaultRoomSize;
    float damping_ = kDefaultDamping;
    float width_ = kDefaultWidth;

    // Derived Jezar Freeverb coefficients
    float feedback_ = 0.0f;
    float damp1_ = 0.0f;
    float damp2_ = 1.0f;
    float wet1_ = 0.0f;
    float wet2_ = 0.0f;
    float dry_ = 1.0f - kDefaultWetMix;

    std::array<CombFilter, kNumCombs> combL_{};
    std::array<CombFilter, kNumCombs> combR_{};
    std::array<AllpassFilter, kNumAllpasses> allpassL_{};
    std::array<AllpassFilter, kNumAllpasses> allpassR_{};
};

} // namespace isynth::dsp
