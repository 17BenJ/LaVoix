#pragma once

#include <array>
#include <atomic>

/** What the voice was doing at one instant, as MIDI note numbers (69 = La
    440, with decimals). Below 0: no note. */
struct PitchPoint
{
    float sung = -1.0f;      // the note as it came in
    float corrected = -1.0f; // the note as it goes out; no note when the autotune is off
};

/** Carries the notes from the audio thread to the window, a hundred times a
    second, without locks: one thread writes, one thread reads. */
class PitchHistory
{
public:
    static constexpr int pointsPerSecond = 100;

    /** Audio thread. When nobody has read for ten seconds, new points are dropped. */
    void push (PitchPoint point) noexcept
    {
        const int write = writeIndex.load (std::memory_order_relaxed);
        const int next = (write + 1) & (capacity - 1);

        if (next == readIndex.load (std::memory_order_acquire))
            return;

        points[(size_t) write] = point;
        writeIndex.store (next, std::memory_order_release);
    }

    /** Window thread. Copies the points not read yet, oldest first, and
        returns how many there were (maxPoints at most). */
    int pull (PitchPoint* destination, int maxPoints) noexcept
    {
        int read = readIndex.load (std::memory_order_relaxed);
        const int write = writeIndex.load (std::memory_order_acquire);
        int count = 0;

        while (read != write && count < maxPoints)
        {
            destination[count++] = points[(size_t) read];
            read = (read + 1) & (capacity - 1);
        }

        readIndex.store (read, std::memory_order_release);
        return count;
    }

    /** Window thread. Forgets the points not read yet. */
    void clear() noexcept
    {
        readIndex.store (writeIndex.load (std::memory_order_acquire), std::memory_order_release);
    }

private:
    static constexpr int capacity = 1024; // a power of two: ten seconds

    std::array<PitchPoint, capacity> points;
    std::atomic<int> writeIndex { 0 }, readIndex { 0 };
};
