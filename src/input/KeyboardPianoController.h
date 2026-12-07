#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace isynth::input {

using NoteEventCallback = std::function<void(int midiNote, bool isNoteOn)>;

class KeyboardPianoController {
public:
    static constexpr int kMinOctave = 1;
    static constexpr int kMaxOctave = 6;
    static constexpr int kDefaultOctave = 3;

    explicit KeyboardPianoController(NoteEventCallback callback = nullptr);

    void setCallback(NoteEventCallback callback);

    int baseOctave() const;
    void setBaseOctave(int octave);
    void octaveUp();
    void octaveDown();

    bool handleKeyDown(uint32_t virtualKey, bool isRepeat);
    bool handleKeyUp(uint32_t virtualKey);

    void handleMouseNoteDown(int midiNote);
    void handleMouseNoteUp();

    void releaseAll();

    bool isNoteActive(int midiNote) const;
    std::vector<int> activeNotes() const;

    static std::string keyLabelForMidi(int midiNote, int baseOctave);

private:
    static std::optional<int> semitoneOffsetForVirtualKey(uint32_t virtualKey);
    int totalRefCount(int midiNote) const;
    void incrementKeyboardNote(int midiNote);
    void decrementKeyboardNote(int midiNote);

    NoteEventCallback callback_;
    int baseOctave_ = kDefaultOctave;
    std::unordered_map<uint32_t, int> activeVkToMidi_;
    std::array<uint8_t, 128> kbCount_{};
    std::optional<int> activeMouseMidi_;
};

} // namespace isynth::input
