#include "practice/MusicTheory.h"

#include <algorithm>
#include <array>

namespace isynth::practice {
namespace {

constexpr std::array<int, 7> kNaturalPitchClasses = {0, 2, 4, 5, 7, 9, 11}; // C, D, E, F, G, A, B
constexpr std::array<const char*, 7> kLetterNames = {"C", "D", "E", "F", "G", "A", "B"};

// Sharp order: F, C, G, D, A, E, B
constexpr std::array<int, 7> kSharpOrderLetters = {3, 0, 4, 1, 5, 2, 6};
constexpr std::array<int, 7> kSharpTrebleSteps = {38, 35, 39, 36, 33, 37, 34}; // F5, C5, G5, D5, A4, E5, B4
constexpr std::array<int, 7> kSharpBassSteps   = {24, 21, 25, 22, 19, 23, 20}; // F3, C3, G3, D3, A2, E3, B2

// Flat order: B, E, A, D, G, C, F
constexpr std::array<int, 7> kFlatOrderLetters = {6, 2, 5, 1, 4, 0, 3};
constexpr std::array<int, 7> kFlatTrebleSteps = {34, 37, 33, 36, 32, 35, 31}; // B4, E5, A4, D5, G4, C5, F4
constexpr std::array<int, 7> kFlatBassSteps   = {20, 23, 19, 22, 18, 21, 17}; // B2, E3, A2, D3, G2, C3, F2

int wrapPitchClass(int pc) noexcept {
    return ((pc % 12) + 12) % 12;
}

int wrapLetter(int letter) noexcept {
    return ((letter % 7) + 7) % 7;
}

int signedAlterFor(int pc, int letter) noexcept {
    return (wrapPitchClass(pc) - kNaturalPitchClasses[static_cast<size_t>(wrapLetter(letter))] + 18) % 12 - 6;
}

void resolveEnharmonicSpelling(int pitchClass, int preferredLetter, int& outLetter, int& outAlter) noexcept {
    int letter = wrapLetter(preferredLetter);
    int alter = signedAlterFor(pitchClass, letter);

    while (alter > 1) {
        letter = (letter + 1) % 7;
        alter = signedAlterFor(pitchClass, letter);
    }
    while (alter < -1) {
        letter = (letter + 6) % 7;
        alter = signedAlterFor(pitchClass, letter);
    }

    outLetter = letter;
    outAlter = alter;
}

} // namespace

int tonicLetterFor(ResolvedKey key) {
    switch (key) {
        case ResolvedKey::C:      return 0; // C
        case ResolvedKey::Db:     return 1; // D (Db)
        case ResolvedKey::D:      return 1; // D
        case ResolvedKey::Eb:     return 2; // E (Eb)
        case ResolvedKey::E:      return 2; // E
        case ResolvedKey::F:      return 3; // F
        case ResolvedKey::FSharp: return 3; // F (F#)
        case ResolvedKey::G:      return 4; // G
        case ResolvedKey::Ab:     return 5; // A (Ab)
        case ResolvedKey::A:      return 5; // A
        case ResolvedKey::Bb:     return 6; // B (Bb)
        case ResolvedKey::B:      return 6; // B
        default:                  return 0;
    }
}

int tonicPitchClassFor(ResolvedKey key) {
    switch (key) {
        case ResolvedKey::C:      return 0;
        case ResolvedKey::Db:     return 1;
        case ResolvedKey::D:      return 2;
        case ResolvedKey::Eb:     return 3;
        case ResolvedKey::E:      return 4;
        case ResolvedKey::F:      return 5;
        case ResolvedKey::FSharp: return 6;
        case ResolvedKey::G:      return 7;
        case ResolvedKey::Ab:     return 8;
        case ResolvedKey::A:      return 9;
        case ResolvedKey::Bb:     return 10;
        case ResolvedKey::B:      return 11;
        default:                  return 0;
    }
}

KeySignatureInfo keySignatureFor(ResolvedKey key) {
    KeySignatureInfo info{};
    info.key = key;
    info.tonicPitchClass = tonicPitchClassFor(key);
    info.displayName = resolvedKeyLabel(key);
    info.letterAlters.fill(0);

    switch (key) {
        case ResolvedKey::C:      info.accidentalsCount = 0;  break;
        case ResolvedKey::G:      info.accidentalsCount = 1;  break;
        case ResolvedKey::D:      info.accidentalsCount = 2;  break;
        case ResolvedKey::A:      info.accidentalsCount = 3;  break;
        case ResolvedKey::E:      info.accidentalsCount = 4;  break;
        case ResolvedKey::B:      info.accidentalsCount = 5;  break;
        case ResolvedKey::FSharp: info.accidentalsCount = 6;  break;
        case ResolvedKey::F:      info.accidentalsCount = -1; break;
        case ResolvedKey::Bb:     info.accidentalsCount = -2; break;
        case ResolvedKey::Eb:     info.accidentalsCount = -3; break;
        case ResolvedKey::Ab:     info.accidentalsCount = -4; break;
        case ResolvedKey::Db:     info.accidentalsCount = -5; break;
        default:                  info.accidentalsCount = 0;  break;
    }

    if (info.accidentalsCount > 0) {
        const size_t count = static_cast<size_t>(info.accidentalsCount);
        for (size_t i = 0; i < count; ++i) {
            const int letter = kSharpOrderLetters[i];
            info.letterAlters[static_cast<size_t>(letter)] = 1;
            info.staffSteps.push_back(kSharpTrebleSteps[i]);
            info.bassStaffSteps.push_back(kSharpBassSteps[i]);
        }
    } else if (info.accidentalsCount < 0) {
        const size_t count = static_cast<size_t>(-info.accidentalsCount);
        for (size_t i = 0; i < count; ++i) {
            const int letter = kFlatOrderLetters[i];
            info.letterAlters[static_cast<size_t>(letter)] = -1;
            info.staffSteps.push_back(kFlatTrebleSteps[i]);
            info.bassStaffSteps.push_back(kFlatBassSteps[i]);
        }
    }

    return info;
}

ResolvedKey resolveKeySelection(KeySelection sel, uint32_t seed) {
    if (sel != KeySelection::Random) {
        const int idx = static_cast<int>(sel) - 1;
        if (idx >= 0 && idx < static_cast<int>(ResolvedKey::Count)) {
            return static_cast<ResolvedKey>(idx);
        }
        return ResolvedKey::C;
    }

    // SplitMix32 finalizer so sequential seeds distribute evenly across 0..11.
    uint32_t x = seed + 0x9E3779B9u;
    x = (x ^ (x >> 16)) * 0x85EBCA6Bu;
    x = (x ^ (x >> 13)) * 0xC2B2AE35u;
    x = x ^ (x >> 16);
    return static_cast<ResolvedKey>(x % 12u);
}

Clef assignClef(int midiNote, bool isBassVoice) {
    if (midiNote < 57 || (isBassVoice && midiNote < 60)) {
        return Clef::Bass;
    }
    return Clef::Treble;
}

StaffNote spellNote(int midiNote,
                    int preferredLetter,
                    Clef clef,
                    bool isBassVoice,
                    const KeySignatureInfo& keySig) {
    const int clampedMidi = std::clamp(midiNote, kMinPlayableMidi, kMaxPlayableMidi);
    const int pc = wrapPitchClass(clampedMidi);

    int letter = 0;
    int alter = 0;
    resolveEnharmonicSpelling(pc, preferredLetter, letter, alter);

    const int octave = (clampedMidi - kNaturalPitchClasses[static_cast<size_t>(letter)] - alter) / 12 - 1;
    const int diatonicStep = octave * 7 + letter;

    Accidental accidental = Accidental::None;
    const int keyAlter = keySig.letterAlters[static_cast<size_t>(letter)];
    if (alter == keyAlter) {
        accidental = Accidental::None;
    } else if (alter == 1) {
        accidental = Accidental::Sharp;
    } else if (alter == -1) {
        accidental = Accidental::Flat;
    } else {
        accidental = Accidental::Natural;
    }

    StaffNote note{};
    note.midiNote = clampedMidi;
    note.diatonicStep = diatonicStep;
    note.clef = clef;
    note.accidental = accidental;
    note.isBassVoice = isBassVoice;
    return note;
}

PlayableWindow computePlayableWindow(int baseOctave) {
    const int clampedOct = std::clamp(baseOctave, 1, 6);
    PlayableWindow win{};

    if (clampedOct == 6) {
        // viewLow=84 leaves only C6 in [24, 84]; fall back to C4..C6.
        win.lowMidi = 60;
        win.highMidi = 84;
    } else {
        const int viewLow = (clampedOct + 1) * 12;
        const int viewHigh = std::min(kMaxPlayableMidi, viewLow + 31);
        win.lowMidi = std::max(kMinPlayableMidi, viewLow);
        win.highMidi = std::min(kMaxPlayableMidi, viewHigh);
    }

    if (win.highMidi - win.lowMidi >= 20) {
        win.bassLow = win.lowMidi;
        win.bassHigh = win.lowMidi + 11;
        win.trebleLow = win.lowMidi + 12;
        win.trebleHigh = win.highMidi;
    } else {
        // baseOctave == 5 -> [72, 84] (13 semitones)
        win.bassLow = win.lowMidi;
        win.bassHigh = std::min(win.highMidi, win.lowMidi + 11);
        win.trebleLow = win.lowMidi;
        win.trebleHigh = win.highMidi;
    }

    return win;
}

int foldPitchToRange(int midiNote, int rangeLow, int rangeHigh) {
    int p = midiNote;
    while (p < rangeLow) {
        p += 12;
    }
    while (p > rangeHigh) {
        p -= 12;
    }
    if (p < rangeLow) {
        p += 12;
    }
    return std::clamp(p, rangeLow, rangeHigh);
}

std::string formatRootName(int preferredLetter, int pitchClass) {
    int letter = 0;
    int alter = 0;
    resolveEnharmonicSpelling(pitchClass, preferredLetter, letter, alter);

    std::string result = kLetterNames[static_cast<size_t>(letter)];
    if (alter == 1) {
        result += "#";
    } else if (alter == -1) {
        result += "b";
    }
    return result;
}

} // namespace isynth::practice
