#pragma once

#include "dsp/SynthTypes.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace isynth::dsp {

// ITU-R BS.1770-4 K-weighting pre-filter (Stage 1: +4 dB high-shelf, Stage 2: 38.1 Hz RLB high-pass).
// Bilinear transform using the exact ITU-R BS.1770-4 analog prototype parameters so 48 kHz
// reproduces the standard reference coefficients while scaling cleanly to any sample rate.
class KWeightingFilter {
public:
    explicit KWeightingFilter(double sampleRate = 48000.0) {
        setSampleRate(sampleRate);
    }

    void setSampleRate(double sampleRate) {
        const double sr = std::isfinite(sampleRate)
            ? std::max(8000.0, std::min(sampleRate, 384000.0))
            : 48000.0;
        sampleRate_ = sr;
        computeCoefficients(sr);
        reset();
    }

    double sampleRate() const {
        return sampleRate_;
    }

    void reset() {
        s1z1_ = 0.0;
        s1z2_ = 0.0;
        s2z1_ = 0.0;
        s2z2_ = 0.0;
    }

    double processSample(double x) {
        if (!std::isfinite(x)) {
            return 0.0;
        }

        const double y1 = s1_.b0 * x + s1z1_;
        s1z1_ = s1_.b1 * x - s1_.a1 * y1 + s1z2_;
        s1z2_ = s1_.b2 * x - s1_.a2 * y1;

        const double y2 = s2_.b0 * y1 + s2z1_;
        s2z1_ = s2_.b1 * y1 - s2_.a1 * y2 + s2z2_;
        s2z2_ = s2_.b2 * y1 - s2_.a2 * y2;

        if (!std::isfinite(y2)) {
            reset();
            return 0.0;
        }
        return y2;
    }

    float processSample(float x) {
        return static_cast<float>(processSample(static_cast<double>(x)));
    }

private:
    struct BiquadCoeffs {
        double b0 = 1.0;
        double b1 = 0.0;
        double b2 = 0.0;
        double a1 = 0.0;
        double a2 = 0.0;
    };

    void computeCoefficients(double sr) {
        constexpr double kPi = 3.14159265358979323846;

        // Stage 1: +4 dB high-shelf filter
        constexpr double kShelfFreqHz = 1681.974450955533;
        constexpr double kShelfGainDb = 3.999843853973347;
        constexpr double kShelfQ = 0.7071752369554196;
        const double k1 = std::tan(kPi * kShelfFreqHz / sr);
        const double k1Sq = k1 * k1;
        const double vh = std::pow(10.0, kShelfGainDb / 20.0);
        const double vb = std::pow(vh, 0.4996667741545416);
        const double a0_1 = 1.0 + k1 / kShelfQ + k1Sq;
        s1_.b0 = (vh + vb * (k1 / kShelfQ) + k1Sq) / a0_1;
        s1_.b1 = 2.0 * (k1Sq - vh) / a0_1;
        s1_.b2 = (vh - vb * (k1 / kShelfQ) + k1Sq) / a0_1;
        s1_.a1 = 2.0 * (k1Sq - 1.0) / a0_1;
        s1_.a2 = (1.0 - k1 / kShelfQ + k1Sq) / a0_1;

        // Stage 2: RLB 2nd-order high-pass filter
        constexpr double kHpFreqHz = 38.13547087602444;
        constexpr double kHpQ = 0.5003270373238773;
        const double k2 = std::tan(kPi * kHpFreqHz / sr);
        const double k2Sq = k2 * k2;
        const double a0_2 = 1.0 + k2 / kHpQ + k2Sq;
        s2_.b0 = 1.0;
        s2_.b1 = -2.0;
        s2_.b2 = 1.0;
        s2_.a1 = 2.0 * (k2Sq - 1.0) / a0_2;
        s2_.a2 = (1.0 - k2 / kHpQ + k2Sq) / a0_2;
    }

    double sampleRate_ = 48000.0;
    BiquadCoeffs s1_{};
    BiquadCoeffs s2_{};
    double s1z1_ = 0.0;
    double s1z2_ = 0.0;
    double s2z1_ = 0.0;
    double s2z2_ = 0.0;
};

// Allocation-free ITU-R BS.1770-4 integrated LUFS / K-weighted RMS meter.
class LoudnessMeter {
public:
    explicit LoudnessMeter(double sampleRate = 48000.0)
        : filter_(sampleRate) {}

    void setSampleRate(double sampleRate) {
        filter_.setSampleRate(sampleRate);
        sumSq_ = 0.0;
        sampleCount_ = 0;
    }

    void reset() {
        filter_.reset();
        sumSq_ = 0.0;
        sampleCount_ = 0;
    }

    void processSample(float sample) {
        const double y = filter_.processSample(static_cast<double>(sample));
        sumSq_ += y * y;
        ++sampleCount_;
    }

    void processBlock(const float* samples, size_t numSamples) {
        if (samples == nullptr || numSamples == 0) {
            return;
        }
        for (size_t i = 0; i < numSamples; ++i) {
            processSample(samples[i]);
        }
    }

    size_t sampleCount() const {
        return sampleCount_;
    }

    double meanSquare() const {
        if (sampleCount_ == 0) {
            return 0.0;
        }
        return sumSq_ / static_cast<double>(sampleCount_);
    }

    double kWeightedRms() const {
        return std::sqrt(meanSquare());
    }

    double lufs() const {
        const double ms = meanSquare();
        if (ms <= 1e-12) {
            return -120.0;
        }
        return -0.691 + 10.0 * std::log10(ms);
    }

    static double measureLufs(const float* samples, size_t numSamples, double sampleRate) {
        LoudnessMeter meter(sampleRate);
        meter.processBlock(samples, numSamples);
        return meter.lufs();
    }

    static double measureKRms(const float* samples, size_t numSamples, double sampleRate) {
        LoudnessMeter meter(sampleRate);
        meter.processBlock(samples, numSamples);
        return meter.kWeightedRms();
    }

private:
    KWeightingFilter filter_;
    double sumSq_ = 0.0;
    size_t sampleCount_ = 0;
};

} // namespace isynth::dsp
