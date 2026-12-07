#include "input/KeyboardPianoController.h"

#include <algorithm>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace isynth::input {

KeyboardPianoController::KeyboardPianoController(NoteEventCallback callback)
    : callback_(std::move(callback)) {
    kbCount_.fill(0);
}

void KeyboardPianoController::setCallback(NoteEventCallback callback) {
    callback_ = std::move(callback);
}

int KeyboardPianoController::baseOctave() const {
    return baseOctave_;
}

void KeyboardPianoController::setBaseOctave(int octave) {
    baseOctave_ = std::max(kMinOctave, std::min(octave, kMaxOctave));
}

void KeyboardPianoController::octaveUp() {
    setBaseOctave(baseOctave_ + 1);
}

void KeyboardPianoController::octaveDown() {
    setBaseOctave(baseOctave_ - 1);
}

std::optional<int> KeyboardPianoController::semitoneOffsetForVirtualKey(uint32_t virtualKey) {
    switch (virtualKey) {
    // Lower row (offsets 0..16 relative to baseOctave)
    case 'Z': return 0;
    case 'S': return 1;
    case 'X': return 2;
    case 'D': return 3;
    case 'C': return 4;
    case 'V': return 5;
    case 'G': return 6;
    case 'B': return 7;
    case 'H': return 8;
    case 'N': return 9;
    case 'J': return 10;
    case 'M': return 11;
    case VK_OEM_COMMA: return 12;
    case 'L': return 13;
    case VK_OEM_PERIOD: return 14;
    case VK_OEM_1: return 15;
    case VK_OEM_2: return 16;

    // Upper row (offsets 12..31 relative to baseOctave)
    case 'Q': return 12;
    case '2': return 13;
    case 'W': return 14;
    case '3': return 15;
    case 'E': return 16;
    case 'R': return 17;
    case '5': return 18;
    case 'T': return 19;
    case '6': return 20;
    case 'Y': return 21;
    case '7': return 22;
    case 'U': return 23;
    case 'I': return 24;
    case '9': return 25;
    case 'O': return 26;
    case '0': return 27;
    case 'P': return 28;
    case VK_OEM_4: return 29;
    case VK_OEM_PLUS: return 30;
    case VK_OEM_6: return 31;

    default:
        return std::nullopt;
    }
}

int KeyboardPianoController::totalRefCount(int midiNote) const {
    if (midiNote < 0 || midiNote > 127) {
        return 0;
    }
    int count = static_cast<int>(kbCount_[static_cast<size_t>(midiNote)]);
    if (activeMouseMidi_.has_value() && *activeMouseMidi_ == midiNote) {
        ++count;
    }
    return count;
}

void KeyboardPianoController::incrementKeyboardNote(int midiNote) {
    if (midiNote < 0 || midiNote > 127) {
        return;
    }
    const bool wasActive = (totalRefCount(midiNote) > 0);
    auto& count = kbCount_[static_cast<size_t>(midiNote)];
    if (count < 255) {
        ++count;
    }
    if (!wasActive && callback_) {
        callback_(midiNote, true);
    }
}

void KeyboardPianoController::decrementKeyboardNote(int midiNote) {
    if (midiNote < 0 || midiNote > 127) {
        return;
    }
    auto& count = kbCount_[static_cast<size_t>(midiNote)];
    if (count == 0) {
        return;
    }
    --count;
    if (totalRefCount(midiNote) == 0 && callback_) {
        callback_(midiNote, false);
    }
}

