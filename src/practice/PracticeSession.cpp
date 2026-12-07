#include "practice/PracticeSession.h"

#include "practice/AnimeProgressionGenerator.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace isynth::practice {
namespace {

constexpr std::size_t kInvalidEventIndex = std::numeric_limits<std::size_t>::max();

uint32_t fullMaskForCount(std::size_t noteCount) noexcept {
    if (noteCount == 0) {
        return 0u;
    }
    if (noteCount >= 32) {
        return 0xFFFFFFFFu;
    }
    return (1u << static_cast<unsigned>(noteCount)) - 1u;
}

} // namespace

PracticeSession::PracticeSession(const PracticeConfig& config) {
    configure(config, true);
}

void PracticeSession::configure(const PracticeConfig& config, bool resetScore) {
    config_ = config;
    config_.bpm = std::clamp(config_.bpm, kMinBpm, kMaxBpm);
    if (resetScore) {
        stats_ = {};
    }
    running_ = false;
    regenerateExercise();
}

void PracticeSession::setMode(PracticeModeKind mode) {
    if (config_.mode == mode) {
        return;
    }
    config_.mode = mode;
    if (mode == PracticeModeKind::Continuous) {
        waitingAtTarget_ = false;
        if (feedback_.kind == FeedbackKind::Waiting) {
            feedback_ = {};
        }
    }
}

void PracticeSession::setBpm(int bpm) {
    config_.bpm = std::clamp(bpm, kMinBpm, kMaxBpm);
}

void PracticeSession::setDifficulty(PracticeDifficulty difficulty) {
    if (config_.difficulty == difficulty) {
        return;
    }
    config_.difficulty = difficulty;
    regenerateExercise();
}

void PracticeSession::setTimeSignature(TimeSignatureKind ts) {
    if (config_.timeSignature == ts) {
        return;
    }
    config_.timeSignature = ts;
    regenerateExercise();
}

void PracticeSession::setKeySelection(KeySelection key) {
    if (config_.keySelection == key) {
        return;
    }
    config_.keySelection = key;
    regenerateExercise();
}

void PracticeSession::setProgression(ProgressionType prog) {
    if (config_.progression == prog) {
        return;
    }
    config_.progression = prog;
    regenerateExercise();
}

void PracticeSession::setBaseOctave(int baseOctave) {
    if (config_.baseOctave == baseOctave) {
        return;
    }
    config_.baseOctave = baseOctave;
    regenerateExercise();
}

void PracticeSession::setLoopEnabled(bool enabled) {
    config_.loopEnabled = enabled;
}

void PracticeSession::setLeadInBeats(double beats) {
    const double prevLeadIn = leadInBeats_;
    if (!std::isfinite(beats) || beats < 0.0) {
        beats = 0.0;
    }
    leadInBeats_ = beats;
    if (!running_ && !finished_ && std::abs(playheadBeat_ - (-prevLeadIn)) < 1e-9) {
        playheadBeat_ = -leadInBeats_;
    }
}

void PracticeSession::start() {
    if (finished_) {
        restart(false);
        return;
    }
    running_ = true;
}

void PracticeSession::pause() {
    running_ = false;
}

void PracticeSession::restart(bool resetScore) {
    for (auto& ev : exercise_.events) {
        ev.status = EventStatus::Pending;
        ev.matchedNoteMask = 0u;
    }
    playheadBeat_ = -leadInBeats_;
    waitingAtTarget_ = false;
    finished_ = false;
    feedback_ = {};
    if (resetScore) {
        stats_ = {};
    }
    running_ = true;
}

void PracticeSession::advanceRandomKeySeed() {
    config_.randomKeySeed = nextRandomKeySeed(config_.randomKeySeed);
    if (config_.keySelection == KeySelection::Random) {
        regenerateExercise();
    }
}

void PracticeSession::update(double dtSeconds) {
    if (!std::isfinite(dtSeconds) || dtSeconds <= 0.0) {
        dtSeconds = 0.0;
    }

    tickFeedbackTimer(dtSeconds);

    if (!running_ || finished_) {
        return;
    }

    const int clampedBpm = std::clamp(config_.bpm, kMinBpm, kMaxBpm);
    const double beatsPerSecond = static_cast<double>(clampedBpm) / 60.0;
    const double dtBeats = dtSeconds * beatsPerSecond;

    if (config_.mode == PracticeModeKind::Wait) {
        const std::size_t pendingIdx = findEarliestPendingIndex();
        if (pendingIdx != kInvalidEventIndex) {
            const PracticeEvent& target = exercise_.events[pendingIdx];
            if (waitingAtTarget_ || (playheadBeat_ + dtBeats >= target.beatStart)) {
                playheadBeat_ = target.beatStart;
                waitingAtTarget_ = true;
                if (feedback_.kind != FeedbackKind::Hit && feedback_.kind != FeedbackKind::Miss) {
                    feedback_ = {FeedbackKind::Waiting, 0.0, "PLAY"};
                }
                return;
            }
            playheadBeat_ += dtBeats;
            return;
        }

        waitingAtTarget_ = false;
        playheadBeat_ += dtBeats;
        handleCompletionOrLoop();
        return;
    }

    // PracticeModeKind::Continuous
    waitingAtTarget_ = false;
    playheadBeat_ += dtBeats;

    const double window = hitWindowBeats_;
    for (auto& ev : exercise_.events) {
        if (ev.status == EventStatus::Pending && playheadBeat_ > ev.beatStart + window) {
            ev.status = EventStatus::Missed;
            ++stats_.missCount;
            stats_.streak = 0;
            feedback_ = {FeedbackKind::Miss, kFeedbackDurationSec, "MISS"};
        }
    }

    handleCompletionOrLoop();
}

