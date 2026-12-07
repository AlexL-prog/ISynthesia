#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace isynth::dsp {

enum class MidiEventType : uint8_t {
    NoteOn = 0,
    NoteOff,
    AllNotesOff,
    Panic
};

struct MidiEvent {
    MidiEventType type = MidiEventType::NoteOn;
    int note = 0;          // MIDI 0..127 for NoteOn/NoteOff
    float velocity = 0.0f; // normalized [0.0f, 1.0f]
};

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4324) // structure was padded due to alignment specifier
#endif

template <size_t Capacity = 512>
class SpscEventQueue {
    static_assert(Capacity >= 2 && (Capacity & (Capacity - 1)) == 0,
                  "SpscEventQueue Capacity must be a power of two");
    static_assert(Capacity <= (size_t{1} << 30),
                  "SpscEventQueue Capacity must fit safely in uint32_t arithmetic");

public:
    static constexpr size_t kCapacity = Capacity;
    static constexpr size_t kMask = Capacity - 1;

    SpscEventQueue() = default;
    SpscEventQueue(const SpscEventQueue&) = delete;
    SpscEventQueue& operator=(const SpscEventQueue&) = delete;

    // UI / producer thread ONLY
    bool tryPush(const MidiEvent& ev) noexcept {
        const uint32_t w = writeIndex_.load(std::memory_order_relaxed);
        const uint32_t r = readIndex_.load(std::memory_order_acquire);
        if (static_cast<uint32_t>(w - r) >= static_cast<uint32_t>(Capacity)) {
            return false;
        }
        buffer_[static_cast<size_t>(w) & kMask] = ev;
        writeIndex_.store(w + 1u, std::memory_order_release);
        return true;
    }

    // Audio / consumer thread ONLY
    bool tryPop(MidiEvent& ev) noexcept {
        const uint32_t r = readIndex_.load(std::memory_order_relaxed);
        const uint32_t w = writeIndex_.load(std::memory_order_acquire);
        if (r == w) {
            return false;
        }
        ev = buffer_[static_cast<size_t>(r) & kMask];
        readIndex_.store(r + 1u, std::memory_order_release);
        return true;
    }

    // Audio / consumer thread ONLY: drains all currently queued events FIFO
    template <typename Fn>
    size_t drainAll(Fn&& fn) noexcept {
        uint32_t r = readIndex_.load(std::memory_order_relaxed);
        const uint32_t w = writeIndex_.load(std::memory_order_acquire);
        size_t count = 0;
        while (r != w) {
            fn(buffer_[static_cast<size_t>(r) & kMask]);
            ++r;
            ++count;
        }
        if (count > 0) {
            readIndex_.store(r, std::memory_order_release);
        }
        return count;
    }

    // Only safe when audio stream is stopped (no concurrent producer/consumer)
    void reset() noexcept {
        writeIndex_.store(0u, std::memory_order_relaxed);
        readIndex_.store(0u, std::memory_order_release);
    }

    size_t sizeApprox() const noexcept {
        const uint32_t r = readIndex_.load(std::memory_order_acquire);
        const uint32_t w = writeIndex_.load(std::memory_order_acquire);
        const uint32_t diff = static_cast<uint32_t>(w - r);
        return std::min(static_cast<size_t>(diff), Capacity);
    }

    bool empty() const noexcept {
        const uint32_t r = readIndex_.load(std::memory_order_acquire);
        const uint32_t w = writeIndex_.load(std::memory_order_acquire);
        return r == w;
    }

private:
    alignas(64) std::atomic<uint32_t> writeIndex_{0};
    alignas(64) std::atomic<uint32_t> readIndex_{0};
    alignas(64) std::array<MidiEvent, Capacity> buffer_{};
};

#ifdef _MSC_VER
#pragma warning(pop)
#endif

} // namespace isynth::dsp
