#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

/** Keeps the peaks of the input until the same sound comes out.

    The plugin answers late; a meter fed straight from the input would move
    before the sound it shows is heard. The peaks wait here, one millisecond
    to a slot, for as long as the sound waits. */
class LatePeak
{
public:
    void prepare (double sampleRate, int delaySamples)
    {
        delay = std::max (0, delaySamples);
        slotLength = std::max (1, (int) std::lround (sampleRate / 1000.0));
        // Enough slots to hold every instant from (now - delay) to now.
        slots.assign ((size_t) (delay / slotLength + 3), Slot());
        reset();
    }

    void reset() noexcept
    {
        std::fill (slots.begin(), slots.end(), Slot());
    }

    /** Takes the peak of the block that starts at input time `time`, and
        returns the highest peak of the input heard from (time - delay) to
        (time - delay + numSamples): what is coming out during this block. */
    float push (float blockPeak, std::int64_t time, int numSamples) noexcept
    {
        if (numSamples <= 0 || slots.empty())
            return 0.0f;

        const auto numSlots = (std::int64_t) slots.size();
        float out = 0.0f;

        // What was heard before this block…
        const std::int64_t from = time - delay;
        const std::int64_t to = std::min (from + numSamples, time);

        if (from < to)
            for (std::int64_t number = slotOf (from); number <= slotOf (to - 1); ++number)
            {
                const Slot& slot = slots[(size_t) wrap (number, numSlots)];

                if (slot.number == number)
                    out = std::max (out, slot.peak);
            }

        // …and this block itself, when it is longer than the delay.
        if (numSamples > delay && blockPeak > out)
            out = blockPeak;

        // Only the end of a very long block can still be asked for.
        const std::int64_t last = slotOf (time + numSamples - 1);

        for (std::int64_t number = std::max (slotOf (time), last - numSlots + 1); number <= last; ++number)
        {
            Slot& slot = slots[(size_t) wrap (number, numSlots)];

            if (slot.number != number)
                slot = { number, 0.0f };

            // Written so that an invalid peak (NaN) is skipped, not stored.
            if (blockPeak > slot.peak)
                slot.peak = blockPeak;
        }

        return out;
    }

private:
    struct Slot
    {
        std::int64_t number = std::numeric_limits<std::int64_t>::min(); // which millisecond it holds
        float peak = 0.0f;
    };

    std::int64_t slotOf (std::int64_t time) const noexcept
    {
        const std::int64_t quotient = time / slotLength;
        return (time % slotLength != 0 && time < 0) ? quotient - 1 : quotient;
    }

    static std::int64_t wrap (std::int64_t number, std::int64_t size) noexcept
    {
        const std::int64_t rest = number % size;
        return rest < 0 ? rest + size : rest;
    }

    int delay = 0, slotLength = 1;
    std::vector<Slot> slots;
};
