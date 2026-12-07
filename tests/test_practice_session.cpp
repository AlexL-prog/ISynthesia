#include "practice/MusicTheory.h"
#include "practice/PracticeSession.h"
#include "practice/PracticeTypes.h"

#include <cmath>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

using namespace isynth::practice;

namespace {

int gFailureCount = 0;

void expectTrue(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        ++gFailureCount;
    }
}

void expectEqInt(int actual, int expected, const std::string& label) {
    if (actual != expected) {
        std::cerr << "[FAIL] " << label << ": expected " << expected
                  << ", got " << actual << "\n";
        ++gFailureCount;
    }
}

void expectNear(double actual, double expected, double eps, const std::string& label) {
    if (std::abs(actual - expected) > eps) {
        std::cerr << "[FAIL] " << label << ": expected " << expected
                  << ", got " << actual << "\n";
        ++gFailureCount;
    }
}

void testLifecycleAndPausedInput() {
    PracticeConfig cfg{};
    cfg.mode = PracticeModeKind::Wait;
    cfg.bpm = 120;
    cfg.difficulty = PracticeDifficulty::SingleNotePlusBass;
    cfg.keySelection = KeySelection::C;
    cfg.progression = ProgressionType::RoyalRoadVariant;

    PracticeSession session(cfg);
    expectNear(session.playheadBeat(), -PracticeSession::kDefaultLeadInBeats, 1e-9, "initial playheadBeat");
    expectTrue(!session.isRunning(), "initially paused");
    expectTrue(!session.isWaitingAtTarget(), "initially not waiting");
    expectTrue(!session.isFinished(), "initially not finished");
    expectEqInt(session.stats().hitCount, 0, "initial hitCount");
    expectEqInt(session.stats().missCount, 0, "initial missCount");
    expectTrue(session.feedback().kind == FeedbackKind::None, "initial feedback None");

    const std::vector<int> firstTarget = session.expectedTargetMidiNotes();
    expectTrue(!firstTarget.empty(), "expectedTargetMidiNotes non-empty");

    // Paused input must be a no-op
    for (int midi : firstTarget) {
        expectTrue(!session.onNoteOn(midi), "onNoteOn while paused returns false");
    }
    expectEqInt(session.stats().hitCount, 0, "paused onNoteOn does not increment hitCount");
    expectTrue(session.exercise().events[0].status == EventStatus::Pending, "paused event remains Pending");

    // Paused update must not advance playhead
    session.update(2.0);
    expectNear(session.playheadBeat(), -2.0, 1e-9, "paused update keeps playheadBeat");
    expectTrue(!session.isWaitingAtTarget(), "paused update does not enter waiting state");

    // Non-finite / non-positive dtSeconds sanitized cleanly
    session.start();
    expectTrue(session.isRunning(), "start sets running");
    session.update(-1.0);
    session.update(0.0);
    session.update(std::numeric_limits<double>::quiet_NaN());
    session.update(std::numeric_limits<double>::infinity());
    expectNear(session.playheadBeat(), -2.0, 1e-9, "invalid dtSeconds sanitized to 0");

    // Pause preserves playhead
    session.update(0.5); // 120 BPM => 1.0 beat
    expectNear(session.playheadBeat(), -1.0, 1e-9, "playhead advances at 120 BPM");
    session.pause();
    expectTrue(!session.isRunning(), "pause stops running");
    session.update(1.0);
    expectNear(session.playheadBeat(), -1.0, 1e-9, "pause preserves playhead");

    // Lead-in update while unstarted/reset
    session.setLeadInBeats(1.0);
    session.restart(true);
    expectNear(session.playheadBeat(), -1.0, 1e-9, "restart uses updated lead-in beats");
    expectTrue(session.isRunning(), "restart starts running immediately");
}

