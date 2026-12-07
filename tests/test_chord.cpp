#include "chord/ChordRecognizer.h"

#include <algorithm>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using isynth::chord::ChordAnalysis;
using isynth::chord::ChordRecognizer;

namespace {

int gFailureCount = 0;

void expectTrue(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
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

void expectEqInt(int actual, int expected, const std::string& label) {
    if (actual != expected) {
        std::cerr << "[FAIL] " << label << ": expected " << expected
                  << ", got " << actual << "\n";
        ++gFailureCount;
    }
}

bool containsStr(const std::vector<std::string>& list, const std::string& item) {
    return std::find(list.begin(), list.end(), item) != list.end();
}

void checkChord(const std::vector<int>& notes,
                const std::string& expectedDisplay,
                const std::string& expectedQuality,
                const std::string& expectedInversion,
                bool expectedIsInversion,
                bool expectedIsSlash) {
    const ChordAnalysis res = ChordRecognizer::analyzeNotes(notes);
    expectTrue(res.hasChord, expectedDisplay + " hasChord");
    expectEqStr(res.displayName, expectedDisplay, expectedDisplay + " displayName");
    if (!expectedQuality.empty()) {
        expectEqStr(res.quality, expectedQuality, expectedDisplay + " quality");
    }
    expectEqStr(res.inversionText, expectedInversion, expectedDisplay + " inversionText");
    expectTrue(res.isInversion == expectedIsInversion, expectedDisplay + " isInversion");
    expectTrue(res.isSlashChord == expectedIsSlash, expectedDisplay + " isSlashChord");
}

void testEmptyAndSingleNote() {
    const ChordAnalysis emptyRes = ChordRecognizer::analyzeNotes({});
    expectTrue(!emptyRes.hasChord, "empty hasChord == false");
    expectTrue(!emptyRes.isSingleNote, "empty isSingleNote == false");
    expectEqInt(emptyRes.rootPitchClass, -1, "empty rootPitchClass");
    expectEqInt(emptyRes.bassPitchClass, -1, "empty bassPitchClass");
    expectEqInt(emptyRes.lowestMidiNote, -1, "empty lowestMidiNote");
    expectEqStr(emptyRes.displayName, "No Chord", "empty displayName");
    expectTrue(emptyRes.activeNoteNames.empty(), "empty activeNoteNames");

    const ChordAnalysis single = ChordRecognizer::analyzeNotes({60});
    expectTrue(single.hasChord, "single hasChord");
    expectTrue(single.isSingleNote, "single isSingleNote");
    expectEqInt(single.rootPitchClass, 0, "single rootPitchClass");
    expectEqInt(single.bassPitchClass, 0, "single bassPitchClass");
    expectEqInt(single.lowestMidiNote, 60, "single lowestMidiNote");
    expectEqStr(single.displayName, "C", "single C displayName");
    expectEqStr(single.quality, "Single Note", "single C quality");
    expectEqStr(single.inversionText, "", "single C inversionText");
    expectTrue(single.activeNoteNames == std::vector<std::string>{"C4"}, "single C4 activeNoteNames");

    const ChordAnalysis octaves = ChordRecognizer::analyzeNotes({72, 48, 60, 60});
    expectTrue(octaves.hasChord, "octaves hasChord");
    expectTrue(octaves.isSingleNote, "octaves isSingleNote");
    expectEqStr(octaves.displayName, "C", "octaves displayName");
    expectEqInt(octaves.lowestMidiNote, 48, "octaves lowestMidiNote");
    expectTrue(octaves.activeNoteNames == std::vector<std::string>{"C3", "C4", "C5"}, "octaves activeNoteNames");

    // Canonical pitch class and MIDI note naming
    const std::vector<std::string> expectedPc = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
    for (int i = 0; i < 12; ++i) {
        expectEqStr(ChordRecognizer::pitchClassName(i), expectedPc[static_cast<size_t>(i)], "pitchClassName");
    }
    expectEqStr(ChordRecognizer::midiNoteName(60), "C4", "midiNoteName(60)");
    expectEqStr(ChordRecognizer::midiNoteName(69), "A4", "midiNoteName(69)");
    expectEqStr(ChordRecognizer::midiNoteName(12), "C0", "midiNoteName(12)");
    expectEqStr(ChordRecognizer::midiNoteName(0), "C-1", "midiNoteName(0)");
}

void testDyads() {
    checkChord({60, 67}, "C5", "Power Chord", "Root Position", false, false);
    checkChord({60, 64}, "C (no5)", "Major (no 5th)", "Root Position", false, false);
    checkChord({60, 63}, "Cm (no5)", "Minor (no 5th)", "Root Position", false, false);

    // Non-3rd/5th dyads must produce clean readable output without crash
    const ChordAnalysis dyad2 = ChordRecognizer::analyzeNotes({60, 62});
    expectTrue(dyad2.hasChord && !dyad2.isSingleNote && !dyad2.displayName.empty(), "dyad 2 valid");
    const ChordAnalysis dyad5 = ChordRecognizer::analyzeNotes({60, 65});
    expectTrue(dyad5.hasChord && !dyad5.isSingleNote && !dyad5.displayName.empty(), "dyad 5 valid");
    const ChordAnalysis dyad10 = ChordRecognizer::analyzeNotes({60, 70});
    expectTrue(dyad10.hasChord && !dyad10.isSingleNote && !dyad10.displayName.empty(), "dyad 10 valid");
    const ChordAnalysis dyad11 = ChordRecognizer::analyzeNotes({60, 71});
    expectTrue(dyad11.hasChord && !dyad11.isSingleNote && !dyad11.displayName.empty(), "dyad 11 valid");
}

void testTriads() {
    checkChord({60, 64, 67}, "C", "Major", "Root Position", false, false);
    checkChord({60, 63, 67}, "Cm", "Minor", "Root Position", false, false);
    checkChord({60, 63, 66}, "Cdim", "Diminished", "Root Position", false, false);
    checkChord({60, 64, 68}, "Caug", "Augmented", "Root Position", false, false);
    checkChord({60, 62, 67}, "Csus2", "Suspended 2nd", "Root Position", false, false);
    checkChord({60, 65, 67}, "Csus4", "Suspended 4th", "Root Position", false, false);

    // Non-C roots
    checkChord({54, 57, 61}, "F#m", "Minor", "Root Position", false, false);
    checkChord({58, 62, 65}, "Bb", "Major", "Root Position", false, false);
    checkChord({63, 66, 69}, "Ebdim", "Diminished", "Root Position", false, false);
    checkChord({55, 59, 63}, "Gaug", "Augmented", "Root Position", false, false);
}

void testSixthAndSeventhChords() {
    // C6 must resolve to C6 and include Cadd13 in alternates
    checkChord({60, 64, 67, 69}, "C6", "Major 6th", "Root Position", false, false);
    {
        const ChordAnalysis c6 = ChordRecognizer::analyzeNotes({60, 64, 67, 69});
        expectTrue(containsStr(c6.alternates, "Cadd13"), "C6 alternates contains Cadd13");
    }

    checkChord({57, 60, 64, 66}, "Am6", "Minor 6th", "Root Position", false, false);
    checkChord({60, 64, 67, 69, 74}, "C6/9", "Major 6/9", "Root Position", false, false);

    checkChord({55, 59, 62, 65}, "G7", "Dominant 7th", "Root Position", false, false);
    checkChord({60, 64, 67, 71}, "Cmaj7", "Major 7th", "Root Position", false, false);
    checkChord({62, 65, 69, 72}, "Dm7", "Minor 7th", "Root Position", false, false);
    checkChord({60, 63, 67, 71}, "Cm(maj7)", "Minor Major 7th", "Root Position", false, false);
    checkChord({59, 62, 65, 68}, "Bdim7", "Diminished 7th", "Root Position", false, false);
    checkChord({54, 57, 60, 64}, "F#m7b5", "Half-Diminished 7th", "Root Position", false, false);
    checkChord({60, 64, 68, 70}, "Caug7", "Augmented 7th", "Root Position", false, false);
    checkChord({60, 64, 68, 71}, "Cmaj7#5", "Augmented Major 7th", "Root Position", false, false);
    checkChord({55, 60, 62, 65}, "G7sus4", "Dominant 7th Sus4", "Root Position", false, false);
    checkChord({60, 62, 67, 70}, "C7sus2", "Dominant 7th Sus2", "Root Position", false, false);
    checkChord({55, 59, 61, 65}, "G7b5", "Dominant 7th Flat 5", "Root Position", false, false);

    // Omitted-5th 7th voicings
    checkChord({55, 59, 65}, "G7", "Dominant 7th", "Root Position", false, false);
    checkChord({60, 64, 71}, "Cmaj7", "Major 7th", "Root Position", false, false);
    checkChord({62, 65, 72}, "Dm7", "Minor 7th", "Root Position", false, false);
    checkChord({55, 60, 65}, "G7sus4", "Dominant 7th Sus4", "Root Position", false, false);
}

void testAddAndExtendedChords() {
    // Add chords
    checkChord({60, 64, 67, 74}, "Cadd9", "Major Add 9", "Root Position", false, false);
    checkChord({60, 63, 67, 74}, "Cm(add9)", "Minor Add 9", "Root Position", false, false);
    checkChord({60, 64, 65, 67}, "Cadd11", "Major Add 11", "Root Position", false, false);

    // 9th chords (full and omitted 5th)
    checkChord({60, 64, 67, 70, 74}, "C9", "Dominant 9th", "Root Position", false, false);
    checkChord({60, 64, 70, 74}, "C9", "Dominant 9th", "Root Position", false, false);

    checkChord({60, 64, 67, 71, 74}, "Cmaj9", "Major 9th", "Root Position", false, false);
    checkChord({60, 64, 71, 74}, "Cmaj9", "Major 9th", "Root Position", false, false);

    checkChord({60, 63, 67, 70, 74}, "Cm9", "Minor 9th", "Root Position", false, false);
    checkChord({60, 63, 70, 74}, "Cm9", "Minor 9th", "Root Position", false, false);

    checkChord({55, 60, 62, 65, 69}, "G9sus4", "Dominant 9th Sus4", "Root Position", false, false);
    checkChord({55, 60, 65, 69}, "G9sus4", "Dominant 9th Sus4", "Root Position", false, false);

    // Altered 7th chords (full and omitted 5th)
    checkChord({55, 59, 62, 65, 68}, "G7b9", "Dominant 7th Flat 9", "Root Position", false, false);
    checkChord({55, 59, 65, 68}, "G7b9", "Dominant 7th Flat 9", "Root Position", false, false);

    checkChord({55, 59, 62, 65, 70}, "G7#9", "Dominant 7th Sharp 9", "Root Position", false, false);
    checkChord({55, 59, 65, 70}, "G7#9", "Dominant 7th Sharp 9", "Root Position", false, false);

    checkChord({55, 59, 62, 65, 73}, "G7#11", "Dominant 7th Sharp 11", "Root Position", false, false);
    checkChord({55, 59, 62, 65, 75}, "G7b13", "Dominant 7th Flat 13", "Root Position", false, false);

    // Omitted-5th G7b5 / Gaug7 should include G7#11 / G7b13 in alternates
    {
        const ChordAnalysis g7b5 = ChordRecognizer::analyzeNotes({55, 59, 65, 73});
        expectEqStr(g7b5.displayName, "G7b5", "omitted-5th tritone dominant");
        expectTrue(containsStr(g7b5.alternates, "G7#11"), "G7b5 alternates includes G7#11");

        const ChordAnalysis gaug7 = ChordRecognizer::analyzeNotes({55, 59, 65, 75});
        expectEqStr(gaug7.displayName, "Gaug7", "omitted-5th b13/aug7 dominant");
        expectTrue(containsStr(gaug7.alternates, "G7b13"), "Gaug7 alternates includes G7b13");
    }

    // 7alt (must require both altered 9th and altered 5th/13th, forbidding natural 5th/9th/13th)
    checkChord({55, 59, 65, 68, 73}, "G7alt", "Altered Dominant 7th", "Root Position", false, false);
    checkChord({55, 59, 65, 70, 75}, "G7alt", "Altered Dominant 7th", "Root Position", false, false);
    checkChord({55, 59, 65, 68, 70, 75}, "G7alt", "Altered Dominant 7th", "Root Position", false, false);

    // 11th chords (full and omitted 5th / 9th)
    checkChord({48, 52, 55, 58, 62, 65}, "C11", "Dominant 11th", "Root Position", false, false);
    checkChord({48, 52, 58, 65}, "C11", "Dominant 11th", "Root Position", false, false);

    checkChord({50, 53, 57, 60, 64, 67}, "Dm11", "Minor 11th", "Root Position", false, false);
    checkChord({50, 53, 60, 67}, "Dm11", "Minor 11th", "Root Position", false, false);

    checkChord({48, 52, 55, 59, 62, 65}, "Cmaj11", "Major 11th", "Root Position", false, false);
    checkChord({48, 52, 59, 65}, "Cmaj11", "Major 11th", "Root Position", false, false);
    checkChord({48, 52, 55, 59, 66}, "Cmaj7#11", "Major 7th Sharp 11", "Root Position", false, false);

    // 13th chords (full and omitted 5th/9th/11th voicings)
    checkChord({43, 47, 50, 53, 57, 64}, "G13", "Dominant 13th", "Root Position", false, false);
    checkChord({55, 59, 65, 76}, "G13", "Dominant 13th", "Root Position", false, false);

    checkChord({48, 52, 55, 59, 62, 69}, "Cmaj13", "Major 13th", "Root Position", false, false);
    checkChord({48, 52, 59, 69}, "Cmaj13", "Major 13th", "Root Position", false, false);

    checkChord({50, 53, 57, 60, 64, 71}, "Dm13", "Minor 13th", "Root Position", false, false);
    checkChord({50, 53, 60, 71}, "Dm13", "Minor 13th", "Root Position", false, false);

    checkChord({43, 48, 50, 53, 57, 64}, "G13sus4", "Dominant 13th Sus4", "Root Position", false, false);
    checkChord({55, 60, 65, 76}, "G13sus4", "Dominant 13th Sus4", "Root Position", false, false);
}

void testInversionsAndSlashChords() {
    // Triads & 7th inversions
    checkChord({64, 67, 72}, "C/E", "Major", "1st Inversion", true, true);
    checkChord({55, 60, 64}, "C/G", "Major", "2nd Inversion", true, true);
    checkChord({59, 60, 64, 67}, "Cmaj7/B", "Major 7th", "3rd Inversion", true, true);

    // Harmonic-interval inversion detection even when 5th is omitted: {B3, C4, E4}
    checkChord({59, 60, 64}, "Cmaj7/B", "Major 7th", "3rd Inversion", true, true);

    // Root-position Am7 must beat C6/A and C/A
    checkChord({57, 60, 64, 67}, "Am7", "Minor 7th", "Root Position", false, false);

    // Non-chord slash bass chords
    checkChord({53, 60, 64, 67}, "C/F", "Major", "Slash Bass", false, true);
    checkChord({54, 60, 64, 67}, "C/F#", "Major", "Slash Bass", false, true);
    checkChord({55, 62, 66, 69}, "D/G", "Major", "Slash Bass", false, true);
    checkChord({48, 55, 59, 62}, "G/C", "Major", "Slash Bass", false, true);
    checkChord({49, 60, 64, 67}, "C/C#", "Major", "Slash Bass", false, true);

    // F/G has the exact same pitch classes as omitted-5th G9sus4, so G9sus4 wins with F/G in alternates
    {
        const ChordAnalysis fg = ChordRecognizer::analyzeNotes({55, 65, 69, 72});
        expectEqStr(fg.displayName, "G9sus4", "F/G / G9sus4(no5) primary");
        expectTrue(containsStr(fg.alternates, "F/G"), "G9sus4(no5) alternates includes F/G");
    }
}

void testClusterAndRealTimeUpdates() {
    // Cluster fallback
    const ChordAnalysis cluster = ChordRecognizer::analyzeNotes({60, 61, 62, 63});
    expectTrue(cluster.hasChord, "cluster hasChord");
    expectEqStr(cluster.displayName, "Cluster (C)", "cluster displayName");
    expectEqStr(cluster.quality, "Unclassified", "cluster quality");

    // Real-time incremental updates
    ChordRecognizer rec;
    expectEqStr(rec.analyze().displayName, "No Chord", "initial No Chord");

    rec.noteOn(60); // C4
    expectEqStr(rec.analyze().displayName, "C", "noteOn(60) -> C");

    rec.noteOn(60); // duplicate noteOn should be idempotent
    expectTrue(rec.activeNotes() == std::vector<int>{60}, "idempotent noteOn");

    rec.noteOn(-1);  // out-of-range ignored
    rec.noteOn(128); // out-of-range ignored
    expectTrue(rec.activeNotes() == std::vector<int>{60}, "out-of-range ignored");

    rec.noteOn(64); // E4
    expectEqStr(rec.analyze().displayName, "C (no5)", "noteOn(64) -> C (no5)");

    rec.noteOn(67); // G4
    expectEqStr(rec.analyze().displayName, "C", "noteOn(67) -> C");

    rec.noteOn(71); // B4
    expectEqStr(rec.analyze().displayName, "Cmaj7", "noteOn(71) -> Cmaj7");

    rec.noteOn(74); // D5
    expectEqStr(rec.analyze().displayName, "Cmaj9", "noteOn(74) -> Cmaj9");

    rec.noteOff(74);
    expectEqStr(rec.analyze().displayName, "Cmaj7", "noteOff(74) -> Cmaj7");

    rec.noteOff(71);
    expectEqStr(rec.analyze().displayName, "C", "noteOff(71) -> C");

    rec.noteOff(60); // E4 + G4 remain
    expectEqStr(rec.analyze().displayName, "Em (no5)", "noteOff(60) -> Em (no5)");

    rec.noteOff(99); // inactive noteOff safe
    expectTrue(rec.activeNotes() == (std::vector<int>{64, 67}), "inactive noteOff safe");

    rec.clear();
    expectTrue(rec.activeNotes().empty(), "clear empties activeNotes");
    expectEqStr(rec.analyze().displayName, "No Chord", "clear -> No Chord");
}

} // namespace

int main() {
    testEmptyAndSingleNote();
    testDyads();
    testTriads();
    testSixthAndSeventhChords();
    testAddAndExtendedChords();
    testInversionsAndSlashChords();
    testClusterAndRealTimeUpdates();

    if (gFailureCount == 0) {
        std::cout << "All M2 ChordRecognizer tests PASSED.\n";
        return 0;
    }

    std::cerr << gFailureCount << " test(s) FAILED.\n";
    return 1;
}
