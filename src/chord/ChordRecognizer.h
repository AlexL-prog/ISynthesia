#pragma once

#include "chord/ChordTypes.h"

#include <string>
#include <vector>

namespace isynth::chord {

class ChordRecognizer {
public:
    void noteOn(int midiNote);
    void noteOff(int midiNote);
    void clear();

    std::vector<int> activeNotes() const;
    ChordAnalysis analyze() const;

    static ChordAnalysis analyzeNotes(const std::vector<int>& midiNotes);
    static std::string pitchClassName(int pitchClass);
    static std::string midiNoteName(int midiNote);

private:
    std::vector<int> activeNotes_; // kept sorted ascending, unique, in [0, 127]
};

} // namespace isynth::chord
