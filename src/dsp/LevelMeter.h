#pragma once

#include <atomic>
#include <cmath>

/** Carries a peak level from the audio thread to the window, without locks.

    The audio thread calls push() with each block; the window calls read()
    whenever it redraws and gets the highest peak seen since its last call. */
class LevelMeter
{
public:
    /** Audio thread. Keeps the largest absolute sample value seen so far. */
    void push (const float* samples, int count) noexcept
    {
        float blockPeak = 0.0f;

        for (int i = 0; i < count; ++i)
        {
            const float magnitude = std::abs (samples[i]);

            // Written so that an invalid sample (NaN) is skipped, not stored.
            if (magnitude > blockPeak)
                blockPeak = magnitude;
        }

        pushPeak (blockPeak);
    }

    /** Audio thread. The same, for a peak measured elsewhere. */
    void pushPeak (float blockPeak) noexcept
    {
        float current = peak.load (std::memory_order_relaxed);

        // Written so that an invalid peak (NaN) is skipped, not stored.
        while (blockPeak > current
               && ! peak.compare_exchange_weak (current, blockPeak, std::memory_order_relaxed))
        {
        }
    }

    /** Window thread. Returns the peak since the last call and starts over. */
    float read() noexcept
    {
        return peak.exchange (0.0f, std::memory_order_relaxed);
    }

private:
    std::atomic<float> peak { 0.0f };
};
