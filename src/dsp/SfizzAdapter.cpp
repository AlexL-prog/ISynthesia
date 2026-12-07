#include "dsp/SfizzAdapter.h"

#include "sfizz.h"

#include <algorithm>
#include <type_traits>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace isynth::dsp {

namespace {

template <typename SynthPtr, typename = void>
struct HasTwoArgFreewheeling : std::false_type {};

template <typename SynthPtr>
struct HasTwoArgFreewheeling<
    SynthPtr,
    std::void_t<decltype(sfizz_enable_freewheeling(std::declval<SynthPtr>(), true))>>
    : std::true_type {};

template <typename SynthPtr, typename = void>
struct HasOneArgFreewheeling : std::false_type {};

template <typename SynthPtr>
struct HasOneArgFreewheeling<
    SynthPtr,
    std::void_t<decltype(sfizz_enable_freewheeling(std::declval<SynthPtr>())),
                decltype(sfizz_disable_freewheeling(std::declval<SynthPtr>()))>>
    : std::true_type {};

template <typename SynthPtr>
void applyFreewheeling(SynthPtr synth, bool enable) {
    if constexpr (HasTwoArgFreewheeling<SynthPtr>::value) {
        sfizz_enable_freewheeling(synth, enable);
    } else if constexpr (HasOneArgFreewheeling<SynthPtr>::value) {
        if (enable) {
            sfizz_enable_freewheeling(synth);
        } else {
            sfizz_disable_freewheeling(synth);
        }
    } else {
        (void)synth;
        (void)enable;
    }
}

#ifdef _WIN32
std::wstring utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int needed = MultiByteToWideChar(
        CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring wide(static_cast<size_t>(needed), L'\0');
    const int written = MultiByteToWideChar(
        CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), static_cast<int>(utf8.size()), &wide[0], needed);
    if (written <= 0) {
        return {};
    }
    return wide;
}

bool wideToAcp(const std::wstring& wide, std::string& outAcp) {
    outAcp.clear();
    if (wide.empty()) {
        return false;
    }
    BOOL usedDefault = FALSE;
    const int needed = WideCharToMultiByte(
        CP_ACP, WC_NO_BEST_FIT_CHARS, wide.data(), static_cast<int>(wide.size()),
        nullptr, 0, nullptr, &usedDefault);
    if (needed <= 0 || usedDefault != FALSE) {
        return false;
    }
    outAcp.resize(static_cast<size_t>(needed));
    const int written = WideCharToMultiByte(
        CP_ACP, WC_NO_BEST_FIT_CHARS, wide.data(), static_cast<int>(wide.size()),
        &outAcp[0], needed, nullptr, &usedDefault);
    if (written <= 0 || usedDefault != FALSE) {
        outAcp.clear();
        return false;
    }
    return true;
}
#endif

} // namespace

std::string widePathToUtf8(const std::wstring& widePath) {
    if (widePath.empty()) {
        return {};
    }
#ifdef _WIN32
    const int needed = WideCharToMultiByte(
        CP_UTF8, WC_ERR_INVALID_CHARS, widePath.data(), static_cast<int>(widePath.size()),
        nullptr, 0, nullptr, nullptr);
    if (needed <= 0) {
        return {};
    }
    std::string utf8(static_cast<size_t>(needed), '\0');
    const int written = WideCharToMultiByte(
        CP_UTF8, WC_ERR_INVALID_CHARS, widePath.data(), static_cast<int>(widePath.size()),
        &utf8[0], needed, nullptr, nullptr);
    if (written <= 0) {
        return {};
    }
    return utf8;
#else
    return std::string(widePath.begin(), widePath.end());
#endif
}

RealSfizzAdapter::RealSfizzAdapter()
    : synth_(sfizz_create_synth()) {
    if (synth_ != nullptr) {
        sfizz_set_num_voices(synth_, kDefaultNumVoices);
        sfizz_set_samples_per_block(synth_, kDefaultSamplesPerBlock);
        sfizz_set_sample_rate(synth_, kDefaultSampleRate);
    }
}

