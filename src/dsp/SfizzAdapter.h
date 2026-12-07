#pragma once

#include <string>

struct sfizz_synth_t;

namespace isynth::dsp {

class ISfizzAdapter {
public:
    virtual ~ISfizzAdapter() = default;
    virtual bool loadFile(const std::string& pathUtf8) = 0;
    virtual void setSampleRate(float sampleRate) = 0;
    virtual void setSamplesPerBlock(int maxFrames) = 0;
    virtual void setNumVoices(int numVoices) = 0;
    virtual void sendNoteOn(int delay, int note, int midiVelocity) = 0;
    virtual void sendNoteOff(int delay, int note, int midiVelocity) = 0;
    virtual void sendCc(int delay, int cc, int value) = 0;
    virtual void allSoundOff() = 0;
    virtual void setFreewheeling(bool enable) = 0;
    virtual int numActiveVoices() const = 0;
    virtual void renderBlock(float* leftOut, float* rightOut, int numFrames) = 0;
};

class RealSfizzAdapter final : public ISfizzAdapter {
public:
    static constexpr int kDefaultNumVoices = 64;
    static constexpr int kDefaultSamplesPerBlock = 512;
    static constexpr float kDefaultSampleRate = 48000.0f;

    RealSfizzAdapter();
    ~RealSfizzAdapter() override;

    RealSfizzAdapter(const RealSfizzAdapter&) = delete;
    RealSfizzAdapter& operator=(const RealSfizzAdapter&) = delete;

    bool loadFile(const std::string& pathUtf8) override;
    void setSampleRate(float sampleRate) override;
    void setSamplesPerBlock(int maxFrames) override;
    void setNumVoices(int numVoices) override;
    void sendNoteOn(int delay, int note, int midiVelocity) override;
    void sendNoteOff(int delay, int note, int midiVelocity) override;
    void sendCc(int delay, int cc, int value) override;
    void allSoundOff() override;
    void setFreewheeling(bool enable) override;
    int numActiveVoices() const override;
    void renderBlock(float* leftOut, float* rightOut, int numFrames) override;

private:
    sfizz_synth_t* synth_ = nullptr;
};

std::string widePathToUtf8(const std::wstring& widePath);

} // namespace isynth::dsp