bool PracticeSession::onNoteOn(int midiNote) {
    if (!running_ || finished_) {
        return false;
    }

    const std::size_t pendingIdx = findEarliestPendingIndex();
    if (pendingIdx == kInvalidEventIndex) {
        return false;
    }

    PracticeEvent& ev = exercise_.events[pendingIdx];
    const bool eligible = (config_.mode == PracticeModeKind::Wait)
        ? (waitingAtTarget_ || ((ev.beatStart - playheadBeat_) <= hitWindowBeats_ &&
                                playheadBeat_ <= ev.beatStart + hitWindowBeats_))
        : (std::abs(ev.beatStart - playheadBeat_) <= hitWindowBeats_);

    if (!eligible) {
        return false;
    }

    bool noteBelongsToEvent = false;
    bool stateChanged = false;
    const std::size_t count = std::min<std::size_t>(ev.notes.size(), 32);

    for (std::size_t i = 0; i < count; ++i) {
        if (ev.notes[i].midiNote == midiNote) {
            noteBelongsToEvent = true;
            const uint32_t bit = (1u << static_cast<unsigned>(i));
            if ((ev.matchedNoteMask & bit) == 0u) {
                ev.matchedNoteMask |= bit;
                stateChanged = true;
            }
        }
    }

    if (!noteBelongsToEvent) {
        if (waitingAtTarget_) {
            stats_.streak = 0;
        }
        return false;
    }

    if (!stateChanged) {
        return false;
    }

    const uint32_t fullMask = fullMaskForCount(count);
    if ((ev.matchedNoteMask & fullMask) == fullMask) {
        ev.status = EventStatus::Hit;
        ++stats_.hitCount;
        ++stats_.streak;
        stats_.bestStreak = std::max(stats_.bestStreak, stats_.streak);
        waitingAtTarget_ = false;
        feedback_ = {FeedbackKind::Hit, kFeedbackDurationSec, "HIT"};
    }

    return true;
}

void PracticeSession::onNoteOff(int midiNote) {
    // Latching matchedNoteMask across noteOff supports sequential mouse clicks on chords.
    (void)midiNote;
}

const PracticeConfig& PracticeSession::config() const {
    return config_;
}

const PracticeExercise& PracticeSession::exercise() const {
    return exercise_;
}

const PracticeStats& PracticeSession::stats() const {
    return stats_;
}

const PracticeFeedbackState& PracticeSession::feedback() const {
    return feedback_;
}

double PracticeSession::playheadBeat() const {
    return playheadBeat_;
}

bool PracticeSession::isRunning() const {
    return running_;
}

bool PracticeSession::isWaitingAtTarget() const {
    return waitingAtTarget_;
}

bool PracticeSession::isFinished() const {
    return finished_;
}

double PracticeSession::hitWindowBeats() const {
    return hitWindowBeats_;
}

std::vector<int> PracticeSession::expectedTargetMidiNotes() const {
    if (finished_) {
        return {};
    }
    const std::size_t pendingIdx = findEarliestPendingIndex();
    if (pendingIdx == kInvalidEventIndex) {
        return {};
    }
    std::vector<int> result;
    const auto& notes = exercise_.events[pendingIdx].notes;
    result.reserve(notes.size());
    for (const auto& n : notes) {
        result.push_back(n.midiNote);
    }
    return result;
}

void PracticeSession::regenerateExercise() {
    exercise_ = AnimeProgressionGenerator::generate(config_);
    recomputeHitWindow();
    playheadBeat_ = -leadInBeats_;
    waitingAtTarget_ = false;
    finished_ = false;
    feedback_ = {};
}

void PracticeSession::recomputeHitWindow() {
    if (exercise_.events.size() < 2) {
        hitWindowBeats_ = 0.30;
        return;
    }

    double minGap = std::numeric_limits<double>::infinity();
    for (std::size_t i = 1; i < exercise_.events.size(); ++i) {
        const double gap = exercise_.events[i].beatStart - exercise_.events[i - 1].beatStart;
        if (gap > 1e-6) {
            minGap = std::min(minGap, gap);
        }
    }

    if (!std::isfinite(minGap)) {
        hitWindowBeats_ = 0.30;
        return;
    }

    hitWindowBeats_ = std::clamp(0.40 * minGap, 0.18, 0.35);
}

void PracticeSession::tickFeedbackTimer(double dtSeconds) {
    if (feedback_.kind != FeedbackKind::Hit && feedback_.kind != FeedbackKind::Miss) {
        return;
    }
    feedback_.remainingSeconds -= dtSeconds;
    if (feedback_.remainingSeconds <= 0.0) {
        feedback_.remainingSeconds = 0.0;
        if (waitingAtTarget_) {
            feedback_ = {FeedbackKind::Waiting, 0.0, "PLAY"};
        } else {
            feedback_ = {FeedbackKind::None, 0.0, ""};
        }
    }
}

void PracticeSession::handleCompletionOrLoop() {
    if (findEarliestPendingIndex() != kInvalidEventIndex) {
        return;
    }
    if (playheadBeat_ < exercise_.totalQuarterBeats) {
        return;
    }

    if (config_.loopEnabled) {
        for (auto& ev : exercise_.events) {
            ev.status = EventStatus::Pending;
            ev.matchedNoteMask = 0u;
        }
        playheadBeat_ = -leadInBeats_;
        waitingAtTarget_ = false;
        finished_ = false;
    } else {
        running_ = false;
        finished_ = true;
        waitingAtTarget_ = false;
    }
}

std::size_t PracticeSession::findEarliestPendingIndex() const {
    for (std::size_t i = 0; i < exercise_.events.size(); ++i) {
        if (exercise_.events[i].status == EventStatus::Pending) {
            return i;
        }
    }
    return kInvalidEventIndex;
}

} // namespace isynth::practice
