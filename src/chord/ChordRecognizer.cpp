#include "chord/ChordRecognizer.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <initializer_list>
#include <string_view>

namespace isynth::chord {

namespace {

constexpr std::array<const char*, 12> kPitchClassNames = {
    "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"
};

constexpr uint16_t makeMask(std::initializer_list<int> intervals) {
    uint16_t mask = 0;
    for (int iv : intervals) {
        mask |= static_cast<uint16_t>(1u << ((iv % 12 + 12) % 12));
    }
    return mask;
}

constexpr uint16_t rotateRight12(uint16_t mask, int shift) {
    const int s = ((shift % 12) + 12) % 12;
    if (s == 0) {
        return static_cast<uint16_t>(mask & 0x0FFFu);
    }
    const uint16_t m = static_cast<uint16_t>(mask & 0x0FFFu);
    return static_cast<uint16_t>(((m >> s) | (m << (12 - s))) & 0x0FFFu);
}

int popcount12(uint16_t mask) {
    int count = 0;
    uint16_t m = static_cast<uint16_t>(mask & 0x0FFFu);
    while (m != 0) {
        count += static_cast<int>(m & 1u);
        m >>= 1u;
    }
    return count;
}

enum class ChordCategory : uint8_t {
    Triad = 0,
    Sixth,
    Seventh,
    Add,
    NinthAltered,
    Eleventh,
    Thirteenth
};

struct ChordTemplate {
    const char* suffix;
    const char* quality;
    ChordCategory category;
    uint16_t reqMask;
    uint16_t optMask;
    uint16_t forbidMask;
    bool isAlt;
    bool allowInSlashUpper;
};

constexpr ChordTemplate kTemplates[] = {
    // Triads
    {"",       "Major",               ChordCategory::Triad, makeMask({0, 4, 7}),       0,                0, false, true},
    {"m",      "Minor",               ChordCategory::Triad, makeMask({0, 3, 7}),       0,                0, false, true},
    {"dim",    "Diminished",          ChordCategory::Triad, makeMask({0, 3, 6}),       0,                0, false, true},
    {"aug",    "Augmented",           ChordCategory::Triad, makeMask({0, 4, 8}),       0,                0, false, true},
    {"sus4",   "Suspended 4th",       ChordCategory::Triad, makeMask({0, 5, 7}),       0,                0, false, true},
    {"sus2",   "Suspended 2nd",       ChordCategory::Triad, makeMask({0, 2, 7}),       0,                0, false, true},

    // 7th chords
    {"7",       "Dominant 7th",         ChordCategory::Seventh, makeMask({0, 4, 10}),    makeMask({7}), 0, false, true},
    {"maj7",    "Major 7th",            ChordCategory::Seventh, makeMask({0, 4, 11}),    makeMask({7}), 0, false, true},
    {"m7",      "Minor 7th",            ChordCategory::Seventh, makeMask({0, 3, 10}),    makeMask({7}), 0, false, true},
    {"m(maj7)", "Minor Major 7th",      ChordCategory::Seventh, makeMask({0, 3, 11}),    makeMask({7}), 0, false, true},
    {"dim7",    "Diminished 7th",       ChordCategory::Seventh, makeMask({0, 3, 6, 9}),  0,             0, false, true},
    {"m7b5",    "Half-Diminished 7th",  ChordCategory::Seventh, makeMask({0, 3, 6, 10}), 0,             0, false, true},
    {"aug7",    "Augmented 7th",        ChordCategory::Seventh, makeMask({0, 4, 8, 10}), 0,             0, false, true},
    {"maj7#5",  "Augmented Major 7th",  ChordCategory::Seventh, makeMask({0, 4, 8, 11}), 0,             0, false, true},
    {"7sus4",   "Dominant 7th Sus4",    ChordCategory::Seventh, makeMask({0, 5, 10}),    makeMask({7}), 0, false, true},
    {"7sus2",   "Dominant 7th Sus2",    ChordCategory::Seventh, makeMask({0, 2, 10}),    makeMask({7}), 0, false, true},
    {"7b5",     "Dominant 7th Flat 5",  ChordCategory::Seventh, makeMask({0, 4, 6, 10}), 0,             0, false, true},

    // 6th chords
    {"6",   "Major 6th", ChordCategory::Sixth, makeMask({0, 4, 7, 9}), 0,             0, false, false},
    {"m6",  "Minor 6th", ChordCategory::Sixth, makeMask({0, 3, 7, 9}), 0,             0, false, false},
    {"6/9", "Major 6/9", ChordCategory::Sixth, makeMask({0, 4, 9, 2}), makeMask({7}), 0, false, false},

    // Add chords
    {"add9",    "Major Add 9",  ChordCategory::Add, makeMask({0, 4, 7, 2}), 0, 0, false, false},
    {"m(add9)", "Minor Add 9",  ChordCategory::Add, makeMask({0, 3, 7, 2}), 0, 0, false, false},
    {"add11",   "Major Add 11", ChordCategory::Add, makeMask({0, 4, 7, 5}), 0, 0, false, false},

    // 9th & Altered chords
    {"9",     "Dominant 9th",          ChordCategory::NinthAltered, makeMask({0, 4, 10, 2}), makeMask({7}),          0,                     false, false},
    {"maj9",  "Major 9th",             ChordCategory::NinthAltered, makeMask({0, 4, 11, 2}), makeMask({7}),          0,                     false, false},
    {"m9",    "Minor 9th",             ChordCategory::NinthAltered, makeMask({0, 3, 10, 2}), makeMask({7}),          0,                     false, false},
    {"9sus4", "Dominant 9th Sus4",     ChordCategory::NinthAltered, makeMask({0, 5, 10, 2}), makeMask({7}),          0,                     false, false},
    {"7b9",   "Dominant 7th Flat 9",   ChordCategory::NinthAltered, makeMask({0, 4, 10, 1}), makeMask({7}),          0,                     false, false},
    {"7#9",   "Dominant 7th Sharp 9",  ChordCategory::NinthAltered, makeMask({0, 4, 10, 3}), makeMask({7}),          0,                     false, false},
    {"7#11",  "Dominant 7th Sharp 11", ChordCategory::NinthAltered, makeMask({0, 4, 10, 6}), makeMask({7}),          0,                     false, false},
    {"7b13",  "Dominant 7th Flat 13",  ChordCategory::NinthAltered, makeMask({0, 4, 10, 8}), makeMask({7}),          0,                     false, false},
    {"7alt",  "Altered Dominant 7th",  ChordCategory::NinthAltered, makeMask({0, 4, 10}),    makeMask({1, 3, 6, 8}), makeMask({7, 2, 9}),   true,  false},

    // 11th chords
    {"11",      "Dominant 11th",       ChordCategory::Eleventh, makeMask({0, 4, 10, 5}), makeMask({7, 2}), 0, false, false},
    {"m11",     "Minor 11th",          ChordCategory::Eleventh, makeMask({0, 3, 10, 5}), makeMask({7, 2}), 0, false, false},
    {"maj11",   "Major 11th",          ChordCategory::Eleventh, makeMask({0, 4, 11, 5}), makeMask({7, 2}), 0, false, false},
    {"maj7#11", "Major 7th Sharp 11",  ChordCategory::Eleventh, makeMask({0, 4, 11, 6}), makeMask({7}),    0, false, false},

    // 13th chords
    {"13",     "Dominant 13th",      ChordCategory::Thirteenth, makeMask({0, 4, 10, 9}), makeMask({7, 2, 5}), 0, false, false},
    {"maj13",  "Major 13th",         ChordCategory::Thirteenth, makeMask({0, 4, 11, 9}), makeMask({7, 2, 5}), 0, false, false},
    {"m13",    "Minor 13th",         ChordCategory::Thirteenth, makeMask({0, 3, 10, 9}), makeMask({7, 2, 5}), 0, false, false},
    {"13sus4", "Dominant 13th Sus4", ChordCategory::Thirteenth, makeMask({0, 5, 10, 9}), makeMask({7, 2}),    0, false, false},
};

int categoryBonus(ChordCategory cat) {
    switch (cat) {
    case ChordCategory::Triad:        return 25;
    case ChordCategory::Seventh:      return 22;
    case ChordCategory::Sixth:        return 20;
    case ChordCategory::Add:          return 18;
    case ChordCategory::NinthAltered: return 15;
    case ChordCategory::Eleventh:     return 12;
    case ChordCategory::Thirteenth:   return 10;
    }
    return 0;
}

bool isUpperTensionInBass(const ChordTemplate& tmpl, int ivFromRoot) {
    switch (tmpl.category) {
    case ChordCategory::Triad:
    case ChordCategory::Seventh:
        return false;
    case ChordCategory::Sixth:
        return std::string_view(tmpl.suffix) == "6/9" && ivFromRoot == 2;
    case ChordCategory::Add:
        return ivFromRoot == 2 || ivFromRoot == 5;
    case ChordCategory::NinthAltered:
        return ivFromRoot == 1 || ivFromRoot == 2 || ivFromRoot == 3 || ivFromRoot == 6 || ivFromRoot == 8;
    case ChordCategory::Eleventh:
        return ivFromRoot == 2 || ivFromRoot == 5 || ivFromRoot == 6;
    case ChordCategory::Thirteenth:
        if (std::string_view(tmpl.suffix) == "13sus4") {
            return ivFromRoot == 2 || ivFromRoot == 9;
        }
        return ivFromRoot == 2 || ivFromRoot == 5 || ivFromRoot == 9;
    }
    return false;
}

bool matchesTemplate(uint16_t relMask, const ChordTemplate& tmpl) {
    if ((relMask & tmpl.reqMask) != tmpl.reqMask) {
        return false;
    }
    if ((relMask & tmpl.forbidMask) != 0) {
        return false;
    }
    const uint16_t allowed = static_cast<uint16_t>(tmpl.reqMask | tmpl.optMask);
    if ((relMask & static_cast<uint16_t>(~allowed & 0x0FFFu)) != 0) {
        return false;
    }
    if (tmpl.isAlt) {
        const uint16_t alt9 = makeMask({1, 3});
        const uint16_t alt5or13 = makeMask({6, 8});
        if ((relMask & alt9) == 0 || (relMask & alt5or13) == 0) {
            return false;
        }
    }
    return true;
}

struct MatchCandidate {
    int score = 0;
    int rootPc = -1;
    int templateIndex = 0;
    const ChordTemplate* tmpl = nullptr;
    bool isSlashUpper = false;
    std::string displayName;
};

} // namespace

void ChordRecognizer::noteOn(int midiNote) {
    if (midiNote < 0 || midiNote > 127) {
        return;
    }
    auto it = std::lower_bound(activeNotes_.begin(), activeNotes_.end(), midiNote);
    if (it == activeNotes_.end() || *it != midiNote) {
        activeNotes_.insert(it, midiNote);
    }
}

void ChordRecognizer::noteOff(int midiNote) {
    auto it = std::lower_bound(activeNotes_.begin(), activeNotes_.end(), midiNote);
    if (it != activeNotes_.end() && *it == midiNote) {
        activeNotes_.erase(it);
    }
}

void ChordRecognizer::clear() {
    activeNotes_.clear();
}

std::vector<int> ChordRecognizer::activeNotes() const {
    return activeNotes_;
}

ChordAnalysis ChordRecognizer::analyze() const {
    return analyzeNotes(activeNotes_);
}

std::string ChordRecognizer::pitchClassName(int pitchClass) {
    const int pc = ((pitchClass % 12) + 12) % 12;
    return kPitchClassNames[static_cast<size_t>(pc)];
}

std::string ChordRecognizer::midiNoteName(int midiNote) {
    const int pc = ((midiNote % 12) + 12) % 12;
    const int floorDiv12 = (midiNote >= 0) ? (midiNote / 12) : ((midiNote - 11) / 12);
    const int octave = floorDiv12 - 1;
    return pitchClassName(pc) + std::to_string(octave);
}

ChordAnalysis ChordRecognizer::analyzeNotes(const std::vector<int>& midiNotes) {
    ChordAnalysis result;

    std::vector<int> notes;
    notes.reserve(midiNotes.size());
    for (int n : midiNotes) {
        if (n >= 0 && n <= 127) {
            notes.push_back(n);
        }
    }
    if (notes.empty()) {
        return result;
    }

    std::sort(notes.begin(), notes.end());
    notes.erase(std::unique(notes.begin(), notes.end()), notes.end());

    result.activeNoteNames.reserve(notes.size());
    uint16_t pcMask = 0;
    for (int n : notes) {
        result.activeNoteNames.push_back(midiNoteName(n));
        pcMask |= static_cast<uint16_t>(1u << (n % 12));
    }

    const int lowestNote = notes.front();
    const int bassPc = lowestNote % 12;
    const std::string bassName = pitchClassName(bassPc);

    result.lowestMidiNote = lowestNote;
    result.bassPitchClass = bassPc;
    result.bassName = bassName;

    const int pcCount = popcount12(pcMask);

    // 1 distinct pitch class
    if (pcCount == 1) {
        result.hasChord = true;
        result.isSingleNote = true;
        result.rootPitchClass = bassPc;
        result.rootName = bassName;
        result.displayName = bassName;
        result.quality = "Single Note";
        result.inversionText = "";
        return result;
    }

    // 2 distinct pitch classes (dyads)
    if (pcCount == 2) {
        result.hasChord = true;
        result.isSingleNote = false;
        result.rootPitchClass = bassPc;
        result.rootName = bassName;
        result.isInversion = false;
        result.isSlashChord = false;
        result.inversionText = "Root Position";

        int otherPc = -1;
        for (int pc = 0; pc < 12; ++pc) {
            if (pc != bassPc && (pcMask & (1u << pc)) != 0) {
                otherPc = pc;
                break;
            }
        }
        const int interval = (otherPc - bassPc + 12) % 12;
        switch (interval) {
        case 7:
            result.displayName = bassName + "5";
            result.quality = "Power Chord";
            break;
        case 4:
            result.displayName = bassName + " (no5)";
            result.quality = "Major (no 5th)";
            break;
        case 3:
            result.displayName = bassName + "m (no5)";
            result.quality = "Minor (no 5th)";
            break;
        case 1:
            result.displayName = bassName + " (b2 dyad)";
            result.quality = "Minor 2nd Dyad";
            break;
        case 2:
            result.displayName = bassName + " (2 dyad)";
            result.quality = "Major 2nd Dyad";
            break;
        case 5:
            result.displayName = bassName + " (4 dyad)";
            result.quality = "Perfect 4th Dyad";
            break;
        case 6:
            result.displayName = bassName + " (b5 dyad)";
            result.quality = "Tritone Dyad";
            break;
        case 8:
            result.displayName = bassName + " (b6 dyad)";
            result.quality = "Minor 6th Dyad";
            break;
        case 9:
            result.displayName = bassName + " (6 dyad)";
            result.quality = "Major 6th Dyad";
            break;
        case 10:
            result.displayName = bassName + " (b7 dyad)";
            result.quality = "Minor 7th Dyad";
            break;
        case 11:
            result.displayName = bassName + " (7 dyad)";
            result.quality = "Major 7th Dyad";
            break;
        default:
            result.displayName = bassName + " (dyad)";
            result.quality = "Dyad";
            break;
        }
        return result;
    }

    // 3+ distinct pitch classes
    std::vector<MatchCandidate> candidates;
    constexpr int kNumTemplates = static_cast<int>(sizeof(kTemplates) / sizeof(kTemplates[0]));

    // Mode A: Full-chord matching over all pitch classes
    for (int rootPc = 0; rootPc < 12; ++rootPc) {
        if ((pcMask & (1u << rootPc)) == 0) {
            continue;
        }
        const uint16_t relMask = rotateRight12(pcMask, rootPc);
        for (int ti = 0; ti < kNumTemplates; ++ti) {
            const ChordTemplate& tmpl = kTemplates[ti];
            if (!matchesTemplate(relMask, tmpl)) {
                continue;
            }

            const uint16_t omittedOpt = static_cast<uint16_t>(tmpl.optMask & static_cast<uint16_t>(~relMask));
            const int omittedCount = popcount12(omittedOpt);

            int score = 1000;
            if (rootPc == bassPc) {
                score += 400;
            } else {
                const int ivFromRoot = (bassPc - rootPc + 12) % 12;
                if (isUpperTensionInBass(tmpl, ivFromRoot)) {
                    score -= 350;
                } else if (omittedCount > 0 && tmpl.category >= ChordCategory::NinthAltered) {
                    score -= 250;
                }
            }

            if (omittedCount == 0) {
                score += 30;
            } else {
                score -= 20 * omittedCount;
            }
            score += categoryBonus(tmpl.category);

            std::string name = pitchClassName(rootPc) + tmpl.suffix;
            if (rootPc != bassPc) {
                name += "/" + bassName;
            }

            candidates.push_back(MatchCandidate{score, rootPc, ti, &tmpl, false, std::move(name)});
        }
    }

    // Mode B: Slash-bass upper-structure triad/7th matching on PC \ {bass}
    if (pcCount >= 4) {
        const uint16_t upperMask = static_cast<uint16_t>(pcMask & static_cast<uint16_t>(~(1u << bassPc)));
        for (int rootPc = 0; rootPc < 12; ++rootPc) {
            if ((upperMask & (1u << rootPc)) == 0) {
                continue;
            }
            const uint16_t relMask = rotateRight12(upperMask, rootPc);
            for (int ti = 0; ti < kNumTemplates; ++ti) {
                const ChordTemplate& tmpl = kTemplates[ti];
                if (!tmpl.allowInSlashUpper || !matchesTemplate(relMask, tmpl)) {
                    continue;
                }

                int score = 750;
                score += (tmpl.category == ChordCategory::Triad) ? 25 : 15;
                const uint16_t omittedOpt = static_cast<uint16_t>(tmpl.optMask & static_cast<uint16_t>(~relMask));
                const int omittedCount = popcount12(omittedOpt);
                if (omittedCount == 0) {
                    score += 10;
                } else {
                    score -= 20 * omittedCount;
                }

                std::string name = pitchClassName(rootPc) + tmpl.suffix + "/" + bassName;
                candidates.push_back(MatchCandidate{score, rootPc, ti, &tmpl, true, std::move(name)});
            }
        }
    }

    if (candidates.empty()) {
        // Cluster fallback
        result.hasChord = true;
        result.isSingleNote = false;
        result.rootPitchClass = bassPc;
        result.rootName = bassName;
        result.isInversion = false;
        result.isSlashChord = false;
        result.displayName = "Cluster (" + bassName + ")";
        result.quality = "Unclassified";
        result.inversionText = "";
        return result;
    }

    std::sort(candidates.begin(), candidates.end(), [bassPc](const MatchCandidate& a, const MatchCandidate& b) {
        if (a.score != b.score) {
            return a.score > b.score;
        }
        if (a.isSlashUpper != b.isSlashUpper) {
            return !a.isSlashUpper;
        }
        if (a.templateIndex != b.templateIndex) {
            return a.templateIndex < b.templateIndex;
        }
        const int distA = (a.rootPc - bassPc + 12) % 12;
        const int distB = (b.rootPc - bassPc + 12) % 12;
        return distA < distB;
    });

    const MatchCandidate& best = candidates.front();
    result.hasChord = true;
    result.isSingleNote = false;
    result.rootPitchClass = best.rootPc;
    result.rootName = pitchClassName(best.rootPc);
    result.quality = best.tmpl->quality;
    result.displayName = best.displayName;

    if (bassPc == best.rootPc) {
        result.isSlashChord = false;
        result.isInversion = false;
        result.inversionText = "Root Position";
    } else {
        result.isSlashChord = true;
        if (!best.isSlashUpper) {
            const int iv = (bassPc - best.rootPc + 12) % 12;
            if (iv >= 2 && iv <= 5) {
                result.isInversion = true;
                result.inversionText = "1st Inversion";
            } else if (iv >= 6 && iv <= 8) {
                result.isInversion = true;
                result.inversionText = "2nd Inversion";
            } else if (iv >= 9 && iv <= 11) {
                result.isInversion = true;
                result.inversionText = "3rd Inversion";
            } else {
                result.isInversion = false;
                result.inversionText = "Slash Bass";
            }
        } else {
            result.isInversion = false;
            result.inversionText = "Slash Bass";
        }
    }

    // Populate up to 3 alternates
    if (std::string_view(best.tmpl->suffix) == "6") {
        std::string add13Name = result.rootName + "add13";
        if (result.isSlashChord) {
            add13Name += "/" + bassName;
        }
        result.alternates.push_back(std::move(add13Name));
    }

    for (size_t i = 1; i < candidates.size() && result.alternates.size() < 3; ++i) {
        const std::string& altName = candidates[i].displayName;
        if (altName == result.displayName) {
            continue;
        }
        if (std::find(result.alternates.begin(), result.alternates.end(), altName) == result.alternates.end()) {
            result.alternates.push_back(altName);
        }
    }

    return result;
}

} // namespace isynth::chord
