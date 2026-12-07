#pragma once

#include "practice/PracticeTypes.h"

namespace isynth::practice {

struct PlayableWindow {
    int lowMidi = 48;    // Inclusive active window floor in [24, 84]
    int highMidi = 79;   // Inclusive active window ceiling in [24, 84]
    int bassLow = 48;    // Inclusive bass folding floor
    int bassHigh = 59;   // Inclusive bass folding ceiling
    int trebleLow = 60;  // Inclusive upper-voice folding floor
    int trebleHigh = 79; // Inclusive upper-voice folding ceiling
};

// Canonical circle-of-fifths key signature metadata for the 12 concrete keys.
KeySignatureInfo keySignatureFor(ResolvedKey key);

// Deterministic key selection: concrete keys map directly; Random hashes seed via SplitMix32.
ResolvedKey resolveKeySelection(KeySelection sel, uint32_t seed);

// Pitch-aware clef assignment preventing cross-clef overlap at low baseOctave values.
Clef assignClef(int midiNote, bool isBassVoice);

// Spell a MIDI note relative to preferredLetter (0=C..6=B) and keySig, applying |alter| <= 1
// enharmonic fallback when double sharps/flats would occur.
StaffNote spellNote(int midiNote,
                    int preferredLetter,
                    Clef clef,
                    bool isBassVoice,
                    const KeySignatureInfo& keySig);

// Compute the active playable MIDI window for baseOctave in [1..6] intersected with C1..C6 [24, 84].
PlayableWindow computePlayableWindow(int baseOctave);

// Fold any pitch (by octaves of 12 semitones) into [rangeLow, rangeHigh].
int foldPitchToRange(int midiNote, int rangeLow, int rangeHigh);

// Tonic diatonic letter (0=C..6=B) and pitch class (0..11) for a concrete key.
int tonicLetterFor(ResolvedKey key);
int tonicPitchClassFor(ResolvedKey key);

// Format a root pitch name (e.g. "F#", "Bb", "C") using preferredLetter and pitchClass,
// respecting |alter| <= 1 enharmonic fallback.
std::string formatRootName(int preferredLetter, int pitchClass);

} // namespace isynth::practice
