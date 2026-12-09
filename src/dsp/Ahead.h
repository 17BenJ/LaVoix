#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

/** Decisions about sound that has been heard but not played yet.

    The sound waits inside the plugin. Whoever listens to it as it comes in
    can decide what to do with a sample, or with samples already gone by,
    while they are still waiting; whoever works on the sound as it leaves
    the wait reads the decision made for that very sample.

    One value per input sample, 0 until something is written. Time is the
    rank of a sample since prepare() or reset(). For one thread. */
class Ahead
{
public:
    /** `lengthSamples`: how many samples are kept, the newest included. */
    void prepare (int lengthSamples)
    {
        values.assign ((size_t) std::max (1, lengthSamples), 0.0f);
        reset();
    }

    void reset() noexcept
    {
        std::fill (values.begin(), values.end(), 0.0f);
        now = -1;
    }

    /** Once per input sample: that sample becomes the newest, with nothing
        decided about it yet. The first call makes it time 0. */
    void advance() noexcept
    {
        ++now;
        values[slot (now)] = 0.0f;
    }

    /** The time of the newest sample; -1 before the first advance(). */
    std::int64_t getNow() const noexcept { return now; }

    /** Keeps the larger of `value` and what was there. Ignored for a sample
        not heard yet, or too old to be kept. */
    void raise (std::int64_t time, float value) noexcept
    {
        if (holds (time) && value > values[slot (time)])
            values[slot (time)] = value;
    }

    /** What was decided for the sample of `time`; 0 if nothing was, or if
        it is out of reach. */
    float read (std::int64_t time) const noexcept
    {
        return holds (time) ? values[slot (time)] : 0.0f;
    }

private:
    bool holds (std::int64_t time) const noexcept
    {
        return time >= 0 && time <= now && time > now - (std::int64_t) values.size();
    }

    size_t slot (std::int64_t time) const noexcept
    {
        return (size_t) (time % (std::int64_t) values.size());
    }

    std::vector<float> values { 0.0f };
    std::int64_t now = -1;
};

/** The same for anything else there is one of per input sample: several
    things decided together. A Value as new until something is written. */
template <typename Value>
class AheadOf
{
public:
    /** `lengthSamples`: how many samples are kept, the newest included. */
    void prepare (int lengthSamples)
    {
        values.assign ((size_t) std::max (1, lengthSamples), Value());
        reset();
    }

    void reset() noexcept
    {
        std::fill (values.begin(), values.end(), Value());
        now = -1;
        head = 0;
    }

    /** Once per input sample: that sample becomes the newest, with nothing
        decided about it yet. The first call makes it time 0. */
    void advance() noexcept
    {
        ++now;
        head = head + 1 == values.size() ? 0 : head + 1;
        values[head] = Value();
    }

    /** The time of the newest sample; -1 before the first advance(). */
    std::int64_t getNow() const noexcept { return now; }

    /** The time of the oldest sample still kept. */
    std::int64_t getOldest() const noexcept { return std::max (std::int64_t (0), now + 1 - (std::int64_t) values.size()); }

    /** Where to write what is decided for the sample of `time`; nullptr for
        a sample not heard yet, or too old to be kept. */
    Value* find (std::int64_t time) noexcept
    {
        return holds (time) ? &values[slot (time)] : nullptr;
    }

    /** What was decided for the sample of `time`; a Value as new if
        nothing was, or if it is out of reach. */
    Value read (std::int64_t time) const noexcept
    {
        return holds (time) ? values[slot (time)] : Value();
    }

private:
    bool holds (std::int64_t time) const noexcept
    {
        return time >= 0 && time <= now && time > now - (std::int64_t) values.size();
    }

    size_t slot (std::int64_t time) const noexcept
    {
        const auto back = (size_t) (now - time);
        return head >= back ? head - back : head + values.size() - back;
    }

    std::vector<Value> values { Value() };
    std::int64_t now = -1;
    size_t head = 0;
};