bool KeyboardPianoController::handleKeyDown(uint32_t virtualKey, bool isRepeat) {
    if (virtualKey == VK_LEFT || virtualKey == VK_DOWN || virtualKey == VK_F1) {
        if (!isRepeat) {
            octaveDown();
        }
        return true;
    }
    if (virtualKey == VK_RIGHT || virtualKey == VK_UP || virtualKey == VK_F2) {
        if (!isRepeat) {
            octaveUp();
        }
        return true;
    }
    if (virtualKey == VK_ESCAPE) {
        if (!isRepeat) {
            releaseAll();
        }
        return true;
    }

    const auto offset = semitoneOffsetForVirtualKey(virtualKey);
    if (!offset.has_value()) {
        return false;
    }

    if (isRepeat) {
        return true;
    }
    if (activeVkToMidi_.find(virtualKey) != activeVkToMidi_.end()) {
        return true;
    }

    const int midiNote = (baseOctave_ + 1) * 12 + *offset;
    if (midiNote < 0 || midiNote > 127) {
        return false;
    }

    activeVkToMidi_[virtualKey] = midiNote;
    incrementKeyboardNote(midiNote);
    return true;
}

bool KeyboardPianoController::handleKeyUp(uint32_t virtualKey) {
    const auto it = activeVkToMidi_.find(virtualKey);
    if (it == activeVkToMidi_.end()) {
        return false;
    }
    const int midiNote = it->second;
    activeVkToMidi_.erase(it);
    decrementKeyboardNote(midiNote);
    return true;
}

void KeyboardPianoController::handleMouseNoteDown(int midiNote) {
    if (midiNote < 0 || midiNote > 127) {
        handleMouseNoteUp();
        return;
    }
    if (activeMouseMidi_.has_value() && *activeMouseMidi_ == midiNote) {
        return;
    }

    const std::optional<int> previousMouse = activeMouseMidi_;
    activeMouseMidi_ = midiNote;

    const bool wasNewNoteActive = (totalRefCount(midiNote) > 1); // count includes activeMouseMidi_ == midiNote
    if (!wasNewNoteActive && callback_) {
        callback_(midiNote, true);
    }

    if (previousMouse.has_value()) {
        const int prevMidi = *previousMouse;
        if (totalRefCount(prevMidi) == 0 && callback_) {
            callback_(prevMidi, false);
        }
    }
}

void KeyboardPianoController::handleMouseNoteUp() {
    if (!activeMouseMidi_.has_value()) {
        return;
    }
    const int prevMidi = *activeMouseMidi_;
    activeMouseMidi_.reset();
    if (totalRefCount(prevMidi) == 0 && callback_) {
        callback_(prevMidi, false);
    }
}

void KeyboardPianoController::releaseAll() {
    std::vector<int> toRelease;
    toRelease.reserve(16);
    for (int note = 0; note < 128; ++note) {
        if (totalRefCount(note) > 0) {
            toRelease.push_back(note);
        }
    }

    activeVkToMidi_.clear();
    kbCount_.fill(0);
    activeMouseMidi_.reset();

    if (callback_) {
        for (int note : toRelease) {
            callback_(note, false);
        }
    }
}

bool KeyboardPianoController::isNoteActive(int midiNote) const {
    return totalRefCount(midiNote) > 0;
}

std::vector<int> KeyboardPianoController::activeNotes() const {
    std::vector<int> notes;
    for (int note = 0; note < 128; ++note) {
        if (totalRefCount(note) > 0) {
            notes.push_back(note);
        }
    }
    return notes;
}

std::string KeyboardPianoController::keyLabelForMidi(int midiNote, int baseOctave) {
    const int baseMidi = (baseOctave + 1) * 12;
    const int offset = midiNote - baseMidi;
    switch (offset) {
    case 0: return "Z";
    case 1: return "S";
    case 2: return "X";
    case 3: return "D";
    case 4: return "C";
    case 5: return "V";
    case 6: return "G";
    case 7: return "B";
    case 8: return "H";
    case 9: return "N";
    case 10: return "J";
    case 11: return "M";
    case 12: return "Q";
    case 13: return "2";
    case 14: return "W";
    case 15: return "3";
    case 16: return "E";
    case 17: return "R";
    case 18: return "5";
    case 19: return "T";
    case 20: return "6";
    case 21: return "Y";
    case 22: return "7";
    case 23: return "U";
    case 24: return "I";
    case 25: return "9";
    case 26: return "O";
    case 27: return "0";
    case 28: return "P";
    case 29: return "[";
    case 30: return "=";
    case 31: return "]";
    default: return "";
    }
}

} // namespace isynth::input
