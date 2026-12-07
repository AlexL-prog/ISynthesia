#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace isynth::practice {

inline constexpr int kMinPlayableMidi = 24; // C1
inline constexpr int kMaxPlayableMidi = 84; // C6
inline constexpr int kMinBpm = 40;
inline constexpr int kMaxBpm = 200;
inline constexpr int kDefaultBpm = 90;

enum class PracticeModeKind : uint8_t {
    Wait = 0,       // Pauses scrolling at target hit zone until required note(s) are pressed
    Continuous      // Non-waiting mode: scrolls continuously, unplayed notes become Missed
};

enum class PracticeDifficulty : uint8_t {
    SingleNotePlusBass = 0,
    ChordPlusVoiceLeading,
    ArpeggioPlusVoiceLeading,
    ComplexJumpsPlusVoiceLeading,
    Count
};

enum class TimeSignatureKind : uint8_t {
    TwoFour = 0,    // 2/4
    ThreeFour,      // 3/4
    FourFour,       // 4/4
    ThreeEight,     // 3/8
    SixEight,       // 6/8
    Count
};

struct TimeSignature {
    TimeSignatureKind kind = TimeSignatureKind::FourFour;
    int numerator = 4;
    int denominator = 4;

    // Quarter-note beats per measure (e.g., 2/4 -> 2.0, 4/4 -> 4.0, 3/8 -> 1.5, 6/8 -> 3.0)
    double measureQuarterBeats() const noexcept {
        return static_cast<double>(numerator) * (4.0 / static_cast<double>(denominator));
    }

    // Quarter-note beats per single written beat unit (quarter=1.0, eighth=0.5)
    double beatUnitQuarterBeats() const noexcept {
        return 4.0 / static_cast<double>(denominator);
    }
};

// Index 0 MUST be Random; indices 1..12 are the 12 selectable keys.
enum class KeySelection : uint8_t {
    Random = 0,
    C,
    Db,
    D,
    Eb,
    E,
    F,
    FSharp,
    G,
    Ab,
    A,
    Bb,
    B,
    Count
};

// Concrete resolved key (never Random).
enum class ResolvedKey : uint8_t {
    C = 0,
    Db,
    D,
    Eb,
    E,
    F,
    FSharp,
    G,
    Ab,
    A,
    Bb,
    B,
    Count
};

// Advance a random-key seed deterministically (LCG step).
inline constexpr uint32_t nextRandomKeySeed(uint32_t seed) noexcept {
    return seed * 1664525u + 1013904223u;
}

enum class ProgressionType : uint8_t {
    AllAnime = 0,       // Deterministic cycle across all 4 progressions
    RoyalRoadVariant,   // IV - V - III - IV
    FlatSevenCadence,   // bVII progression (e.g., vi7 - IVmaj7 - bVIImaj7 - Imaj7)
    JustTheTwoOfUs,     // IVmaj7 - III7 - vi7 - I7
    Sunny,              // vi7 - I7 - IVmaj7 - III7
    Count
};

enum class Clef : uint8_t {
    Treble = 0,
    Bass
};

enum class Accidental : uint8_t {
    None = 0,   // Matches active key signature
    Sharp,      // #
    Flat,       // b
    Natural     // natural sign cancelling a key-sig sharp/flat
};

struct KeySignatureInfo {
    ResolvedKey key = ResolvedKey::C;
    int tonicPitchClass = 0;           // 0..11
    int accidentalsCount = 0;          // >0 sharps, <0 flats, 0 natural
    std::array<int, 7> letterAlters{}; // index 0=C..6=B; values -1, 0, +1
    std::vector<int> staffSteps;       // Diatonic steps on Treble staff for key-sig glyphs
    std::vector<int> bassStaffSteps;   // Diatonic steps on Bass staff for key-sig glyphs
    const char* displayName = "C";
};

struct StaffNote {
    int midiNote = 60;                  // Strictly in [24, 84] (C1..C6)
    int diatonicStep = 28;              // octave*7 + letter (C4 = 4*7 + 0 = 28; E4 = 30; G2 = 18)
    Clef clef = Clef::Treble;
    Accidental accidental = Accidental::None;
    bool isBassVoice = false;
};

enum class EventStatus : uint8_t {
    Pending = 0,
    Hit,
    Missed
};

struct PracticeEvent {
    uint32_t id = 0;
    double beatStart = 0.0;             // Position in quarter-note beats from start of exercise
    double durationBeats = 1.0;         // Duration in quarter-note beats
    std::vector<StaffNote> notes;       // Sorted low-to-high; 1..N required MIDI pitches
    std::string chordLabel;             // e.g., "Fmaj7", "G7", "E7", "Bbmaj7"
    EventStatus status = EventStatus::Pending;
    uint32_t matchedNoteMask = 0;       // Bit i corresponds to notes[i] matched
};

struct BarlineMarker {
    double beat = 0.0;
    int measureNumber = 1;              // 1-based
};

struct PracticeExercise {
    ResolvedKey resolvedKey = ResolvedKey::C;
    KeySignatureInfo keySignature{};
    TimeSignature timeSignature{};
    PracticeDifficulty difficulty = PracticeDifficulty::SingleNotePlusBass;
    ProgressionType progression = ProgressionType::AllAnime;
    int baseOctave = 3;
    double totalQuarterBeats = 16.0;
    std::vector<PracticeEvent> events;
    std::vector<BarlineMarker> barlines;
};