void testWaitModeSingleAndChordInputs() {
    PracticeConfig cfg{};
    cfg.mode = PracticeModeKind::Wait;
    cfg.bpm = 120; // 2.0 beats/sec
    cfg.difficulty = PracticeDifficulty::ChordPlusVoiceLeading;
    cfg.timeSignature = TimeSignatureKind::FourFour;
    cfg.keySelection = KeySelection::C;
    cfg.progression = ProgressionType::JustTheTwoOfUs;

    PracticeSession session(cfg);
    session.start();

    // Advance by 5 seconds (10 beats): must clamp strictly at event[0].beatStart (0.0)
    session.update(5.0);
    expectNear(session.playheadBeat(), 0.0, 1e-9, "Wait mode clamps at event[0].beatStart");
    expectTrue(session.isWaitingAtTarget(), "Wait mode sets isWaitingAtTarget");
    expectTrue(session.feedback().kind == FeedbackKind::Waiting, "Wait mode shows Waiting feedback");

    // Further updates keep playhead pinned
    session.update(5.0);
    expectNear(session.playheadBeat(), 0.0, 1e-9, "Wait mode stays pinned while waiting");
    expectTrue(session.isWaitingAtTarget(), "still waiting at target");

    const std::vector<int> chordNotes = session.expectedTargetMidiNotes();
    expectEqInt(static_cast<int>(chordNotes.size()), 4, "ChordPlusVoiceLeading event[0] has 4 notes");

    // Sequential input with noteOff between clicks (mouse input pattern) + re-strike of matched note
    expectTrue(session.onNoteOn(chordNotes[0]), "first note latches");
    session.onNoteOff(chordNotes[0]);
    expectTrue(session.isWaitingAtTarget(), "still waiting after 1/4 notes");

    expectTrue(!session.onNoteOn(chordNotes[0]), "re-pressing already matched note does not change state");
    expectTrue(session.isWaitingAtTarget(), "still waiting after duplicate press");

    expectTrue(session.onNoteOn(chordNotes[1]), "second note latches");
    session.onNoteOff(chordNotes[1]);
    expectTrue(session.onNoteOn(chordNotes[2]), "third note latches");
    session.onNoteOff(chordNotes[2]);
    expectEqInt(session.stats().hitCount, 0, "hitCount still 0 until all chord notes latched");

    // Final note completes chord and unpauses
    expectTrue(session.onNoteOn(chordNotes[3]), "fourth note completes chord");
    expectEqInt(session.stats().hitCount, 1, "hitCount incremented on full chord");
    expectEqInt(session.stats().streak, 1, "streak incremented");
    expectEqInt(session.stats().bestStreak, 1, "bestStreak updated");
    expectTrue(!session.isWaitingAtTarget(), "unpaused after chord hit");
    expectTrue(session.exercise().events[0].status == EventStatus::Hit, "event[0] marked Hit");
    expectTrue(session.feedback().kind == FeedbackKind::Hit, "Hit feedback triggered");
    expectNear(session.feedback().remainingSeconds, PracticeSession::kFeedbackDurationSec, 1e-9, "Hit feedback timer set");

    // Scrolling resumes toward event[1]
    const double nextBeat = session.exercise().events[1].beatStart;
    session.update(0.25); // +0.5 beats
    expectNear(session.playheadBeat(), 0.5, 1e-9, "Wait mode resumes scrolling after hit");
    expectTrue(session.feedback().remainingSeconds < PracticeSession::kFeedbackDurationSec, "Hit feedback timer ticks down");

    // Reach event[1]
    session.update(3.0);
    expectNear(session.playheadBeat(), nextBeat, 1e-9, "Wait mode pauses at event[1].beatStart");
    expectTrue(session.isWaitingAtTarget(), "waiting at event[1]");
    expectTrue(session.feedback().kind == FeedbackKind::Waiting, "expired Hit transitions to Waiting");

    // Wrong note while waiting resets streak, does NOT increment missCount, does NOT advance
    int wrongMidi = 24;
    const auto target1 = session.expectedTargetMidiNotes();
    while (std::find(target1.begin(), target1.end(), wrongMidi) != target1.end()) {
        ++wrongMidi;
    }
    expectTrue(!session.onNoteOn(wrongMidi), "wrong note while waiting returns false");
    expectEqInt(session.stats().missCount, 0, "wrong note in Wait mode does not increment missCount");
    expectEqInt(session.stats().streak, 0, "wrong note in Wait mode resets streak");
    expectEqInt(session.stats().bestStreak, 1, "bestStreak preserved");
    expectTrue(session.isWaitingAtTarget(), "still waiting after wrong note");

    // Early hit within hitWindowBeats() before reaching event[2].beatStart
    for (int midi : target1) {
        session.onNoteOn(midi);
    }
    const double beat2 = session.exercise().events[2].beatStart;
    const double approachBeat = beat2 - 0.5 * session.hitWindowBeats();
    const double dtToApproach = (approachBeat - session.playheadBeat()) / 2.0; // 120 BPM = 2 beats/s
    session.update(dtToApproach);
    expectTrue(!session.isWaitingAtTarget(), "approaching event[2] within hit window");
    for (int midi : session.expectedTargetMidiNotes()) {
        expectTrue(session.onNoteOn(midi), "early hit within hitWindowBeats matches");
    }
    expectTrue(session.exercise().events[2].status == EventStatus::Hit, "event[2] marked Hit early");
    session.update(0.5); // Moves smoothly past beat2 without stopping at beat2!
    expectTrue(session.playheadBeat() > beat2, "playhead passes pre-hit event[2] smoothly");
}

