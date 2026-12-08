#include "dsp/Ahead.h"
#include "dsp/LatePeak.h"
#include "dsp/Timeline.h"

#include <juce_core/juce_core.h>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <limits>

namespace
{
constexpr std::int64_t longAgo = std::numeric_limits<std::int64_t>::min();
constexpr std::int64_t farAhead = std::numeric_limits<std::int64_t>::max();

struct Pair
{
    int a = 0;
    bool b = false;
    bool operator== (const Pair& other) const noexcept { return a == other.a && b == other.b; }
};
} // namespace

TEST_CASE ("un réglage daté rend ce qu'il valait à chaque instant", "[timeline]")
{
    Timeline<int> line;
    line.reset (3);
    CHECK (line.at (-5) == 3);
    CHECK (line.at (1000000) == 3);

    line.set (100, 4);
    line.set (200, 5);
    CHECK (line.at (99) == 3);
    CHECK (line.at (100) == 4);
    CHECK (line.at (199) == 4);
    CHECK (line.at (200) == 5);
    CHECK (line.at (farAhead) == 5);
    CHECK (line.at (longAgo) == 3);
}

TEST_CASE ("redire la même valeur ne prend pas de place", "[timeline]")
{
    Timeline<int> line;
    line.reset (3);
    line.set (100, 4);
    line.set (200, 5);
    line.set (300, 5);
    CHECK (line.at (250) == 5);

    // The first value and two changes are kept: 1022 more changes still fit.
    for (int i = 0; i < 1022; ++i)
        line.set (1000 + i, 10 + i);

    CHECK (line.at (-5) == 3);
    CHECK (line.at (150) == 4);
    CHECK (line.at (2021) == 1031);

    // One more, and the oldest is forgotten.
    line.set (5000, -1);
    CHECK (line.at (-5) == 4);
    CHECK (line.at (150) == 4);
    CHECK (line.at (5000) == -1);
}

TEST_CASE ("après 2000 changements d'affilée, les plus anciens sont oubliés", "[timeline]")
{
    Timeline<int> line;
    line.reset (0);

    for (int i = 1; i <= 2000; ++i)
        line.set (10 * i, i);

    // The 1025 newest are kept: the values 976 to 2000.
    CHECK (line.at (longAgo) == 976);
    CHECK (line.at (0) == 976);
    CHECK (line.at (9769) == 976);
    CHECK (line.at (9770) == 977);
    CHECK (line.at (15004) == 1500);
    CHECK (line.at (20000) == 2000);
    CHECK (line.at (farAhead) == 2000);

    line.reset (7);
    CHECK (line.at (0) == 7);
    CHECK (line.at (15004) == 7);
    CHECK (line.at (farAhead) == 7);
}

TEST_CASE ("deux changements au même instant : le dernier compte", "[timeline]")
{
    Timeline<Pair> line;
    line.reset ({ 1, false });
    line.set (100, { 2, false });
    line.set (100, { 2, true });
    CHECK (line.at (99) == Pair { 1, false });
    CHECK (line.at (100) == Pair { 2, true });

    // A clock that steps back does not put the changes out of order.
    line.set (50, { 9, true });
    CHECK (line.at (99) == Pair { 1, false });
    CHECK (line.at (100) == Pair { 9, true });
}

TEST_CASE ("un réglage daté dit quand il change ensuite", "[timeline]")
{
    Timeline<int> line;
    line.reset (3);
    CHECK (line.nextChangeAfter (longAgo) == farAhead);
    CHECK (line.nextChangeAfter (0) == farAhead);

    line.set (100, 4);
    line.set (200, 5);
    CHECK (line.nextChangeAfter (longAgo) == 100);
    CHECK (line.nextChangeAfter (99) == 100);
    CHECK (line.nextChangeAfter (100) == 200);
    CHECK (line.nextChangeAfter (199) == 200);
    CHECK (line.nextChangeAfter (200) == farAhead);
    CHECK (line.nextChangeAfter (farAhead) == farAhead);
}

//==============================================================================
namespace
{
/** Pushes one peak of 0.8 in the block that holds input time 4800, zeros
    everywhere else, and checks when it comes back out. */
void checkLatePeak (int blockSize)
{
    constexpr int delay = 9600;
    constexpr int tolerance = 192; // 4 ms at 48 kHz

    LatePeak late;
    late.prepare (48000.0, delay);

    std::int64_t spanStart = -1, spanEnd = -1;
    int heard = 0, missed = 0, early = 0;

    for (std::int64_t time = 0; time < 30000; time += blockSize)
    {
        const bool holdsThePeak = time <= 4800 && 4800 < time + blockSize;

        if (holdsThePeak)
        {
            spanStart = time;
            spanEnd = time + blockSize;
        }

        const float out = late.push (holdsThePeak ? 0.8f : 0.0f, time, blockSize);

        // What this call answers for: the input heard `delay` ago.
        const std::int64_t from = time - delay, to = time - delay + blockSize;
        const bool mustShow = spanStart >= 0 && from < spanEnd && spanStart < to;
        const bool mayShow = spanStart >= 0 && from < spanEnd + tolerance && spanStart - tolerance < to;

        if (out > 0.0f)
        {
            CHECK (juce::exactlyEqual (out, 0.8f));
            ++heard;
            early += mayShow ? 0 : 1;
        }
        else if (mustShow)
        {
            ++missed;
        }
    }

    CHECK (heard > 0);
    CHECK (missed == 0);
    CHECK (early == 0);

    // After a reset nothing of the past comes out.
    for (std::int64_t time = 0; time < 4800; time += blockSize)
        late.push (0.8f, time, blockSize);

    late.reset();
    float after = 0.0f;

    for (std::int64_t time = 0; time < 30000; time += blockSize)
        after = std::max (after, late.push (0.0f, time, blockSize));

    CHECK (juce::exactlyEqual (after, 0.0f));
}
} // namespace

