#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <limits>

/** What a setting was worth at any recent input time.

    The sound waits inside the plugin before it is worked on; a knob turned
    now belongs to the sound that comes in now. So the changes are written
    down with their time, and whoever works on the delayed sound asks what
    the setting was when that sound came in.

    Holds the first value and `capacity` changes; past that, the oldest is
    forgotten. Value needs operator==. For one thread. */
template <typename Value>
class Timeline
{
public:
    static constexpr int capacity = 1024;

    Timeline() noexcept { reset (Value()); }

    /** Worth `value` at all times. */
    void reset (const Value& value) noexcept
    {
        oldest = 0;
        count = 1;
        entries[0] = { std::numeric_limits<std::int64_t>::min(), value };
    }

    /** Worth `value` from `time` on. Ignored when that is what it was worth
        already. Times are expected in order: an earlier one counts as the
        time of the newest change. */
    void set (std::int64_t time, const Value& value) noexcept
    {
        Entry& newest = entry (count - 1);

        // (std::equal_to rather than ==, which compilers warn about for floats.)
        if (std::equal_to<Value>() (newest.value, value))
            return;

        if (time <= newest.time)
        {
            newest.value = value;
            return;
        }

        if (count == size)
            oldest = (oldest + 1) % size;
        else
            ++count;

        entry (count - 1) = { time, value };
    }

    /** What it was worth at `time`. Before the oldest change still kept:
        the oldest value kept. */
    const Value& at (std::int64_t time) const noexcept
    {
        // The last entry at or before `time`, by halving.
        int low = 0, high = count - 1;

        while (low < high)
        {
            const int middle = (low + high + 1) / 2;

            if (entry (middle).time <= time)
                low = middle;
            else
                high = middle - 1;
        }

        return entry (low).value;
    }

    /** When it next changes after `time`; the largest time there is when
        it does not. */
    std::int64_t nextChangeAfter (std::int64_t time) const noexcept
    {
        // The first entry after `time`, by halving; `count` when there is none.
        int low = 0, high = count;

        while (low < high)
        {
            const int middle = (low + high) / 2;

            if (entry (middle).time <= time)
                low = middle + 1;
            else
                high = middle;
        }

        return low < count ? entry (low).time : std::numeric_limits<std::int64_t>::max();
    }

private:
    struct Entry
    {
        std::int64_t time = 0;
        Value value {};
    };

    static constexpr int size = capacity + 1;

    Entry& entry (int index) noexcept { return entries[(size_t) ((oldest + index) % size)]; }
    const Entry& entry (int index) const noexcept { return entries[(size_t) ((oldest + index) % size)]; }

    std::array<Entry, (size_t) size> entries;
    int oldest = 0, count = 1;
};