void testContinuousModeTimingHitAndMiss() {
    struct TsCase {
        TimeSignatureKind ts;
        int bpm;
        double dtSeconds;
        double expectedBeats;
    };
    const TsCase cases[] = {
        {TimeSignatureKind::TwoFour,    90,  0.5, 0.75},
        {TimeSignatureKind::FourFour,   120, 0.5, 1.00},
        {TimeSignatureKind::ThreeEight, 60,  0.5, 0.50},
    };

    for (const auto& c : cases) {
        PracticeConfig cfg{};
        cfg.mode = PracticeModeKind::Continuous;
        cfg.bpm = c.bpm;
        cfg.timeSignature = c.ts;
        cfg.difficulty = PracticeDifficulty::SingleNotePlusBass;
        cfg.keySelection = KeySelection::C;
        cfg.progression = ProgressionType::RoyalRoadVariant;

        PracticeSession session(cfg);
        session.start();
        const double startBeat = session.playheadBeat();
        session.update(c.dtSeconds);
        expectNear(session.playheadBeat(), startBeat + c.expectedBeats, 1e-9, "Continuous mode BPM scroll rate");
        expectTrue(!session.isWaitingAtTarget(), "Continuous mode never sets waitingAtTarget");
    }

    // Verify adaptive hitWindowBeats for Arpeggio (0.5 beat gap -> 0.20) vs Chord (2.0 beat gap -> 0.35)
    {
        PracticeConfig arpCfg{};
        arpCfg.difficulty = PracticeDifficulty::ArpeggioPlusVoiceLeading;
        arpCfg.timeSignature = TimeSignatureKind::FourFour;
        PracticeSession arpSession(arpCfg);
        expectNear(arpSession.hitWindowBeats(), 0.20, 1e-9, "Arpeggio 0.5-beat gap hitWindowBeats == 0.20");

        PracticeConfig chordCfg{};
        chordCfg.difficulty = PracticeDifficulty::ChordPlusVoiceLeading;
        chordCfg.timeSignature = TimeSignatureKind::FourFour;
        PracticeSession chordSession(chordCfg);
        expectNear(chordSession.hitWindowBeats(), 0.35, 1e-9, "Chord >=1.0-beat gap hitWindowBeats == 0.35");
    }

    // Verify hit registration and miss detection in Continuous mode
    PracticeConfig cfg{};
    cfg.mode = PracticeModeKind::Continuous;
    cfg.bpm = 60; // 1.0 beat/sec
    cfg.difficulty = PracticeDifficulty::SingleNotePlusBass;
    cfg.timeSignature = TimeSignatureKind::FourFour;
    cfg.keySelection = KeySelection::C;
    cfg.progression = ProgressionType::Sunny;

    PracticeSession session(cfg);
    session.start();

    // Scroll to beat -0.1 (within hitWindowBeats of event[0] at 0.0)
    session.update(1.9);
    expectNear(session.playheadBeat(), -0.1, 1e-9, "playhead at -0.1");

    // Hit event[0]
    for (int midi : session.expectedTargetMidiNotes()) {
        expectTrue(session.onNoteOn(midi), "timely Continuous hit matches");
    }
    expectEqInt(session.stats().hitCount, 1, "Continuous hitCount == 1");
    expectEqInt(session.stats().streak, 1, "Continuous streak == 1");
    expectTrue(session.exercise().events[0].status == EventStatus::Hit, "event[0] Hit");

    // Let event[1] (at beatStart = 2.0) pass beyond beatStart + hitWindowBeats (2.35)
    const double ev1Beat = session.exercise().events[1].beatStart;
    const double pastEv1 = ev1Beat + session.hitWindowBeats() + 0.05;
    session.update(pastEv1 - session.playheadBeat());
    expectTrue(session.exercise().events[1].status == EventStatus::Missed, "unplayed event[1] marked Missed");
    expectEqInt(session.stats().missCount, 1, "Continuous missCount == 1");
    expectEqInt(session.stats().streak, 0, "Continuous streak reset on miss");
    expectTrue(session.feedback().kind == FeedbackKind::Miss, "Miss feedback triggered");

    // Feedback timer expires after kFeedbackDurationSec
    session.update(PracticeSession::kFeedbackDurationSec + 0.01);
    expectTrue(session.feedback().kind == FeedbackKind::None, "Miss feedback expires cleanly");

    // Large dt jumping over multiple events marks all passed Pending events as Missed
    const int prevMisses = session.stats().missCount;
    session.update(10.0); // Jumps over several remaining events
    expectTrue(session.stats().missCount > prevMisses + 1, "large dt marks multiple skipped events Missed");
}

