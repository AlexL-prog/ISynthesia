#include "practice/AnimeProgressionGenerator.h"
#include "practice/MusicTheory.h"
#include "practice/PracticeTypes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <set>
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

void expectEqStr(const std::string& actual, const std::string& expected, const std::string& label) {
    if (actual != expected) {
        std::cerr << "[FAIL] " << label << ": expected \"" << expected
                  << "\", got \"" << actual << "\"\n";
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

std::vector<std::string> extractBarChordLabels(const PracticeExercise& ex) {
    std::vector<std::string> labels;
    for (const auto& ev : ex.events) {
        if (!ev.chordLabel.empty()) {
            labels.push_back(ev.chordLabel);
        }
    }
    return labels;
}

void testKeyListsAndSeedDeterminism() {
    const auto keys = selectableKeysOrdered();
    expectEqInt(static_cast<int>(keys.size()), 13, "selectableKeysOrdered count");
    expectTrue(keys[0] == KeySelection::Random, "index 0 must be Random");
    expectEqStr(keySelectionLabel(keys[0]), "Random", "index 0 label");
    expectEqStr(keySelectionLabel(KeySelection::FSharp), "F#", "FSharp label");
    expectEqStr(resolvedKeyLabel(ResolvedKey::FSharp), "F#", "ResolvedKey::FSharp label");

    const std::array<KeySelection, 13> expectedOrder = {
        KeySelection::Random, KeySelection::C, KeySelection::Db, KeySelection::D,
        KeySelection::Eb, KeySelection::E, KeySelection::F, KeySelection::FSharp,
        KeySelection::G, KeySelection::Ab, KeySelection::A, KeySelection::Bb, KeySelection::B
    };
    const std::array<const char*, 13> expectedLabels = {
        "Random", "C", "Db", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"
    };
    for (size_t i = 0; i < expectedOrder.size(); ++i) {
        expectTrue(keys[i] == expectedOrder[i], "selectableKeysOrdered order");
        expectEqStr(keySelectionLabel(keys[i]), expectedLabels[i], "keySelectionLabel order");
    }

    // Deterministic random key resolution & nextRandomKeySeed
    PracticeConfig cfg{};
    cfg.keySelection = KeySelection::Random;
    cfg.randomKeySeed = 0x4153594Eu;
    cfg.progression = ProgressionType::JustTheTwoOfUs;
    cfg.difficulty = PracticeDifficulty::ChordPlusVoiceLeading;

    const PracticeExercise ex1 = AnimeProgressionGenerator::generate(cfg);
    const PracticeExercise ex2 = AnimeProgressionGenerator::generate(cfg);
    expectTrue(ex1.resolvedKey == ex2.resolvedKey, "identical config -> identical resolvedKey");
    expectEqInt(static_cast<int>(ex1.events.size()), static_cast<int>(ex2.events.size()), "identical event count");
    for (size_t i = 0; i < ex1.events.size(); ++i) {
        expectNear(ex1.events[i].beatStart, ex2.events[i].beatStart, 1e-9, "deterministic beatStart");
        expectEqStr(ex1.events[i].chordLabel, ex2.events[i].chordLabel, "deterministic chordLabel");
        expectEqInt(static_cast<int>(ex1.events[i].notes.size()), static_cast<int>(ex2.events[i].notes.size()), "deterministic note count");
        for (size_t j = 0; j < ex1.events[i].notes.size(); ++j) {
            expectEqInt(ex1.events[i].notes[j].midiNote, ex2.events[i].notes[j].midiNote, "deterministic midiNote");
            expectEqInt(ex1.events[i].notes[j].diatonicStep, ex2.events[i].notes[j].diatonicStep, "deterministic diatonicStep");
        }
    }

    // Advancing seed covers multiple keys deterministically
    std::set<int> seenKeys;
    uint32_t seed = cfg.randomKeySeed;
    for (int i = 0; i < 64; ++i) {
        const ResolvedKey rk = resolveKeySelection(KeySelection::Random, seed);
        seenKeys.insert(static_cast<int>(rk));
        seed = nextRandomKeySeed(seed);
    }
    expectTrue(seenKeys.size() >= 10, "nextRandomKeySeed explores nearly all 12 keys");
}

void testKeySignaturesAndSpelling() {
    // Sharp key sig: F# (6 sharps)
    const KeySignatureInfo fSharpSig = keySignatureFor(ResolvedKey::FSharp);
    expectEqInt(fSharpSig.accidentalsCount, 6, "F# accidentalsCount");
    expectTrue((fSharpSig.staffSteps == std::vector<int>{38, 35, 39, 36, 33, 37}), "F# treble staffSteps");
    expectTrue((fSharpSig.bassStaffSteps == std::vector<int>{24, 21, 25, 22, 19, 23}), "F# bass staffSteps");

    // Flat key sig: Db (5 flats)
    const KeySignatureInfo dbSig = keySignatureFor(ResolvedKey::Db);
    expectEqInt(dbSig.accidentalsCount, -5, "Db accidentalsCount");
    expectTrue((dbSig.staffSteps == std::vector<int>{34, 37, 33, 36, 32}), "Db treble staffSteps");
    expectTrue((dbSig.bassStaffSteps == std::vector<int>{20, 23, 19, 22, 18}), "Db bass staffSteps");

    // Enharmonic fallback (|alter| <= 1) for double-sharp spellings (e.g. C## in F# -> D, F## in B -> G)
    const std::array<int, 7> naturalPc = {0, 2, 4, 5, 7, 9, 11};
    {
        // MIDI 62 (D4) spelled with preferredLetter=0 (C -> C##) in F# major must wrap to D4 (letter 1, step 29, Natural)
        const StaffNote n = spellNote(62, 0, Clef::Treble, false, fSharpSig);
        expectEqInt(n.diatonicStep, 4 * 7 + 1, "C## wraps to D4 diatonicStep");
        expectTrue(n.accidental == Accidental::Natural, "D4 in F# major requires Natural accidental");
        const int letter = n.diatonicStep % 7;
        const int octave = n.diatonicStep / 7;
        const int alter = (n.midiNote - (octave + 1) * 12 - naturalPc[static_cast<size_t>(letter)]);
        expectTrue(alter >= -1 && alter <= 1, "C## fallback |alter| <= 1");
    }
    {
        // MIDI 67 (G4) spelled with preferredLetter=3 (F -> F##) in B major must wrap to G4 (letter 4, step 32, Natural)
        const KeySignatureInfo bSig = keySignatureFor(ResolvedKey::B);
        const StaffNote n = spellNote(67, 3, Clef::Treble, false, bSig);
        expectEqInt(n.diatonicStep, 4 * 7 + 4, "F## wraps to G4 diatonicStep");
        expectTrue(n.accidental == Accidental::Natural, "G4 in B major requires Natural accidental");
    }
    {
        // MIDI 58 (Bb3) spelled with preferredLetter=0 (C -> Cbb) in C major wraps to Bb3 (letter 6, step 27, Flat)
        const KeySignatureInfo cSig = keySignatureFor(ResolvedKey::C);
        const StaffNote n = spellNote(58, 0, Clef::Treble, false, cSig);
        expectEqInt(n.diatonicStep, 3 * 7 + 6, "Cbb wraps to Bb3 diatonicStep");
        expectTrue(n.accidental == Accidental::Flat, "Bb3 in C major requires Flat accidental");
    }

    // Accidental checks inside generated progressions
    // 1. E7 in C major has G# (Accidental::Sharp)
    {
        PracticeConfig cfg{};
        cfg.keySelection = KeySelection::C;
        cfg.progression = ProgressionType::RoyalRoadVariant;
        cfg.difficulty = PracticeDifficulty::ChordPlusVoiceLeading;
        const PracticeExercise ex = AnimeProgressionGenerator::generate(cfg);
        bool foundGSharp = false;
        for (const auto& ev : ex.events) {
            if (ev.chordLabel == "E7") {
                for (const auto& n : ev.notes) {
                    if (n.midiNote % 12 == 8 && n.accidental == Accidental::Sharp) {
                        foundGSharp = true;
                    }
                }
            }
        }
        expectTrue(foundGSharp, "E7 in C major produces G# accidental");
    }

    // 2. Bbmaj7 in C major has Bb (Accidental::Flat)
    {
        PracticeConfig cfg{};
        cfg.keySelection = KeySelection::C;
        cfg.progression = ProgressionType::FlatSevenCadence;
        cfg.difficulty = PracticeDifficulty::ChordPlusVoiceLeading;
        const PracticeExercise ex = AnimeProgressionGenerator::generate(cfg);
        bool foundBb = false;
        for (const auto& ev : ex.events) {
            if (ev.chordLabel == "Bbmaj7") {
                for (const auto& n : ev.notes) {
                    if (n.midiNote % 12 == 10 && n.accidental == Accidental::Flat) {
                        foundBb = true;
                    }
                }
            }
        }
        expectTrue(foundBb, "Bbmaj7 in C major produces Bb accidental");
    }

    // 3. Fmaj7 / G7 in G major produces F natural (Accidental::Natural)
    {
        PracticeConfig cfg{};
        cfg.keySelection = KeySelection::G;
        cfg.progression = ProgressionType::FlatSevenCadence;
        cfg.difficulty = PracticeDifficulty::ChordPlusVoiceLeading;
        const PracticeExercise ex = AnimeProgressionGenerator::generate(cfg);
        bool foundFNatural = false;
        for (const auto& ev : ex.events) {
            if (ev.chordLabel == "Fmaj7") {
                for (const auto& n : ev.notes) {
                    if (n.midiNote % 12 == 5 && n.accidental == Accidental::Natural) {
                        foundFNatural = true;
                    }
                }
            }
        }
        expectTrue(foundFNatural, "bVII (Fmaj7) in G major produces F natural accidental");
    }
}

void testAnimeProgressions() {
    PracticeConfig cfg{};
    cfg.keySelection = KeySelection::C;
    cfg.difficulty = PracticeDifficulty::ChordPlusVoiceLeading;
    cfg.timeSignature = TimeSignatureKind::FourFour;

    // 1. RoyalRoadVariant: IV-V-III-IV
    {
        cfg.progression = ProgressionType::RoyalRoadVariant;
        const auto labels = extractBarChordLabels(AnimeProgressionGenerator::generate(cfg));
        expectEqInt(static_cast<int>(labels.size()), 8, "RoyalRoadVariant 8 bars");
        expectEqStr(labels[0], "Fmaj7", "RoyalRoad bar 1 (IV)");
        expectEqStr(labels[1], "G7", "RoyalRoad bar 2 (V)");
        expectEqStr(labels[2], "E7", "RoyalRoad bar 3 (III)");
        expectEqStr(labels[3], "Fmaj7", "RoyalRoad bar 4 (IV)");
    }

    // 2. FlatSevenCadence: features bVII
    {
        cfg.progression = ProgressionType::FlatSevenCadence;
        const auto labels = extractBarChordLabels(AnimeProgressionGenerator::generate(cfg));
        expectEqInt(static_cast<int>(labels.size()), 8, "FlatSevenCadence 8 bars");
        expectEqStr(labels[0], "Am7", "FlatSeven bar 1");
        expectEqStr(labels[1], "Fmaj7", "FlatSeven bar 2");
        expectEqStr(labels[2], "Bbmaj7", "FlatSeven bar 3 (bVII)");
        expectEqStr(labels[3], "Cmaj7", "FlatSeven bar 4 (I)");
    }

    // 3. JustTheTwoOfUs: IVmaj7 - III7 - vi7 - I7
    {
        cfg.progression = ProgressionType::JustTheTwoOfUs;
        const auto labels = extractBarChordLabels(AnimeProgressionGenerator::generate(cfg));
        expectEqInt(static_cast<int>(labels.size()), 8, "JustTheTwoOfUs 8 bars");
        expectEqStr(labels[0], "Fmaj7", "JTTU bar 1 (IVmaj7)");
        expectEqStr(labels[1], "E7", "JTTU bar 2 (III7)");
        expectEqStr(labels[2], "Am7", "JTTU bar 3 (vi7)");
        expectEqStr(labels[3], "C7", "JTTU bar 4 (I7)");
    }

    // 4. Sunny: vi7 - I7 - IVmaj7 - III7
    {
        cfg.progression = ProgressionType::Sunny;
        const auto labels = extractBarChordLabels(AnimeProgressionGenerator::generate(cfg));
        expectEqInt(static_cast<int>(labels.size()), 8, "Sunny 8 bars");
        expectEqStr(labels[0], "Am7", "Sunny bar 1 (vi7)");
        expectEqStr(labels[1], "C7", "Sunny bar 2 (I7)");
        expectEqStr(labels[2], "Fmaj7", "Sunny bar 3 (IVmaj7)");
        expectEqStr(labels[3], "E7", "Sunny bar 4 (III7)");
    }

    // 5. AllAnime: 16-bar etude cycling all 4
    {
        cfg.progression = ProgressionType::AllAnime;
        const auto labels = extractBarChordLabels(AnimeProgressionGenerator::generate(cfg));
        expectEqInt(static_cast<int>(labels.size()), 16, "AllAnime 16 bars");
        const std::vector<std::string> expected16 = {
            "Fmaj7", "G7", "E7", "Fmaj7",
            "Am7", "Fmaj7", "Bbmaj7", "Cmaj7",
            "Fmaj7", "E7", "Am7", "C7",
            "Am7", "C7", "Fmaj7", "E7"
        };
        for (size_t i = 0; i < expected16.size(); ++i) {
            expectEqStr(labels[i], expected16[i], "AllAnime bar " + std::to_string(i + 1));
        }
    }
}

void testDifficultiesAndVoiceLeading() {
    PracticeConfig cfg{};
    cfg.keySelection = KeySelection::C;
    cfg.progression = ProgressionType::JustTheTwoOfUs;
    cfg.timeSignature = TimeSignatureKind::FourFour;
    cfg.baseOctave = 3;

    cfg.difficulty = PracticeDifficulty::SingleNotePlusBass;
    const PracticeExercise singleEx = AnimeProgressionGenerator::generate(cfg);

    cfg.difficulty = PracticeDifficulty::ChordPlusVoiceLeading;
    const PracticeExercise chordEx = AnimeProgressionGenerator::generate(cfg);

    cfg.difficulty = PracticeDifficulty::ArpeggioPlusVoiceLeading;
    const PracticeExercise arpEx = AnimeProgressionGenerator::generate(cfg);

    cfg.difficulty = PracticeDifficulty::ComplexJumpsPlusVoiceLeading;
    const PracticeExercise jumpEx = AnimeProgressionGenerator::generate(cfg);

    // Distinct event counts / texture densities
    expectEqInt(static_cast<int>(singleEx.events.size()), 16, "SingleNotePlusBass 4/4 events");
    expectEqInt(static_cast<int>(chordEx.events.size()), 16, "ChordPlusVoiceLeading 4/4 events");
    expectEqInt(static_cast<int>(arpEx.events.size()), 64, "ArpeggioPlusVoiceLeading 4/4 events");
    expectEqInt(static_cast<int>(jumpEx.events.size()), 32, "ComplexJumpsPlusVoiceLeading 4/4 events");

    for (const auto& ev : singleEx.events) {
        expectTrue(ev.notes.size() <= 2, "SingleNotePlusBass has <= 2 notes per event");
    }
    for (const auto& ev : arpEx.events) {
        expectEqInt(static_cast<int>(ev.notes.size()), 1, "ArpeggioPlusVoiceLeading has 1 note per event");
    }
    expectEqInt(static_cast<int>(chordEx.events[0].notes.size()), 4, "ChordPlusVoiceLeading downbeat has bass + 3 upper notes");

    // Verify smooth voice leading on ChordPlusVoiceLeading upper-voice transitions
    std::vector<std::vector<int>> barUpperVoicings;
    for (const auto& ev : chordEx.events) {
        if (!ev.chordLabel.empty()) {
            std::vector<int> upper;
            for (const auto& n : ev.notes) {
                if (!n.isBassVoice) {
                    upper.push_back(n.midiNote);
                }
            }
            expectEqInt(static_cast<int>(upper.size()), 3, "3 upper chord tones");
            barUpperVoicings.push_back(upper);
        }
    }
    for (size_t i = 1; i < barUpperVoicings.size(); ++i) {
        int totalMove = 0;
        for (size_t j = 0; j < 3; ++j) {
            totalMove += std::abs(barUpperVoicings[i][j] - barUpperVoicings[i - 1][j]);
        }
        expectTrue(totalMove <= 8, "Voice leading upper-voice total distance <= 8 semitones");
    }

    // Verify ComplexJumps features bass jumps & 9th extensions (D5 / D4 on C7/Fmaj7 etc.)
    bool hasBassJump = false;
    std::set<int> bassNotes;
    for (const auto& ev : jumpEx.events) {
        for (const auto& n : ev.notes) {
            if (n.isBassVoice) {
                bassNotes.insert(n.midiNote);
            }
        }
        if (ev.chordLabel.empty() && ev.notes.size() == 3) {
            // Check 9th extension pitch class is present in at least one jump chord
            for (const auto& n : ev.notes) {
                if (n.midiNote % 12 == 7 || n.midiNote % 12 == 6 || n.midiNote % 12 == 11 || n.midiNote % 12 == 2) {
                    hasBassJump = true;
                }
            }
        }
    }
    expectTrue(bassNotes.size() >= 4 && hasBassJump, "ComplexJumps includes bass leaps and upper extensions");
}

void testTimeSignaturesAndBarlines() {
    struct TsExpectation {
        TimeSignatureKind kind;
        double measureBeats;
        double totalBeats;
    };
    const std::array<TsExpectation, 5> cases = {{
        {TimeSignatureKind::TwoFour,    2.0, 16.0},
        {TimeSignatureKind::ThreeFour,  3.0, 24.0},
        {TimeSignatureKind::FourFour,   4.0, 32.0},
        {TimeSignatureKind::ThreeEight, 1.5, 12.0},
        {TimeSignatureKind::SixEight,   3.0, 24.0},
    }};

    for (const auto& c : cases) {
        for (int d = 0; d < static_cast<int>(PracticeDifficulty::Count); ++d) {
            PracticeConfig cfg{};
            cfg.keySelection = KeySelection::C;
            cfg.progression = ProgressionType::RoyalRoadVariant;
            cfg.difficulty = static_cast<PracticeDifficulty>(d);
            cfg.timeSignature = c.kind;

            const PracticeExercise ex = AnimeProgressionGenerator::generate(cfg);
            expectNear(ex.timeSignature.measureQuarterBeats(), c.measureBeats, 1e-9, "measureQuarterBeats");
            expectNear(ex.totalQuarterBeats, c.totalBeats, 1e-9, "totalQuarterBeats");
            expectEqInt(static_cast<int>(ex.barlines.size()), 8, "8 barlines for single progression");

            for (size_t b = 0; b < ex.barlines.size(); ++b) {
                expectNear(ex.barlines[b].beat, static_cast<double>(b) * c.measureBeats, 1e-9, "barline beat");
                expectEqInt(ex.barlines[b].measureNumber, static_cast<int>(b) + 1, "barline measureNumber");
            }

            // Events cover [0, totalQuarterBeats] contiguously without overlaps
            double expectedStart = 0.0;
            for (const auto& ev : ex.events) {
                expectNear(ev.beatStart, expectedStart, 1e-9, "contiguous beatStart");
                expectTrue(ev.durationBeats > 0.0, "positive durationBeats");
                expectedStart += ev.durationBeats;
            }
            expectNear(expectedStart, c.totalBeats, 1e-9, "sum of event durations == totalQuarterBeats");
        }
    }
}

void testRangeAndClefInvariantsExhaustive() {
    const std::array<KeySelection, 12> concreteKeys = {
        KeySelection::C, KeySelection::Db, KeySelection::D, KeySelection::Eb,
        KeySelection::E, KeySelection::F, KeySelection::FSharp, KeySelection::G,
        KeySelection::Ab, KeySelection::A, KeySelection::Bb, KeySelection::B
    };

    for (int p = 0; p < static_cast<int>(ProgressionType::Count); ++p) {
        for (int d = 0; d < static_cast<int>(PracticeDifficulty::Count); ++d) {
            for (int t = 0; t < static_cast<int>(TimeSignatureKind::Count); ++t) {
                for (const KeySelection key : concreteKeys) {
                    for (int baseOct = 1; baseOct <= 6; ++baseOct) {
                        PracticeConfig cfg{};
                        cfg.progression = static_cast<ProgressionType>(p);
                        cfg.difficulty = static_cast<PracticeDifficulty>(d);
                        cfg.timeSignature = static_cast<TimeSignatureKind>(t);
                        cfg.keySelection = key;
                        cfg.baseOctave = baseOct;

                        const PlayableWindow win = computePlayableWindow(baseOct);
                        const PracticeExercise ex = AnimeProgressionGenerator::generate(cfg);

                        expectTrue(!ex.events.empty(), "exercise must have events");
                        for (const auto& ev : ex.events) {
                            expectTrue(!ev.notes.empty() && ev.notes.size() <= 32, "event note count in 1..32");
                            int prevMidi = -1;
                            for (const auto& n : ev.notes) {
                                expectTrue(n.midiNote >= kMinPlayableMidi && n.midiNote <= kMaxPlayableMidi,
                                           "midiNote strictly in [24, 84]");
                                expectTrue(n.midiNote >= win.lowMidi && n.midiNote <= win.highMidi,
                                           "midiNote strictly inside PlayableWindow");
                                expectTrue(n.midiNote > prevMidi,
                                           "event notes strictly sorted and unique");
                                prevMidi = n.midiNote;

                                if (baseOct == 1) {
                                    expectTrue(n.clef == Clef::Bass, "baseOctave == 1 keeps all notes on Bass clef");
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // Explicit PlayableWindow bounds checks
    {
        const auto w3 = computePlayableWindow(3);
        expectEqInt(w3.lowMidi, 48, "baseOctave 3 lowMidi");
        expectEqInt(w3.highMidi, 79, "baseOctave 3 highMidi");
        const auto w5 = computePlayableWindow(5);
        expectEqInt(w5.lowMidi, 72, "baseOctave 5 lowMidi");
        expectEqInt(w5.highMidi, 84, "baseOctave 5 highMidi");
        const auto w6 = computePlayableWindow(6);
        expectEqInt(w6.lowMidi, 60, "baseOctave 6 fallback lowMidi");
        expectEqInt(w6.highMidi, 84, "baseOctave 6 fallback highMidi");
    }
}

} // namespace

int main() {
    testKeyListsAndSeedDeterminism();
    testKeySignaturesAndSpelling();
    testAnimeProgressions();
    testDifficultiesAndVoiceLeading();
    testTimeSignaturesAndBarlines();
    testRangeAndClefInvariantsExhaustive();

    if (gFailureCount == 0) {
        std::cout << "All M1 AnimeProgressionGenerator & MusicTheory tests PASSED.\n";
        return 0;
    }

    std::cerr << gFailureCount << " test(s) FAILED.\n";
    return 1;
}