TEST_CASE ("une crête d'entrée ressort quand le même son sort", "[timeline][latepeak]")
{
    for (const int blockSize : { 480, 1, 64, 4096 })
    {
        INFO ("blocs de " << blockSize);
        checkLatePeak (blockSize);
    }
}

TEST_CASE ("un bloc plus long que le retard montre sa propre crête", "[timeline][latepeak]")
{
    LatePeak late;
    late.prepare (48000.0, 9600);
    CHECK (juce::exactlyEqual (late.push (0.5f, 0, 9600), 0.0f));   // answers for [-9600, 0): nothing yet
    CHECK (juce::exactlyEqual (late.push (0.0f, 9600, 9600), 0.5f)); // answers for [0, 9600)
    CHECK (juce::exactlyEqual (late.push (0.7f, 19200, 20000), 0.7f)); // answers for [9600, 29600), its own start included
    CHECK (juce::exactlyEqual (late.push (0.0f, 39200, 480), 0.7f));  // answers for [29600, 30080)
    CHECK (juce::exactlyEqual (late.push (0.0f, 39680, 480), 0.7f));
}

TEST_CASE ("sans retard, la crête ressort tout de suite", "[timeline][latepeak]")
{
    LatePeak late;
    late.prepare (48000.0, 0);
    CHECK (juce::exactlyEqual (late.push (0.4f, 0, 64), 0.4f));
    CHECK (juce::exactlyEqual (late.push (0.0f, 64, 64), 0.0f));
}

//==============================================================================
TEST_CASE ("les décisions prises d'avance se lisent à leur instant", "[timeline][ahead]")
{
    Ahead ahead;
    ahead.prepare (100);
    CHECK (ahead.getNow() == -1);
    CHECK (juce::exactlyEqual (ahead.read (0), 0.0f));

    for (int i = 0; i < 500; ++i)
        ahead.advance();

    const std::int64_t now = ahead.getNow();
    CHECK (now == 499);

    // Nothing written yet.
    for (std::int64_t time = now - 150; time <= now + 50; ++time)
        CHECK (juce::exactlyEqual (ahead.read (time), 0.0f));

    // The larger value stays.
    ahead.raise (now - 99, 0.5f);
    ahead.raise (now - 99, 0.2f);
    ahead.raise (now, 0.3f);
    ahead.raise (now, 0.7f);
    CHECK (juce::exactlyEqual (ahead.read (now - 99), 0.5f));
    CHECK (juce::exactlyEqual (ahead.read (now), 0.7f));
    CHECK (juce::exactlyEqual (ahead.read (now - 98), 0.0f));

    // Too far back, or not heard yet: nothing happens.
    ahead.raise (now - 100, 0.9f);
    ahead.raise (now + 1, 0.9f);
    CHECK (juce::exactlyEqual (ahead.read (now - 100), 0.0f));
    CHECK (juce::exactlyEqual (ahead.read (now + 1), 0.0f));
    CHECK (juce::exactlyEqual (ahead.read (now - 99), 0.5f));
    CHECK (juce::exactlyEqual (ahead.read (now), 0.7f));

    // One sample on, the oldest decision is out of reach and its place is clean.
    ahead.advance();
    CHECK (juce::exactlyEqual (ahead.read (now - 99), 0.0f));
    CHECK (juce::exactlyEqual (ahead.read (now + 1), 0.0f));
    CHECK (juce::exactlyEqual (ahead.read (now), 0.7f));

    for (int i = 0; i < 99; ++i)
        ahead.advance();

    CHECK (juce::exactlyEqual (ahead.read (now), 0.0f));
    CHECK (juce::exactlyEqual (ahead.read (now + 100), 0.0f));

    // reset(): nothing left, and time starts again.
    ahead.raise (ahead.getNow(), 0.4f);
    ahead.reset();
    CHECK (ahead.getNow() == -1);
    ahead.advance();
    CHECK (ahead.getNow() == 0);

    for (std::int64_t time = -5; time <= 5; ++time)
        CHECK (juce::exactlyEqual (ahead.read (time), 0.0f));
}

TEST_CASE ("les premières décisions, avant que la mémoire soit pleine", "[timeline][ahead]")
{
    Ahead ahead;
    ahead.prepare (100);
    ahead.advance();
    ahead.advance();
    ahead.advance(); // now 2

    ahead.raise (0, 0.6f);
    ahead.raise (-1, 0.9f); // before the first sample: nothing
    CHECK (juce::exactlyEqual (ahead.read (0), 0.6f));
    CHECK (juce::exactlyEqual (ahead.read (-1), 0.0f));
    CHECK (juce::exactlyEqual (ahead.read (1), 0.0f));
}
