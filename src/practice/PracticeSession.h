#pragma once

#include "practice/PracticeTypes.h"

#include <cstddef>
#include <vector>

namespace isynth::practice {

class PracticeSession {
public:
    static constexpr double kDefaultLeadInBeats = 2.0;
    static constexpr double kFeedbackDurationSec = 0.45;

    explicit PracticeSession(const PracticeConfig& config = {});

    void configure(const PracticeConfig& config, bool resetScore = true);
    void setMode(PracticeModeKind mode);
    void setBpm(int bpm);
    void setDifficulty(PracticeDifficulty difficulty);
    void setTimeSignature(TimeSignatureKind ts);
    void setKeySelection(KeySelection key);
    void setProgression(ProgressionType prog);
    void setBaseOctave(int baseOctave);
    void setLoopEnabled(bool enabled);
    void setLeadInBeats(double beats);

    void start();
    void pause();
    void restart(bool resetScore = true);
    void advanceRandomKeySeed();

    // Advances timeline & evaluates missed notes in Continuous mode, or pauses in Wait mode.
    void update(double dtSeconds);

    // Called from UI-thread note callback (computer keyboard + mouse).
    // Returns true if input changed session state (hit / partial match / unpause).
    bool onNoteOn(int midiNote);
    void onNoteOff(int midiNote);

    const PracticeConfig& config() const;
    const PracticeExercise& exercise() const;
    const PracticeStats& stats() const;
    const PracticeFeedbackState& feedback() const;

    double playheadBeat() const;
    bool isRunning() const;
    bool isWaitingAtTarget() const;
    bool isFinished() const;
    double hitWindowBeats() const;
    std::vector<int> expectedTargetMidiNotes() const;

private:
    void regenerateExercise();
    void recomputeHitWindow();
    void tickFeedbackTimer(double dtSeconds);
    void handleCompletionOrLoop();
    std::size_t findEarliestPendingIndex() const;

    PracticeConfig config_{};
    PracticeExercise exercise_{};
    PracticeStats stats_{};
    PracticeFeedbackState feedback_{};

    double leadInBeats_ = kDefaultLeadInBeats;
    double playheadBeat_ = -kDefaultLeadInBeats;
    double hitWindowBeats_ = 0.30;
    bool running_ = false;
    bool waitingAtTarget_ = false;
    bool finished_ = false;
};

} // namespace isynth::practice