void testLoopingCompletionAndReconfiguration() {
    // 1. Finite completion (loopEnabled = false)
    PracticeConfig cfg{};
    cfg.mode = PracticeModeKind::Continuous;
    cfg.bpm = 120; // 2.0 beats/sec
    cfg.difficulty = PracticeDifficulty::SingleNotePlusBass;
    cfg.timeSignature = TimeSignatureKind::ThreeEight; // 8 bars * 1.5 = 12.0 beats
    cfg.keySelection = KeySelection::G;
    cfg.progression = ProgressionType::FlatSevenCadence;
    cfg.loopEnabled = false;

    PracticeSession session(cfg);
    session.start();
    // Advance past entire 12-beat exercise + lead-in (2.0 + 12.0 = 14.0 beats => 7.0s at 120 BPM)
    session.update(8.0);
    expectTrue(session.isFinished(), "finite session finishes at totalQuarterBeats");
    expectTrue(!session.isRunning(), "finished session stops running");
    expectTrue(session.expectedTargetMidiNotes().empty(), "finished session has no expectedTargetMidiNotes");
    const int missesBeforeRestart = session.stats().missCount;
    expectEqInt(missesBeforeRestart, static_cast<int>(session.exercise().events.size()), "all events accounted as Missed");

    // Calling start() when finished restarts preserving score
    session.start();
    expectTrue(session.isRunning(), "start() after finish restarts running");
    expectTrue(!session.isFinished(), "finished flag cleared");
    expectNear(session.playheadBeat(), -PracticeSession::kDefaultLeadInBeats, 1e-9, "playhead reset to -leadInBeats");
    expectEqInt(session.stats().missCount, missesBeforeRestart, "start() after finish preserves stats");

    // 2. Looping (loopEnabled = true) wraps cleanly and preserves stats
    session.setLoopEnabled(true);
    session.update(8.0);
    expectTrue(session.isRunning(), "looping session stays running");
    expectTrue(!session.isFinished(), "looping session does not set finished");
    expectNear(session.playheadBeat(), -PracticeSession::kDefaultLeadInBeats, 1e-9, "loop wrap resets playhead to -leadInBeats");
    expectEqInt(session.stats().missCount, missesBeforeRestart * 2, "loop wrap preserves & accumulates stats");
    for (const auto& ev : session.exercise().events) {
        expectTrue(ev.status == EventStatus::Pending && ev.matchedNoteMask == 0u, "loop wrap resets all events to Pending");
    }

    // 3. Mode switch from Wait while waitingAtTarget clears waiting state
    session.setMode(PracticeModeKind::Wait);
    session.restart(true);
    session.update(2.0); // Reach beat 0.0 and pause
    expectTrue(session.isWaitingAtTarget(), "waiting at target in Wait mode");
    session.setMode(PracticeModeKind::Continuous);
    expectTrue(!session.isWaitingAtTarget(), "switching to Continuous clears waitingAtTarget");
    expectTrue(session.feedback().kind != FeedbackKind::Waiting, "switching to Continuous clears Waiting feedback");

    // 4. BPM clamping & smooth update
    session.setBpm(10);
    expectEqInt(session.config().bpm, kMinBpm, "BPM clamped to kMinBpm");
    session.setBpm(500);
    expectEqInt(session.config().bpm, kMaxBpm, "BPM clamped to kMaxBpm");

    // 5. advanceRandomKeySeed & setters regenerate exercise cleanly
    session.setKeySelection(KeySelection::Random);
    const uint32_t seedBefore = session.config().randomKeySeed;
    session.advanceRandomKeySeed();
    expectTrue(session.config().randomKeySeed == nextRandomKeySeed(seedBefore), "advanceRandomKeySeed updates seed");
    expectNear(session.playheadBeat(), -PracticeSession::kDefaultLeadInBeats, 1e-9, "advanceRandomKeySeed resets playhead");

    session.setBaseOctave(1);
    const PlayableWindow win1 = computePlayableWindow(1);
    for (const auto& ev : session.exercise().events) {
        for (const auto& n : ev.notes) {
            expectTrue(n.midiNote >= win1.lowMidi && n.midiNote <= win1.highMidi, "setBaseOctave(1) fits window");
            expectTrue(n.clef == Clef::Bass, "setBaseOctave(1) uses Bass clef");
        }
    }

    session.setDifficulty(PracticeDifficulty::ArpeggioPlusVoiceLeading);
    expectTrue(session.exercise().difficulty == PracticeDifficulty::ArpeggioPlusVoiceLeading, "setDifficulty updates exercise");

    session.setTimeSignature(TimeSignatureKind::SixEight);
    expectTrue(session.exercise().timeSignature.kind == TimeSignatureKind::SixEight, "setTimeSignature updates exercise");

    session.setProgression(ProgressionType::Sunny);
    expectTrue(session.exercise().progression == ProgressionType::Sunny, "setProgression updates exercise");
}

} // namespace

int main() {
    testLifecycleAndPausedInput();
    testWaitModeSingleAndChordInputs();
    testContinuousModeTimingHitAndMiss();
    testLoopingCompletionAndReconfiguration();

    if (gFailureCount == 0) {
        std::cout << "All M2 PracticeSession tests PASSED.\n";
        return 0;
    }

    std::cerr << gFailureCount << " test(s) FAILED.\n";
    return 1;
}
