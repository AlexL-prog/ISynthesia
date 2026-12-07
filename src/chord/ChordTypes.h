#pragma once

#include <string>
#include <vector>

namespace isynth::chord {

struct ChordAnalysis {
    bool hasChord = false;
    bool isSingleNote = false;
    int rootPitchClass = -1;       // 0=C .. 11=B, -1 if none
    int bassPitchClass = -1;       // 0=C .. 11=B, -1 if none
    int lowestMidiNote = -1;       // -1 if none
    bool isInversion = false;      // bass != root AND bass is a chord tone
    bool isSlashChord = false;     // bass != root (both inversions and non-chord bass)
    std::string displayName = "No Chord";
    std::string rootName;          // e.g. "C", "F#", "Bb"
    std::string bassName;          // e.g. "E"
    std::string quality;           // e.g. "Major", "Minor 7th", "Dominant 13th", "Half-Diminished 7th"
    std::string inversionText;     // "", "Root Position", "1st Inversion", "2nd Inversion", "3rd Inversion", "Slash Bass"
    std::vector<std::string> alternates;      // up to 3 plausible alternate chord names
    std::vector<std::string> activeNoteNames; // sorted low-to-high e.g. {"C4", "E4", "G4"}
};

} // namespace isynth::chord