struct PracticeConfig {
    PracticeModeKind mode = PracticeModeKind::Wait;
    int bpm = kDefaultBpm;
    PracticeDifficulty difficulty = PracticeDifficulty::SingleNotePlusBass;
    TimeSignatureKind timeSignature = TimeSignatureKind::FourFour;
    KeySelection keySelection = KeySelection::Random;
    ProgressionType progression = ProgressionType::AllAnime;
    int baseOctave = 3;                 // Synced with KeyboardPianoController::baseOctave()
    uint32_t randomKeySeed = 0x4153594Eu; // Deterministic default; UI advances seed on user actions
    bool loopEnabled = true;
};

enum class FeedbackKind : uint8_t {
    None = 0,
    Hit,
    Miss,
    Waiting
};

struct PracticeFeedbackState {
    FeedbackKind kind = FeedbackKind::None;
    double remainingSeconds = 0.0;      // For transient Hit/Miss flash (~0.45s)
    std::string label;                  // "HIT", "MISS", "WAIT", etc.
};

struct PracticeStats {
    int hitCount = 0;
    int missCount = 0;
    int streak = 0;
    int bestStreak = 0;
};

// Canonical display names & ordered lists
inline std::vector<KeySelection> selectableKeysOrdered() {
    return {
        KeySelection::Random,
        KeySelection::C,
        KeySelection::Db,
        KeySelection::D,
        KeySelection::Eb,
        KeySelection::E,
        KeySelection::F,
        KeySelection::FSharp,
        KeySelection::G,
        KeySelection::Ab,
        KeySelection::A,
        KeySelection::Bb,
        KeySelection::B
    };
}

inline const char* resolvedKeyLabel(ResolvedKey k) {
    switch (k) {
        case ResolvedKey::C:      return "C";
        case ResolvedKey::Db:     return "Db";
        case ResolvedKey::D:      return "D";
        case ResolvedKey::Eb:     return "Eb";
        case ResolvedKey::E:      return "E";
        case ResolvedKey::F:      return "F";
        case ResolvedKey::FSharp: return "F#";
        case ResolvedKey::G:      return "G";
        case ResolvedKey::Ab:     return "Ab";
        case ResolvedKey::A:      return "A";
        case ResolvedKey::Bb:     return "Bb";
        case ResolvedKey::B:      return "B";
        default:                  return "C";
    }
}

inline const char* keySelectionLabel(KeySelection k) {
    if (k == KeySelection::Random) {
        return "Random";
    }
    const int idx = static_cast<int>(k) - 1;
    if (idx >= 0 && idx < static_cast<int>(ResolvedKey::Count)) {
        return resolvedKeyLabel(static_cast<ResolvedKey>(idx));
    }
    return "Random";
}

inline const char* difficultyLabel(PracticeDifficulty d) {
    switch (d) {
        case PracticeDifficulty::SingleNotePlusBass:          return "Single Note + Bass";
        case PracticeDifficulty::ChordPlusVoiceLeading:       return "Chord + Voice Leading";
        case PracticeDifficulty::ArpeggioPlusVoiceLeading:    return "Arpeggio + Voice Leading";
        case PracticeDifficulty::ComplexJumpsPlusVoiceLeading:return "Complex Jumps + Voice Leading";
        default:                                              return "Single Note + Bass";
    }
}

inline const char* timeSignatureLabel(TimeSignatureKind t) {
    switch (t) {
        case TimeSignatureKind::TwoFour:    return "2/4";
        case TimeSignatureKind::ThreeFour:  return "3/4";
        case TimeSignatureKind::FourFour:   return "4/4";
        case TimeSignatureKind::ThreeEight: return "3/8";
        case TimeSignatureKind::SixEight:   return "6/8";
        default:                            return "4/4";
    }
}

inline const char* progressionLabel(ProgressionType p) {
    switch (p) {
        case ProgressionType::AllAnime:         return "All Anime";
        case ProgressionType::RoyalRoadVariant: return "IV-V-III-IV";
        case ProgressionType::FlatSevenCadence: return "bVII Cadence";
        case ProgressionType::JustTheTwoOfUs:   return "Just the Two of Us";
        case ProgressionType::Sunny:            return "Sunny";
        default:                                return "All Anime";
    }
}

inline TimeSignature makeTimeSignature(TimeSignatureKind t) {
    switch (t) {
        case TimeSignatureKind::TwoFour:    return {TimeSignatureKind::TwoFour, 2, 4};
        case TimeSignatureKind::ThreeFour:  return {TimeSignatureKind::ThreeFour, 3, 4};
        case TimeSignatureKind::FourFour:   return {TimeSignatureKind::FourFour, 4, 4};
        case TimeSignatureKind::ThreeEight: return {TimeSignatureKind::ThreeEight, 3, 8};
        case TimeSignatureKind::SixEight:   return {TimeSignatureKind::SixEight, 6, 8};
        default:                            return {TimeSignatureKind::FourFour, 4, 4};
    }
}

} // namespace isynth::practice
