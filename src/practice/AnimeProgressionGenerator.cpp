#include "practice/AnimeProgressionGenerator.h"
#include "practice/MusicTheory.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <vector>

namespace isynth::practice {
namespace {

enum class ChordQuality : uint8_t {
    Maj7 = 0,
    Dom7,
    Min7
};

struct RomanChordSpec {
    int degreeOffset = 0;       // 0=I .. 6=VII
    int rootSemitones = 0;      // Semitones above tonic (0..11)
    ChordQuality quality = ChordQuality::Maj7;
};

struct ChordTone {
    int pitchClass = 0;
    int preferredLetter = 0;
};

struct ConcreteChord {
    std::string symbol;
    ChordTone root{};
    ChordTone third{};
    ChordTone fifth{};
    ChordTone seventh{};
    ChordTone ninth{};
};

struct PitchedTone {
    int midi = 60;
    int preferredLetter = 0;
    bool isBass = false;
};

int wrapPc(int pc) noexcept {
    return ((pc % 12) + 12) % 12;
}

int wrapLetter(int letter) noexcept {
    return ((letter % 7) + 7) % 7;
}

const char* qualitySuffix(ChordQuality q) noexcept {
    switch (q) {
        case ChordQuality::Maj7: return "maj7";
        case ChordQuality::Dom7: return "7";
        case ChordQuality::Min7: return "m7";
        default:                 return "maj7";
    }
}

std::array<int, 5> chordIntervals(ChordQuality q) noexcept {
    switch (q) {
        case ChordQuality::Maj7: return {0, 4, 7, 11, 14};
        case ChordQuality::Dom7: return {0, 4, 7, 10, 14};
        case ChordQuality::Min7: return {0, 3, 7, 10, 14};
        default:                 return {0, 4, 7, 11, 14};
    }
}

ConcreteChord buildConcreteChord(const RomanChordSpec& spec,
                                 int tonicLetter,
                                 int tonicPc) {
    const int rootLetter = wrapLetter(tonicLetter + spec.degreeOffset);
    const int rootPc = wrapPc(tonicPc + spec.rootSemitones);
    const auto intervals = chordIntervals(spec.quality);

    ConcreteChord c{};
    c.symbol = formatRootName(rootLetter, rootPc) + qualitySuffix(spec.quality);
    c.root = {wrapPc(rootPc + intervals[0]), wrapLetter(rootLetter + 0)};
    c.third = {wrapPc(rootPc + intervals[1]), wrapLetter(rootLetter + 2)};
    c.fifth = {wrapPc(rootPc + intervals[2]), wrapLetter(rootLetter + 4)};
    c.seventh = {wrapPc(rootPc + intervals[3]), wrapLetter(rootLetter + 6)};
    c.ninth = {wrapPc(rootPc + intervals[4]), wrapLetter(rootLetter + 1)};
    return c;
}

std::vector<RomanChordSpec> buildProgressionTemplate(ProgressionType prog) {
    // Scale degrees:
    // I=0(0), iii=2(4), III=2(4), IV=3(5), V=4(7), vi=5(9), bVII=6(10)
    constexpr RomanChordSpec kImaj7{0, 0, ChordQuality::Maj7};
    constexpr RomanChordSpec kI7{0, 0, ChordQuality::Dom7};
    constexpr RomanChordSpec kIii7{2, 4, ChordQuality::Min7};
    constexpr RomanChordSpec kIII7{2, 4, ChordQuality::Dom7};
    constexpr RomanChordSpec kIVmaj7{3, 5, ChordQuality::Maj7};
    constexpr RomanChordSpec kV7{4, 7, ChordQuality::Dom7};
    constexpr RomanChordSpec kVi7{5, 9, ChordQuality::Min7};
    constexpr RomanChordSpec kBVIImaj7{6, 10, ChordQuality::Maj7};

    switch (prog) {
        case ProgressionType::RoyalRoadVariant:
            // Explicit IV -> V -> III -> IV at bars 1..4, resolving through IV -> V -> iii -> vi in bars 5..8
            return {kIVmaj7, kV7, kIII7, kIVmaj7, kIVmaj7, kV7, kIii7, kVi7};

        case ProgressionType::FlatSevenCadence:
            // Features bVII cadence (vi7 - IVmaj7 - bVIImaj7 - Imaj7, then IVmaj7 - V7 - bVIImaj7 - Imaj7)
            return {kVi7, kIVmaj7, kBVIImaj7, kImaj7, kIVmaj7, kV7, kBVIImaj7, kImaj7};

        case ProgressionType::JustTheTwoOfUs:
            // IVmaj7 -> III7 -> vi7 -> I7 (2 phrases = 8 bars)
            return {kIVmaj7, kIII7, kVi7, kI7, kIVmaj7, kIII7, kVi7, kI7};

        case ProgressionType::Sunny:
            // vi7 -> I7 -> IVmaj7 -> III7 (2 phrases = 8 bars)
            return {kVi7, kI7, kIVmaj7, kIII7, kVi7, kI7, kIVmaj7, kIII7};

        case ProgressionType::AllAnime:
        default:
            // 16-bar etude cycling all 4 signature anime progressions in deterministic order
            return {
                // RoyalRoadVariant (IV-V-III-IV)
                kIVmaj7, kV7, kIII7, kIVmaj7,
                // FlatSevenCadence (bVII)
                kVi7, kIVmaj7, kBVIImaj7, kImaj7,
                // JustTheTwoOfUs
                kIVmaj7, kIII7, kVi7, kI7,
                // Sunny
                kVi7, kI7, kIVmaj7, kIII7
            };
    }
}

struct VoicingCandidate {
    std::array<PitchedTone, 3> tones{};
};

std::vector<VoicingCandidate> enumerateTriadVoicings(const std::array<ChordTone, 3>& tones,
                                                     int lowMidi,
                                                     int highMidi) {
    std::vector<VoicingCandidate> candidates;
    // All 3 cyclic inversions: (0,1,2), (1,2,0), (2,0,1)
    for (int rot = 0; rot < 3; ++rot) {
        const ChordTone& t0 = tones[static_cast<size_t>(rot)];
        const ChordTone& t1 = tones[static_cast<size_t>((rot + 1) % 3)];
        const ChordTone& t2 = tones[static_cast<size_t>((rot + 2) % 3)];

        for (int m0 = lowMidi; m0 <= highMidi; ++m0) {
            if (wrapPc(m0) != t0.pitchClass) {
                continue;
            }
            int m1 = m0 + 1;
            while (wrapPc(m1) != t1.pitchClass) {
                ++m1;
            }
            int m2 = m1 + 1;
            while (wrapPc(m2) != t2.pitchClass) {
                ++m2;
            }
            if (m2 <= highMidi) {
                VoicingCandidate cand{};
                cand.tones[0] = {m0, t0.preferredLetter, false};
                cand.tones[1] = {m1, t1.preferredLetter, false};
                cand.tones[2] = {m2, t2.preferredLetter, false};
                candidates.push_back(cand);
            }
        }
    }
    return candidates;
}

std::array<PitchedTone, 3> chooseVoiceLedVoicing(const std::array<ChordTone, 3>& tones,
                                                 int lowMidi,
                                                 int highMidi,
                                                 const std::array<PitchedTone, 3>* prevVoicing,
                                                 bool preferHighRegister) {
    auto candidates = enumerateTriadVoicings(tones, lowMidi, highMidi);
    if (candidates.empty()) {
        // Fallback: fold each tone independently into [lowMidi, highMidi]
        std::array<PitchedTone, 3> fallback{};
        for (size_t i = 0; i < 3; ++i) {
            const int target = lowMidi + static_cast<int>(i) * 4;
            int midi = foldPitchToRange(tones[i].pitchClass + 60, lowMidi, highMidi);
            if (std::abs(midi - target) > 6 && midi + 12 <= highMidi) {
                midi += 12;
            }
            fallback[i] = {midi, tones[i].preferredLetter, false};
        }
        std::sort(fallback.begin(), fallback.end(), [](const PitchedTone& a, const PitchedTone& b) {
            return a.midi < b.midi;
        });
        return fallback;
    }

    const double centerTarget = preferHighRegister
        ? (static_cast<double>(lowMidi) + 0.75 * static_cast<double>(highMidi - lowMidi))
        : (0.5 * static_cast<double>(lowMidi + highMidi));

    size_t bestIdx = 0;
    int bestTotalDist = std::numeric_limits<int>::max();
    int bestTopDist = std::numeric_limits<int>::max();
    double bestCenterDist = std::numeric_limits<double>::max();

    for (size_t i = 0; i < candidates.size(); ++i) {
        const auto& c = candidates[i];
        const double center = 0.5 * static_cast<double>(c.tones[0].midi + c.tones[2].midi);
        const double centerDist = std::abs(center - centerTarget);

        if (prevVoicing == nullptr || preferHighRegister) {
            // Initial voicing or high-register jump target: score by register target (and highest top note for jumps)
            const int topBonus = preferHighRegister ? -c.tones[2].midi : 0;
            if (topBonus < bestTotalDist ||
                (topBonus == bestTotalDist && centerDist < bestCenterDist)) {
                bestTotalDist = topBonus;
                bestCenterDist = centerDist;
                bestIdx = i;
            }
        } else {
            const int d0 = std::abs(c.tones[0].midi - (*prevVoicing)[0].midi);
            const int d1 = std::abs(c.tones[1].midi - (*prevVoicing)[1].midi);
            const int d2 = std::abs(c.tones[2].midi - (*prevVoicing)[2].midi);
            const int totalDist = d0 + d1 + d2;
            const int topDist = d2;

            if (totalDist < bestTotalDist ||
                (totalDist == bestTotalDist && topDist < bestTopDist) ||
                (totalDist == bestTotalDist && topDist == bestTopDist && centerDist < bestCenterDist)) {
                bestTotalDist = totalDist;
                bestTopDist = topDist;
                bestCenterDist = centerDist;
                bestIdx = i;
            }
        }
    }

    return candidates[bestIdx].tones;
}

PitchedTone chooseClosestSingleTone(const ChordTone& tone,
                                    int lowMidi,
                                    int highMidi,
                                    int referenceMidi) {
    int bestMidi = foldPitchToRange(tone.pitchClass + 60, lowMidi, highMidi);
    int bestDist = std::numeric_limits<int>::max();
    for (int m = lowMidi; m <= highMidi; ++m) {
        if (wrapPc(m) == tone.pitchClass) {
            const int d = std::abs(m - referenceMidi);
            if (d < bestDist) {
                bestDist = d;
                bestMidi = m;
            }
        }
    }
    return {bestMidi, tone.preferredLetter, false};
}

int chooseBassJumpPitch(int bassRootMidi,
                        const ChordTone& fifthTone,
                        const PlayableWindow& win) {
    // Prefer a fifth jump inside the bass window; fall back to octave or fourth inside [lowMidi, highMidi].
    const int fifthUp = bassRootMidi + 7;
    if (fifthUp >= win.bassLow && fifthUp <= win.bassHigh && fifthUp != bassRootMidi) {
        return fifthUp;
    }
    const int fourthDown = bassRootMidi - 5;
    if (fourthDown >= win.bassLow && fourthDown <= win.bassHigh && fourthDown != bassRootMidi) {
        return fourthDown;
    }
    const int foldedFifth = foldPitchToRange(fifthTone.pitchClass + 36, win.bassLow, win.bassHigh);
    if (foldedFifth != bassRootMidi) {
        return foldedFifth;
    }
    if (bassRootMidi + 12 <= win.highMidi) {
        return bassRootMidi + 12;
    }
    return bassRootMidi;
}

PracticeEvent makeEvent(uint32_t id,
                        double beatStart,
                        double durationBeats,
                        const std::vector<PitchedTone>& rawTones,
                        const std::string& chordLabel,
                        const PlayableWindow& win,
                        const KeySignatureInfo& keySig) {
    PracticeEvent ev{};
    ev.id = id;
    ev.beatStart = beatStart;
    ev.durationBeats = durationBeats;
    ev.chordLabel = chordLabel;
    ev.status = EventStatus::Pending;
    ev.matchedNoteMask = 0;

    std::vector<PitchedTone> resolved;
    resolved.reserve(rawTones.size());

    auto containsMidi = [&resolved](int m) {
        for (const auto& t : resolved) {
            if (t.midi == m) {
                return true;
            }
        }
        return false;
    };

    // Add bass voices first so upper voices yield or shift +12 on narrow-window collisions (e.g. baseOctave==5).
    for (const auto& t : rawTones) {
        if (!t.isBass) {
            continue;
        }
        const int clamped = std::clamp(t.midi, win.lowMidi, win.highMidi);
        if (!containsMidi(clamped)) {
            resolved.push_back({clamped, t.preferredLetter, true});
        }
    }

    for (const auto& t : rawTones) {
        if (t.isBass) {
            continue;
        }
        int m = std::clamp(t.midi, win.lowMidi, win.highMidi);
        if (containsMidi(m) && m + 12 <= win.highMidi && !containsMidi(m + 12)) {
            m += 12;
        }
        if (!containsMidi(m)) {
            resolved.push_back({m, t.preferredLetter, false});
        }
    }

    std::sort(resolved.begin(), resolved.end(), [](const PitchedTone& a, const PitchedTone& b) {
        return a.midi < b.midi;
    });

    for (const auto& t : resolved) {
        const Clef clef = assignClef(t.midi, t.isBass);
        ev.notes.push_back(spellNote(t.midi, t.preferredLetter, clef, t.isBass, keySig));
    }

    return ev;
}

} // namespace

PracticeExercise AnimeProgressionGenerator::generate(const PracticeConfig& config) {
    const ResolvedKey resolvedKey = resolveKeySelection(config.keySelection, config.randomKeySeed);
    const KeySignatureInfo keySig = keySignatureFor(resolvedKey);
    const TimeSignature timeSig = makeTimeSignature(config.timeSignature);
    const int baseOctave = std::clamp(config.baseOctave, 1, 6);
    const PlayableWindow win = computePlayableWindow(baseOctave);

    const int tonicLetter = tonicLetterFor(resolvedKey);
    const int tonicPc = tonicPitchClassFor(resolvedKey);

    const std::vector<RomanChordSpec> specs = buildProgressionTemplate(config.progression);
    const double measureBeats = timeSig.measureQuarterBeats();

    PracticeExercise exercise{};
    exercise.resolvedKey = resolvedKey;
    exercise.keySignature = keySig;
    exercise.timeSignature = timeSig;
    exercise.difficulty = config.difficulty;
    exercise.progression = config.progression;
    exercise.baseOctave = baseOctave;
    exercise.totalQuarterBeats = static_cast<double>(specs.size()) * measureBeats;

    uint32_t nextEventId = 1;
    bool hasPrevVoicing = false;
    std::array<PitchedTone, 3> prevVoicing{};
    int prevMelodyMidi = (win.trebleLow + win.trebleHigh) / 2;

    for (size_t barIdx = 0; barIdx < specs.size(); ++barIdx) {
        const double barStart = static_cast<double>(barIdx) * measureBeats;
        exercise.barlines.push_back({barStart, static_cast<int>(barIdx) + 1});

        const ConcreteChord chord = buildConcreteChord(specs[barIdx], tonicLetter, tonicPc);
        const int bassRootMidi = foldPitchToRange(chord.root.pitchClass + 36, win.bassLow, win.bassHigh);
        const PitchedTone bassRoot{bassRootMidi, chord.root.preferredLetter, true};

        const std::array<ChordTone, 3> coreUpper = {chord.third, chord.fifth, chord.seventh};
        const auto upperA = chooseVoiceLedVoicing(
            coreUpper,
            win.trebleLow,
            win.trebleHigh,
            hasPrevVoicing ? &prevVoicing : nullptr,
            false);
        prevVoicing = upperA;
        hasPrevVoicing = true;

        switch (config.difficulty) {
            case PracticeDifficulty::SingleNotePlusBass: {
                // Step 0: guide tone (3rd or 7th) closest to prevMelodyMidi, paired with bass root.
                const PitchedTone cand3 = chooseClosestSingleTone(chord.third, win.trebleLow, win.trebleHigh, prevMelodyMidi);
                const PitchedTone cand7 = chooseClosestSingleTone(chord.seventh, win.trebleLow, win.trebleHigh, prevMelodyMidi);
                const bool pickThirdFirst = std::abs(cand3.midi - prevMelodyMidi) <= std::abs(cand7.midi - prevMelodyMidi);
                const PitchedTone step0Melody = pickThirdFirst ? cand3 : cand7;
                const ChordTone& altTone = pickThirdFirst ? chord.seventh : chord.third;
                PitchedTone step1Melody = chooseClosestSingleTone(altTone, win.trebleLow, win.trebleHigh, step0Melody.midi);
                if (step1Melody.midi == step0Melody.midi) {
                    step1Melody = chooseClosestSingleTone(chord.fifth, win.trebleLow, win.trebleHigh, step0Melody.midi);
                }
                prevMelodyMidi = step1Melody.midi;

                double dur0 = 2.0;
                double dur1 = 2.0;
                switch (timeSig.kind) {
                    case TimeSignatureKind::TwoFour:    dur0 = 1.0; dur1 = 1.0; break;
                    case TimeSignatureKind::ThreeFour:  dur0 = 2.0; dur1 = 1.0; break;
                    case TimeSignatureKind::FourFour:   dur0 = 2.0; dur1 = 2.0; break;
                    case TimeSignatureKind::ThreeEight: dur0 = 1.0; dur1 = 0.5; break;
                    case TimeSignatureKind::SixEight:   dur0 = 1.5; dur1 = 1.5; break;
                    default: break;
                }

                exercise.events.push_back(makeEvent(
                    nextEventId++, barStart, dur0, {bassRoot, step0Melody}, chord.symbol, win, keySig));
                exercise.events.push_back(makeEvent(
                    nextEventId++, barStart + dur0, dur1, {step1Melody}, "", win, keySig));
                break;
            }

            case PracticeDifficulty::ChordPlusVoiceLeading: {
                const std::vector<PitchedTone> fullChord = {bassRoot, upperA[0], upperA[1], upperA[2]};
                const std::vector<PitchedTone> upperOnly = {upperA[0], upperA[1], upperA[2]};

                if (timeSig.kind == TimeSignatureKind::TwoFour ||
                    timeSig.kind == TimeSignatureKind::ThreeEight) {
                    exercise.events.push_back(makeEvent(
                        nextEventId++, barStart, measureBeats, fullChord, chord.symbol, win, keySig));
                } else {
                    double dur0 = 2.0;
                    double dur1 = measureBeats - dur0;
                    if (timeSig.kind == TimeSignatureKind::SixEight) {
                        dur0 = 1.5;
                        dur1 = 1.5;
                    }
                    exercise.events.push_back(makeEvent(
                        nextEventId++, barStart, dur0, fullChord, chord.symbol, win, keySig));
                    exercise.events.push_back(makeEvent(
                        nextEventId++, barStart + dur0, dur1, upperOnly, "", win, keySig));
                }
                break;
            }

            case PracticeDifficulty::ArpeggioPlusVoiceLeading: {
                std::vector<PitchedTone> pattern;
                switch (timeSig.kind) {
                    case TimeSignatureKind::TwoFour:
                        pattern = {bassRoot, upperA[0], upperA[1], upperA[2]};
                        break;
                    case TimeSignatureKind::ThreeFour:
                    case TimeSignatureKind::SixEight:
                        pattern = {bassRoot, upperA[0], upperA[1], upperA[2], upperA[1], upperA[0]};
                        break;
                    case TimeSignatureKind::ThreeEight:
                        pattern = {bassRoot, upperA[0], upperA[2]};
                        break;
                    case TimeSignatureKind::FourFour:
                    default:
                        pattern = {bassRoot, upperA[0], upperA[1], upperA[2], upperA[1], upperA[0], upperA[2], upperA[1]};
                        break;
                }

                constexpr double stepDur = 0.5; // Eighth-note arpeggio pulse
                for (size_t s = 0; s < pattern.size(); ++s) {
                    exercise.events.push_back(makeEvent(
                        nextEventId++,
                        barStart + static_cast<double>(s) * stepDur,
                        stepDur,
                        {pattern[s]},
                        (s == 0) ? chord.symbol : std::string(),
                        win,
                        keySig));
                }
                break;
            }

            case PracticeDifficulty::ComplexJumpsPlusVoiceLeading: {
                const int bassJumpMidi = chooseBassJumpPitch(bassRootMidi, chord.fifth, win);
                const int jumpLetter = (std::abs(bassJumpMidi - bassRootMidi) == 12)
                    ? chord.root.preferredLetter
                    : chord.fifth.preferredLetter;
                const PitchedTone bassJump{bassJumpMidi, jumpLetter, true};

                const std::array<ChordTone, 3> extUpper = {chord.fifth, chord.seventh, chord.ninth};
                const auto upperB = chooseVoiceLedVoicing(
                    extUpper, win.trebleLow, win.trebleHigh, nullptr, true);

                const std::vector<PitchedTone> hitA = {bassRoot, upperA[0], upperA[1], upperA[2]};
                const std::vector<PitchedTone> jumpExt = {upperB[0], upperB[1], upperB[2]};
                const std::vector<PitchedTone> hitJumpA = {bassJump, upperA[0], upperA[1], upperA[2]};

                switch (timeSig.kind) {
                    case TimeSignatureKind::TwoFour:
                        exercise.events.push_back(makeEvent(nextEventId++, barStart + 0.0, 0.5, hitA, chord.symbol, win, keySig));
                        exercise.events.push_back(makeEvent(nextEventId++, barStart + 0.5, 0.5, jumpExt, "", win, keySig));
                        exercise.events.push_back(makeEvent(nextEventId++, barStart + 1.0, 0.5, {bassJump}, "", win, keySig));
                        exercise.events.push_back(makeEvent(nextEventId++, barStart + 1.5, 0.5, jumpExt, "", win, keySig));
                        break;
                    case TimeSignatureKind::ThreeFour:
                        exercise.events.push_back(makeEvent(nextEventId++, barStart + 0.0, 1.0, hitA, chord.symbol, win, keySig));
                        exercise.events.push_back(makeEvent(nextEventId++, barStart + 1.0, 1.0, jumpExt, "", win, keySig));
                        exercise.events.push_back(makeEvent(nextEventId++, barStart + 2.0, 1.0, hitJumpA, "", win, keySig));
                        break;
                    case TimeSignatureKind::ThreeEight:
                        exercise.events.push_back(makeEvent(nextEventId++, barStart + 0.0, 0.5, hitA, chord.symbol, win, keySig));
                        exercise.events.push_back(makeEvent(nextEventId++, barStart + 0.5, 0.5, jumpExt, "", win, keySig));
                        exercise.events.push_back(makeEvent(nextEventId++, barStart + 1.0, 0.5, hitJumpA, "", win, keySig));
                        break;
                    case TimeSignatureKind::SixEight:
                        exercise.events.push_back(makeEvent(nextEventId++, barStart + 0.0, 1.0, hitA, chord.symbol, win, keySig));
                        exercise.events.push_back(makeEvent(nextEventId++, barStart + 1.0, 0.5, jumpExt, "", win, keySig));
                        exercise.events.push_back(makeEvent(nextEventId++, barStart + 1.5, 1.0, hitJumpA, "", win, keySig));
                        exercise.events.push_back(makeEvent(nextEventId++, barStart + 2.5, 0.5, jumpExt, "", win, keySig));
                        break;
                    case TimeSignatureKind::FourFour:
                    default:
                        exercise.events.push_back(makeEvent(nextEventId++, barStart + 0.0, 1.0, hitA, chord.symbol, win, keySig));
                        exercise.events.push_back(makeEvent(nextEventId++, barStart + 1.0, 1.0, jumpExt, "", win, keySig));
                        exercise.events.push_back(makeEvent(nextEventId++, barStart + 2.0, 1.0, hitJumpA, "", win, keySig));
                        exercise.events.push_back(makeEvent(nextEventId++, barStart + 3.0, 1.0, jumpExt, "", win, keySig));
                        break;
                }
                break;
            }

            default:
                break;
        }
    }

    return exercise;
}

} // namespace isynth::practice