RealSfizzAdapter::~RealSfizzAdapter() {
    if (synth_ != nullptr) {
        sfizz_free(synth_);
        synth_ = nullptr;
    }
}

bool RealSfizzAdapter::loadFile(const std::string& pathUtf8) {
    if (synth_ == nullptr || pathUtf8.empty()) {
        return false;
    }

    // Pass full UTF-8 path directly without ever mutating global process CWD.
    if (sfizz_load_file(synth_, pathUtf8.c_str())) {
        return true;
    }

#ifdef _WIN32
    // Fallback for pre-1903 Windows hosts where process CP_ACP is not UTF-8.
    const std::wstring wide = utf8ToWide(pathUtf8);
    std::string acpPath;
    if (!wide.empty() && wideToAcp(wide, acpPath) && acpPath != pathUtf8) {
        if (sfizz_load_file(synth_, acpPath.c_str())) {
            return true;
        }
    }
#endif

    return false;
}

void RealSfizzAdapter::setSampleRate(float sampleRate) {
    if (synth_ != nullptr && sampleRate > 0.0f) {
        sfizz_set_sample_rate(synth_, sampleRate);
    }
}

void RealSfizzAdapter::setSamplesPerBlock(int maxFrames) {
    if (synth_ != nullptr && maxFrames > 0) {
        sfizz_set_samples_per_block(synth_, maxFrames);
    }
}

void RealSfizzAdapter::setNumVoices(int numVoices) {
    if (synth_ != nullptr && numVoices > 0) {
        sfizz_set_num_voices(synth_, numVoices);
    }
}

void RealSfizzAdapter::sendNoteOn(int delay, int note, int midiVelocity) {
    if (synth_ == nullptr) {
        return;
    }
    const int cleanDelay = std::max(0, delay);
    const int cleanNote = std::max(0, std::min(127, note));
    const int cleanVel = std::max(0, std::min(127, midiVelocity));
    sfizz_send_note_on(synth_, cleanDelay, cleanNote, static_cast<char>(cleanVel));
}

void RealSfizzAdapter::sendNoteOff(int delay, int note, int midiVelocity) {
    if (synth_ == nullptr) {
        return;
    }
    const int cleanDelay = std::max(0, delay);
    const int cleanNote = std::max(0, std::min(127, note));
    const int cleanVel = std::max(0, std::min(127, midiVelocity));
    sfizz_send_note_off(synth_, cleanDelay, cleanNote, static_cast<char>(cleanVel));
}

void RealSfizzAdapter::sendCc(int delay, int cc, int value) {
    if (synth_ == nullptr) {
        return;
    }
    const int cleanDelay = std::max(0, delay);
    const int cleanCc = std::max(0, std::min(127, cc));
    const int cleanValue = std::max(0, std::min(127, value));
    sfizz_send_cc(synth_, cleanDelay, cleanCc, static_cast<char>(cleanValue));
}

void RealSfizzAdapter::allSoundOff() {
    if (synth_ != nullptr) {
        sfizz_all_sound_off(synth_);
    }
}

void RealSfizzAdapter::setFreewheeling(bool enable) {
    if (synth_ != nullptr) {
        applyFreewheeling(synth_, enable);
    }
}

int RealSfizzAdapter::numActiveVoices() const {
    if (synth_ == nullptr) {
        return 0;
    }
    return sfizz_get_num_active_voices(synth_);
}

void RealSfizzAdapter::renderBlock(float* leftOut, float* rightOut, int numFrames) {
    if (leftOut == nullptr || rightOut == nullptr || numFrames <= 0) {
        return;
    }
    if (synth_ == nullptr) {
        std::fill_n(leftOut, numFrames, 0.0f);
        std::fill_n(rightOut, numFrames, 0.0f);
        return;
    }
    float* channels[2] = { leftOut, rightOut };
    sfizz_render_block(synth_, channels, 2, numFrames);
}

} // namespace isynth::dsp
