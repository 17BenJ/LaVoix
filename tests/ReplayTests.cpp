#include "scan/Replay.h"

#include "support/AllocationGuard.h"
#include "support/OrdersBench.h"
#include "support/ScanBench.h"
#include "support/Take.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

// Replaying: what a scan knows of a stretch of the song, told to the
// cleaners as orders for the sound that is still waiting in the plugin.

namespace
{
using testing::ToldOrders;

constexpr double sampleRate = 48000.0;
constexpr int cellLength = 480, stepLength = 96, popInterval = 48;

// A passage made by hand: three seconds from cell 100.
constexpr std::int64_t passageStart = 100 * cellLength, passageEnd = passageStart + 300 * cellLength;
constexpr std::int64_t popStart = passageStart + 24000;                                        // half a second in
constexpr std::int64_t firstClick = passageStart + 48000, secondClick = passageStart + 57600;  // 1 s and 1.2 s in
constexpr std::int64_t breathStart = passageStart + 1000 * stepLength;                         // 2 s in
constexpr std::int64_t firstMiddle = breathStart + stepLength / 2;
constexpr int breathSteps = 40;

/** One pop, two clicks, a breath of forty steps. */
scan::Passage handMade (std::int64_t firstCell = 100)
{
    scan::Passage made;
    made.firstCell = firstCell;
    made.cells.assign (300, scan::Cell { 100, 100 });
    made.stepSamples = stepLength;
    made.firstStepMiddle = stepLength / 2;
    made.popInterval = popInterval;
    made.voiceDb = -20.0f;
    made.roomDb = -70.0f;
    made.sibilantHz = 6500.0f;
    made.voiceKnown = true;

    // The pop: a strength every millisecond.
    scan::Pop pop;
    pop.start = 24000;
    pop.strengths = { 51, 102, 255, 204, 102 };
    made.pops.push_back (pop);

    // The first click: 20 samples, 80 % of them go, from Sensibilité 40 % on.
    scan::Click click;
    click.first = 48000;
    click.last = 48019;
    click.amount = 204;
    click.leastSensitivity = 100;
    click.underVoice = false;
    made.clicks.push_back (click);

    // The second: 10 samples under a note, from Sensibilité 20 % on.
    click.first = 57600;
    click.last = 57609;
    click.amount = 255;
    click.leastSensitivity = 50;
    click.underVoice = true;
    made.clicks.push_back (click);

    // The breath. Step i: 30 + i / 2 dB under the singing, 20 to 22 dB above
    // the room; no breath under Sensibilité 30 %, a faint one there, then
    // more of one at 40 % and at 50 % and above.
    scan::Breath breath;
    breath.firstStep = 1000;

    for (int i = 0; i < breathSteps; ++i)
    {
        breath.underVoice.push_back ((std::uint8_t) (60 + i));
        breath.aboveRoom.push_back ((std::uint8_t) (40 + 2 * (i % 3)));

        for (int s = 0; s < scan::numSensitivities; ++s)
            breath.weight[(size_t) s].push_back ((std::uint8_t) (s < 3 ? 0 : s == 3 ? 50 : s == 4 ? 100 + i : 200 + i));
    }

    made.breaths.push_back (breath);
    return made;
}

scan::Scan handMadeScan()
{
    return scan::Scan (sampleRate, { handMade() });
}

// Mouth noises at 50 %: both clicks. Breaths at 45 %: half-way between the
// weights kept for 40 % and for 50 % - 150 + i for step i.
constexpr scan::Sensitivities usual { 0.5f, 0.45f };

ToldOrders replayed (const scan::Scan& scanned, std::int64_t first, std::int64_t last,
                     const scan::Sensitivities& then = usual, std::int64_t offset = 0)
{
    ToldOrders told;
    scan::replay (scanned, first, last, offset, then, told);
    return told;
}

ToldOrders wholePassage (const scan::Scan& scanned, const scan::Sensitivities& then = usual, std::int64_t offset = 0)
{
    return replayed (scanned, passageStart, passageEnd - 1, then, offset);
}

void replayInPieces (const scan::Scan& scanned, std::int64_t first, std::int64_t last, std::int64_t piece,
                     const scan::Sensitivities& then, std::int64_t offset, ToldOrders& told)
{
    for (std::int64_t from = first; from <= last; from += piece)
        scan::replay (scanned, from, std::min (last, from + piece - 1), offset, then, told);
}

template <typename Order>
const Order* at (const std::vector<Order>& orders, std::int64_t time)
{
    const Order* found = nullptr;

    for (const auto& order : orders)
        if (order.time == time)
        {
            REQUIRE (found == nullptr); // a sample is told of once
            found = &order;
        }

    return found;
}

bool about (float value, double expected, double within = 1.0e-5)
{
    return std::abs ((double) value - expected) <= within;
}

/** The strength told for this sample; -1 when none was. */
float popStrengthAt (const ToldOrders& told, std::int64_t time)
{
    const auto* order = at (told.pops, time);
    return order != nullptr ? order->strength : -1.0f;
}

bool samePops (const std::vector<ToldOrders::Pop>& a, const std::vector<ToldOrders::Pop>& b)
{
    return a.size() == b.size()
        && std::equal (a.begin(), a.end(), b.begin(), [] (const ToldOrders::Pop& x, const ToldOrders::Pop& y)
           {
               return x.time == y.time && juce::exactlyEqual (x.strength, y.strength) && x.inFull == y.inFull;
           });
}

bool sameClicks (const std::vector<ToldOrders::Click>& a, const std::vector<ToldOrders::Click>& b)
{
    return a.size() == b.size()
        && std::equal (a.begin(), a.end(), b.begin(), [] (const ToldOrders::Click& x, const ToldOrders::Click& y)
           {
               return x.first == y.first && x.last == y.last && juce::exactlyEqual (x.amount, y.amount) && x.underVoice == y.underVoice;
           });
}

bool sameBreaths (const std::vector<ToldOrders::Breath>& a, const std::vector<ToldOrders::Breath>& b)
{
    return a.size() == b.size()
        && std::equal (a.begin(), a.end(), b.begin(), [] (const ToldOrders::Breath& x, const ToldOrders::Breath& y)
           {
               return x.time == y.time && juce::exactlyEqual (x.weight, y.weight)
                   && juce::exactlyEqual (x.underVoiceDb, y.underVoiceDb) && juce::exactlyEqual (x.aboveRoomDb, y.aboveRoomDb)
                   && x.inFull == y.inFull;
           });
}

/** How many samples the claims cover, and whether they follow one another without a gap. */
std::int64_t claimed (const ToldOrders& told, bool& inARow)
{
    std::int64_t samples = 0;
    inARow = true;

    for (size_t i = 0; i < told.claims.size(); ++i)
    {
        samples += told.claims[i].last - told.claims[i].first + 1;
        inARow = inARow && told.claims[i].last >= told.claims[i].first
              && (i == 0 || told.claims[i].first == told.claims[i - 1].last + 1);
    }

    return samples;
}
} // namespace

TEST_CASE ("l'étendue rejouée est prise, et rien au-delà", "[replay]")
{
    const auto scanned = handMadeScan();

    // A stretch in the middle of the pop.
    const std::int64_t first = popStart + 30, last = popStart + 130;
    const auto told = replayed (scanned, first, last);

    REQUIRE (told.claims.size() == 1);
    CHECK (told.claims[0].first == first);
    CHECK (told.claims[0].last == last);

    // Every sample of it that the pop covers, and no other.
    REQUIRE (told.pops.size() == 101);

    for (size_t i = 0; i < told.pops.size(); ++i)
        CHECK (told.pops[i].time == first + (std::int64_t) i);

    CHECK (told.clicks.empty());
    CHECK (told.breaths.empty());
    CHECK (told.hisses.empty());

    // The same for a breath: a stretch that ends inside it.
    const auto breath = replayed (scanned, breathStart - 1000, firstMiddle + 200);
    REQUIRE (breath.claims.size() == 1);
    CHECK (breath.claims[0].first == breathStart - 1000);
    CHECK (breath.claims[0].last == firstMiddle + 200);
    REQUIRE_FALSE (breath.breaths.empty());
    CHECK (breath.breaths.back().time == firstMiddle + 200);

    for (const auto& order : breath.breaths)
        CHECK ((order.time >= breathStart - 1000 && order.time <= firstMiddle + 200));

    // Where the scan knows of no noise, the stretch is claimed all the same:
    // the scan says that nothing is to be cleaned there.
    const auto nothing = replayed (scanned, passageStart + 100, passageStart + 579);
    REQUIRE (nothing.claims.size() == 1);
    CHECK (nothing.claims[0].first == passageStart + 100);
    CHECK (nothing.claims[0].last == passageStart + 579);
    CHECK (nothing.pops.empty());
    CHECK (nothing.clicks.empty());
    CHECK (nothing.breaths.empty());

    // One sample is a stretch.
    const auto one = replayed (scanned, popStart + 48, popStart + 48);
    REQUIRE (one.claims.size() == 1);
    CHECK (one.claims[0].first == popStart + 48);
    CHECK (one.claims[0].last == popStart + 48);
    REQUIRE (one.pops.size() == 1);
    CHECK (about (one.pops[0].strength, 102.0 / 255.0));
}

TEST_CASE ("hors du passage, rien n'est dit", "[replay]")
{
    const auto scanned = handMadeScan();

    SECTION ("à cheval sur le début du passage : limitée au passage")
    {
        const auto told = replayed (scanned, passageStart - 1000, passageStart + 99);
        REQUIRE (told.claims.size() == 1);
        CHECK (told.claims[0].first == passageStart);
        CHECK (told.claims[0].last == passageStart + 99);
    }

    SECTION ("qui finit hors de tout passage : aucun appel")
    {
        CHECK (replayed (scanned, 0, passageStart - 1).claims.empty());
        CHECK (replayed (scanned, passageEnd, passageEnd + 5000).claims.empty());
        CHECK (replayed (scanned, -5000, -1).claims.empty());

        // It starts in the passage and ends after it: the passage of its last sample is none.
        const auto told = replayed (scanned, popStart - 100, passageEnd);
        CHECK (told.claims.empty());
        CHECK (told.pops.empty());
        CHECK (told.clicks.empty());
        CHECK (told.breaths.empty());

        // The last sample of the passage is in it.
        CHECK (replayed (scanned, passageEnd - 10, passageEnd - 1).claims.size() == 1);
    }

    SECTION ("deux passages qui se suivent : celui du dernier échantillon")
    {
        // The same passage again, right after the first one.
        const scan::Scan two (sampleRate, { handMade(), handMade (400) });
        const std::int64_t secondStart = passageEnd;

        const auto told = replayed (two, popStart - 100, secondStart + 24000 + 96);
        REQUIRE (told.claims.size() == 1);
        CHECK (told.claims[0].first == secondStart);
        CHECK (told.claims[0].last == secondStart + 24000 + 96);

        // Its own pop, from its first strength; nothing of the first passage.
        REQUIRE (told.pops.size() == 97);
        CHECK (told.pops.front().time == secondStart + 24000);
        CHECK (told.clicks.empty());
        CHECK (told.breaths.empty());
    }

    SECTION ("un passage plus loin dans le morceau, un autre avant")
    {
        const scan::Scan two (sampleRate, { handMade(), handMade (1000) });

        // Between the two: nothing.
        CHECK (replayed (two, passageEnd + 100, passageEnd + 200).claims.empty());

        // In the second: its noises, at its place.
        const std::int64_t secondStart = 1000 * cellLength;
        const auto told = replayed (two, secondStart, secondStart + 300 * cellLength - 1);
        REQUIRE (told.claims.size() == 1);
        REQUIRE (told.clicks.size() == 2);
        CHECK (told.clicks[0].first == secondStart + 48000);
        REQUIRE (told.pops.size() == 193);
        CHECK (told.pops.front().time == secondStart + 24000);
    }
}

TEST_CASE ("le décalage entre morceau et temps d'entrée est respecté", "[replay]")
{
    const auto scanned = handMadeScan();
    const auto plain = wholePassage (scanned);
    REQUIRE (plain.claims.size() == 1);
    REQUIRE (plain.pops.size() == 193);
    REQUIRE (plain.clicks.size() == 2);
    REQUIRE_FALSE (plain.breaths.empty());

    for (const std::int64_t offset : { std::int64_t (123456), std::int64_t (-40000), std::int64_t (1) << 40 })
    {
        INFO ("décalage " << offset);
        const auto told = wholePassage (scanned, usual, offset);

        REQUIRE (told.claims.size() == 1);
        CHECK (told.claims[0].first == passageStart + offset);
        CHECK (told.claims[0].last == passageEnd - 1 + offset);

        // The same orders, that much later.
        auto moved = plain;

        for (auto& pop : moved.pops)
            pop.time += offset;

        for (auto& click : moved.clicks)
        {
            click.first += offset;
            click.last += offset;
        }

        for (auto& breath : moved.breaths)
            breath.time += offset;

        CHECK (samePops (told.pops, moved.pops));
        CHECK (sameClicks (told.clicks, moved.clicks));
        CHECK (sameBreaths (told.breaths, moved.breaths));
    }
}

TEST_CASE ("un pop : sa force en ligne droite entre deux forces mémorisées", "[replay]")
{
    const auto told = wholePassage (handMadeScan());

    // From its first strength to its last: four milliseconds and a sample.
    REQUIRE (told.pops.size() == 193);
    CHECK (told.pops.front().time == popStart);
    CHECK (told.pops.back().time == popStart + 4 * popInterval);
    CHECK (at (told.pops, popStart - 1) == nullptr);
    CHECK (at (told.pops, popStart + 4 * popInterval + 1) == nullptr);

    // On a strength kept: that strength.
    const std::uint8_t kept[] = { 51, 102, 255, 204, 102 };

    for (int k = 0; k < 5; ++k)
    {
        INFO ("force " << k);
        const auto* order = at (told.pops, popStart + k * popInterval);
        REQUIRE (order != nullptr);
        CHECK (about (order->strength, kept[k] / 255.0));
        CHECK_FALSE (order->inFull);
    }

    // Between two of them: in proportion.
    CHECK (about (popStrengthAt (told, popStart + 24), (51.0 + 102.0) / 2.0 / 255.0));
    CHECK (about (popStrengthAt (told, popStart + 12), (51.0 + 0.25 * 51.0) / 255.0));
    CHECK (about (popStrengthAt (told, popStart + 48 + 24), (102.0 + 255.0) / 2.0 / 255.0));
    CHECK (about (popStrengthAt (told, popStart + 96 + 36), (255.0 - 0.75 * 51.0) / 255.0));
    CHECK (about (popStrengthAt (told, popStart + 144 + 47), (204.0 - 102.0 * 47.0 / 48.0) / 255.0));

    // In the order of the song.
    for (size_t i = 1; i < told.pops.size(); ++i)
        CHECK (told.pops[i].time == told.pops[i - 1].time + 1);

    SECTION ("une force à 0 au milieu : rien n'est dit là où il n'y a rien")
    {
        auto made = handMade();
        made.pops[0].strengths = { 100, 0, 0, 200 };
        const auto gap = wholePassage (scan::Scan (sampleRate, { made }));

        CHECK (about (popStrengthAt (gap, popStart), 100.0 / 255.0));
        CHECK (about (popStrengthAt (gap, popStart + 24), 50.0 / 255.0));
        CHECK (at (gap.pops, popStart + 48) == nullptr);
        CHECK (at (gap.pops, popStart + 72) == nullptr);
        CHECK (at (gap.pops, popStart + 96) == nullptr);
        CHECK (about (popStrengthAt (gap, popStart + 120), 100.0 / 255.0));
        CHECK (about (popStrengthAt (gap, popStart + 144), 200.0 / 255.0));

        for (const auto& order : gap.pops)
            CHECK (order.strength > 0.0f);
    }

    SECTION ("une seule force : un seul échantillon")
    {
        auto made = handMade();
        made.pops[0].strengths = { 180 };
        const auto single = wholePassage (scan::Scan (sampleRate, { made }));
        REQUIRE (single.pops.size() == 1);
        CHECK (single.pops[0].time == popStart);
        CHECK (about (single.pops[0].strength, 180.0 / 255.0));
    }

    SECTION ("deux pops : chacun le sien")
    {
        auto made = handMade();
        auto later = made.pops[0];
        later.start += 4800;
        later.strengths = { 255, 255 };
        made.pops.push_back (later);

        const auto both = wholePassage (scan::Scan (sampleRate, { made }));
        REQUIRE (both.pops.size() == 193 + 49);
        CHECK (about (popStrengthAt (both, popStart + 4800 + 20), 1.0));
        CHECK (at (both.pops, popStart + 2400) == nullptr);

        // A stretch that holds the second one only.
        const auto second = replayed (scan::Scan (sampleRate, { made }), popStart + 1000, popStart + 6000);
        REQUIRE (second.pops.size() == 49);
        CHECK (second.pops.front().time == popStart + 4800);
    }
}

TEST_CASE ("un clic est dit une fois, là où il commence", "[replay]")
{
    const auto scanned = handMadeScan();

    // The whole passage: both, each with what the scan keeps of it.
    const auto told = wholePassage (scanned);
    REQUIRE (told.clicks.size() == 2);
    CHECK (told.clicks[0].first == firstClick);
    CHECK (told.clicks[0].last == firstClick + 19);
    CHECK (about (told.clicks[0].amount, 204.0 / 255.0));
    CHECK_FALSE (told.clicks[0].underVoice);
    CHECK (told.clicks[1].first == secondClick);
    CHECK (told.clicks[1].last == secondClick + 9);
    CHECK (about (told.clicks[1].amount, 1.0));
    CHECK (told.clicks[1].underVoice);

    // A stretch that ends in the middle of the first: it is told whole, at once...
    const auto before = replayed (scanned, firstClick - 100, firstClick + 5);
    REQUIRE (before.clicks.size() == 1);
    CHECK (before.clicks[0].first == firstClick);
    CHECK (before.clicks[0].last == firstClick + 19);

    // ...and not again by the stretch that follows.
    const auto after = replayed (scanned, firstClick + 6, firstClick + 400);
    CHECK (after.clicks.empty());
    REQUIRE (after.claims.size() == 1);

    // Its first sample is the last of the stretch, or the first: told.
    CHECK (replayed (scanned, firstClick - 50, firstClick).clicks.size() == 1);
    CHECK (replayed (scanned, firstClick, firstClick).clicks.size() == 1);
    CHECK (replayed (scanned, firstClick, firstClick + 50).clicks.size() == 1);
    CHECK (replayed (scanned, firstClick - 50, firstClick - 1).clicks.empty());
    CHECK (replayed (scanned, firstClick + 1, firstClick + 50).clicks.empty());

    // Cell by cell over the whole passage: twice in all.
    ToldOrders cells;
    replayInPieces (scanned, passageStart, passageEnd - 1, cellLength, usual, 0, cells);
    CHECK (sameClicks (cells.clicks, told.clicks));
}

TEST_CASE ("la Sensibilité d'alors décide des clics", "[replay]")
{
    const auto scanned = handMadeScan();

    const auto clicksAt = [&scanned] (float mouth)
    {
        return wholePassage (scanned, { mouth, 0.45f }).clicks;
    };

    // The first asks for 40 % (100 / 250), the second for 20 %.
    CHECK (clicksAt (1.0f).size() == 2);
    CHECK (clicksAt (0.4f).size() == 2);

    const auto justUnder = clicksAt (0.396f); // 99 / 250
    REQUIRE (justUnder.size() == 1);
    CHECK (justUnder[0].first == secondClick);

    CHECK (clicksAt (0.2f).size() == 1);
    CHECK (clicksAt (0.196f).empty());
    CHECK (clicksAt (0.004f).empty());

    // At 0: none, whatever they ask for and whatever was chosen.
    CHECK (clicksAt (0.0f).empty());

    auto easy = handMade();
    easy.clicks[0].leastSensitivity = 1;
    const scan::Scan easyScan (sampleRate, { easy });
    CHECK (wholePassage (easyScan, { 0.004f, 0.45f }).clicks.size() == 1);
    CHECK (wholePassage (easyScan, { 0.0f, 0.45f }).clicks.empty());

    const auto removed = scanned.withChoice (scan::Kind::click, firstClick, scan::Choice::removed);
    REQUIRE (removed.hasChoices());
    CHECK (wholePassage (removed, { 0.0f, 0.45f }).clicks.empty());

    // The rest is told all the same: the stretch is the scan's.
    const auto atZero = wholePassage (scanned, { 0.0f, 0.45f });
    CHECK (atZero.claims.size() == 1);
    CHECK (atZero.pops.size() == 193);
    CHECK_FALSE (atZero.breaths.empty());

    // A Sensibilité that does not hold together counts for 0.
    CHECK (clicksAt (std::numeric_limits<float>::quiet_NaN()).empty());
    CHECK (clicksAt (-1.0f).empty());
    CHECK (clicksAt (7.0f).size() == 2);
}

TEST_CASE ("une respiration : poids et niveaux en ligne droite dans le temps du morceau", "[replay]")
{
    const auto told = wholePassage (handMadeScan());

    const auto breathAt = [&told] (std::int64_t time)
    {
        const auto* order = at (told.breaths, time);
        REQUIRE (order != nullptr);
        return *order;
    };

    const auto middleOf = [] (int step) { return firstMiddle + (std::int64_t) step * stepLength; };

    SECTION ("au milieu d'un pas : ses valeurs")
    {
        for (const int step : { 0, 5, 17, 39 })
        {
            INFO ("pas " << step);
            const auto order = breathAt (middleOf (step));
            CHECK (about (order.weight, (150.0 + step) / 255.0));
            CHECK (about (order.underVoiceDb, -(60.0 + step) * 0.5, 1.0e-4)); // under the singing: negative
            CHECK (about (order.aboveRoomDb, (40.0 + 2.0 * (step % 3)) * 0.5, 1.0e-4));
            CHECK_FALSE (order.inFull);
        }
    }

    SECTION ("entre deux pas : en proportion")
    {
        // Half-way between steps 5 and 6: 22 dB and 20 dB above the room.
        const auto half = breathAt (middleOf (5) + 48);
        CHECK (about (half.weight, 155.5 / 255.0));
        CHECK (about (half.underVoiceDb, -65.5 * 0.5, 1.0e-4));
        CHECK (about (half.aboveRoomDb, 21.0, 1.0e-4));

        const auto quarter = breathAt (middleOf (5) + 24);
        CHECK (about (quarter.weight, 155.25 / 255.0));
        CHECK (about (quarter.underVoiceDb, -65.25 * 0.5, 1.0e-4));
        CHECK (about (quarter.aboveRoomDb, 21.5, 1.0e-4));

        const auto nearlyNext = breathAt (middleOf (6) - 1);
        CHECK (about (nearlyNext.weight, (155.0 + 95.0 / 96.0) / 255.0));
        CHECK (about (nearlyNext.aboveRoomDb, 22.0 - 2.0 * 95.0 / 96.0, 1.0e-4));
    }

    SECTION ("le poids vient de 0 un pas avant le premier, et y retourne un pas après le dernier")
    {
        // Before: the levels are those of the first step.
        const auto rising = breathAt (middleOf (0) - 48);
        CHECK (about (rising.weight, 0.5 * 150.0 / 255.0));
        CHECK (about (rising.underVoiceDb, -30.0, 1.0e-4));
        CHECK (about (rising.aboveRoomDb, 20.0, 1.0e-4));

        CHECK (about (breathAt (middleOf (0) - 95).weight, 150.0 / 255.0 / 96.0));
        CHECK (at (told.breaths, middleOf (0) - 96) == nullptr);
        CHECK (at (told.breaths, middleOf (0) - 97) == nullptr);

        // After: those of the last.
        const auto falling = breathAt (middleOf (39) + 48);
        CHECK (about (falling.weight, 0.5 * 189.0 / 255.0));
        CHECK (about (falling.underVoiceDb, -99.0 * 0.5, 1.0e-4));
        CHECK (about (falling.aboveRoomDb, 20.0, 1.0e-4));

        CHECK (about (breathAt (middleOf (39) + 95).weight, 189.0 / 255.0 / 96.0));
        CHECK (at (told.breaths, middleOf (39) + 96) == nullptr);

        // Every sample in between, once, in the order of the song.
        REQUIRE (told.breaths.size() == (size_t) (39 * stepLength + 2 * 95 + 1));
        CHECK (told.breaths.front().time == middleOf (0) - 95);

        for (size_t i = 1; i < told.breaths.size(); ++i)
            CHECK (told.breaths[i].time == told.breaths[i - 1].time + 1);

        for (const auto& order : told.breaths)
        {
            CHECK (order.weight > 0.0f);
            CHECK (order.weight <= 1.0f);
            CHECK (order.underVoiceDb < 0.0f);
            CHECK (order.aboveRoomDb > 0.0f);
        }
    }
}

TEST_CASE ("le poids d'une respiration est celui de la Sensibilité d'alors", "[replay]")
{
    const auto scanned = handMadeScan();
    const std::int64_t middle = firstMiddle + 10 * stepLength; // step 10

    const auto weightAt = [&] (float breath)
    {
        const auto told = wholePassage (scanned, { 0.5f, breath });
        const auto* order = at (told.breaths, middle);
        return order != nullptr ? order->weight : 0.0f;
    };

    // Kept for 30 %: 50; for 40 %: 110; for 50 % and above: 210.
    CHECK (about (weightAt (0.3f), 50.0 / 255.0));
    CHECK (about (weightAt (0.4f), 110.0 / 255.0));
    CHECK (about (weightAt (0.5f), 210.0 / 255.0));
    CHECK (about (weightAt (1.0f), 210.0 / 255.0));

    // Between two of the eleven: in between.
    CHECK (about (weightAt (0.45f), 160.0 / 255.0));
    CHECK (about (weightAt (0.35f), 80.0 / 255.0));
    CHECK (about (weightAt (0.25f), 25.0 / 255.0));
    CHECK (about (weightAt (0.475f), 185.0 / 255.0, 1.0e-4));

    // Where the Sensibilité finds no breath, nothing is told of it...
    CHECK (wholePassage (scanned, { 0.5f, 0.2f }).breaths.empty());
    CHECK (wholePassage (scanned, { 0.5f, 0.0f }).breaths.empty());
    CHECK (wholePassage (scanned, { 0.5f, std::numeric_limits<float>::quiet_NaN() }).breaths.empty());

    // ...but the stretch is the scan's all the same, and the rest is told.
    const auto none = wholePassage (scanned, { 0.5f, 0.0f });
    CHECK (none.claims.size() == 1);
    CHECK (none.pops.size() == 193);
    CHECK (none.clicks.size() == 2);
}

TEST_CASE ("gardé à la main : aucun ordre ; retiré à la main : en entier", "[replay]")
{
    const auto scanned = handMadeScan();
    const auto automatic = wholePassage (scanned);
    REQUIRE (automatic.pops.size() == 193);
    REQUIRE (automatic.clicks.size() == 2);
    REQUIRE (automatic.breaths.size() == 3935);

    SECTION ("un pop")
    {
        const auto kept = wholePassage (scanned.withChoice (scan::Kind::pop, popStart, scan::Choice::kept));
        CHECK (kept.pops.empty());
        CHECK (kept.claims.size() == 1); // the stretch is the scan's: nobody else cuts it either
        CHECK (sameClicks (kept.clicks, automatic.clicks));
        CHECK (sameBreaths (kept.breaths, automatic.breaths));

        // Removed: the same strengths, in full.
        const auto removed = wholePassage (scanned.withChoice (scan::Kind::pop, popStart, scan::Choice::removed));
        REQUIRE (removed.pops.size() == 193);

        for (size_t i = 0; i < removed.pops.size(); ++i)
        {
            CHECK (removed.pops[i].time == automatic.pops[i].time);
            CHECK (juce::exactlyEqual (removed.pops[i].strength, automatic.pops[i].strength));
            CHECK (removed.pops[i].inFull);
        }

        for (const auto& order : automatic.pops)
            CHECK_FALSE (order.inFull);
    }

    SECTION ("un clic")
    {
        // Kept: not told, even at the highest Sensibilité. The other one is.
        const auto kept = wholePassage (scanned.withChoice (scan::Kind::click, firstClick, scan::Choice::kept), { 1.0f, 0.45f });
        REQUIRE (kept.clicks.size() == 1);
        CHECK (kept.clicks[0].first == secondClick);

        // Removed: told where the Sensibilité alone would leave it.
        const auto removed = wholePassage (scanned.withChoice (scan::Kind::click, firstClick, scan::Choice::removed), { 0.1f, 0.45f });
        REQUIRE (removed.clicks.size() == 1);
        CHECK (removed.clicks[0].first == firstClick);
        CHECK (removed.clicks[0].last == firstClick + 19);
        CHECK (about (removed.clicks[0].amount, 204.0 / 255.0)); // what brings it down to what is around it, no more
        CHECK_FALSE (removed.clicks[0].underVoice);

        CHECK (wholePassage (scanned, { 0.1f, 0.45f }).clicks.empty());
    }

    SECTION ("une respiration")
    {
        const auto kept = wholePassage (scanned.withChoice (scan::Kind::breath, breathStart, scan::Choice::kept), { 0.5f, 1.0f });
        CHECK (kept.breaths.empty());
        CHECK (kept.pops.size() == 193);

        // Removed: the largest of its eleven weights, in full - even where
        // the Sensibilité of then finds no breath at all.
        for (const float breath : { 0.0f, 0.2f, 0.45f, 1.0f })
        {
            INFO ("Sensibilité " << breath);
            const auto removed = wholePassage (scanned.withChoice (scan::Kind::breath, breathStart, scan::Choice::removed), { 0.5f, breath });
            REQUIRE (removed.breaths.size() == 3935);

            const auto* middle = at (removed.breaths, firstMiddle + 10 * stepLength);
            REQUIRE (middle != nullptr);
            CHECK (about (middle->weight, 210.0 / 255.0));
            CHECK (about (middle->underVoiceDb, -35.0, 1.0e-4));
            CHECK (about (middle->aboveRoomDb, 21.0, 1.0e-4));

            const auto* between = at (removed.breaths, firstMiddle + 10 * stepLength + 48);
            REQUIRE (between != nullptr);
            CHECK (about (between->weight, 210.5 / 255.0));

            for (const auto& order : removed.breaths)
                CHECK (order.inFull);
        }

        for (const auto& order : automatic.breaths)
            CHECK_FALSE (order.inFull);
    }

    SECTION ("le plus grand des onze poids, où qu'il soit")
    {
        // A step that the middle Sensibilités take more than the highest.
        auto made = handMade();
        made.breaths[0].weight[5][10] = 250;
        made.breaths[0].weight[10][10] = 20;
        const auto removed = wholePassage (scan::Scan (sampleRate, { made })
                                               .withChoice (scan::Kind::breath, breathStart, scan::Choice::removed));
        const auto* middle = at (removed.breaths, firstMiddle + 10 * stepLength);
        REQUIRE (middle != nullptr);
        CHECK (about (middle->weight, 250.0 / 255.0));
    }
}

TEST_CASE ("rejouer d'une traite ou par morceaux donne les mêmes ordres", "[replay]")
{
    const auto check = [] (const scan::Scan& scanned, std::int64_t first, std::int64_t last, const scan::Sensitivities& then)
    {
        ToldOrders once;
        scan::replay (scanned, first, last, 777, then, once);
        REQUIRE (once.claims.size() == 1);

        for (const std::int64_t piece : { (std::int64_t) scanned.getCellSamples(), std::int64_t (7), std::int64_t (1000), std::int64_t (1) })
        {
            INFO ("par morceaux de " << piece);
            ToldOrders pieces;
            replayInPieces (scanned, first, last, piece, then, 777, pieces);

            CHECK (samePops (pieces.pops, once.pops));
            CHECK (sameClicks (pieces.clicks, once.clicks));
            CHECK (sameBreaths (pieces.breaths, once.breaths));

            // The stretch is claimed whole, piece after piece.
            bool inARow = false;
            CHECK (claimed (pieces, inARow) == last - first + 1);
            CHECK (inARow);
            CHECK (pieces.claims.front().first == first + 777);
            CHECK (pieces.claims.back().last == last + 777);
        }

        return once;
    };

    SECTION ("le passage fait main, avec des choix")
    {
        const auto scanned = handMadeScan().withChoice (scan::Kind::breath, breathStart, scan::Choice::removed)
                                           .withChoice (scan::Kind::pop, popStart, scan::Choice::removed)
                                           .withChoice (scan::Kind::click, secondClick, scan::Choice::kept);
        const auto once = check (scanned, passageStart, passageEnd - 1, usual);
        CHECK (once.pops.size() == 193);
        CHECK (once.clicks.size() == 1);
        CHECK (once.breaths.size() == 3935);

        // From the middle of a noise to the middle of another.
        check (scanned, popStart + 77, firstMiddle + 1234, usual);
    }

    SECTION ("la prise du banc, scannée")
    {
        const auto take = testing::makeTake();
        const auto bench = testing::scanSong (take.sound, { { 0, take.sound.getNumSamples() } });
        REQUIRE (bench.scan.getPassages().size() == 1);

        const auto once = check (bench.scan, bench.scan.getStart(), bench.scan.getEnd() - 1, { 0.5f, 0.5f });

        // The take has all three kinds of noise, and the scan tells them.
        CHECK (once.pops.size() > 200);
        CHECK (once.clicks.size() >= 1);
        CHECK (once.breaths.size() > 5000); // a breath of 0.4 s
    }
}

TEST_CASE ("rejouer : aucune allocation", "[replay]")
{
    const auto scanned = handMadeScan().withChoice (scan::Kind::breath, breathStart, scan::Choice::removed)
                                       .withChoice (scan::Kind::click, firstClick, scan::Choice::removed);
    ToldOrders told;
    long allocations = 0;

    {
        const AllocationGuard guard;
        scan::replay (scanned, passageStart, passageEnd - 1, 0, usual, told);
        replayInPieces (scanned, passageStart, passageEnd - 1, cellLength, { 0.3f, 0.3f }, 1000, told);
        scan::replay (scanned, 0, 100, 0, usual, told);
        scan::replay (scan::Scan(), 0, 100, 0, usual, told);
        allocations = guard.getCount();
    }

    CHECK (allocations == 0);
    CHECK (told.pops.size() == 2 * 193);
    CHECK (told.clicks.size() == 2 + 2);
}

TEST_CASE ("un scan vide ou une étendue à l'envers : rien", "[replay]")
{
    const auto scanned = handMadeScan();
    const auto nothingTold = [] (const ToldOrders& told)
    {
        return told.claims.empty() && told.pops.empty() && told.clicks.empty() && told.breaths.empty() && told.hisses.empty();
    };

    // A stretch the right way round is told...
    REQUIRE_FALSE (nothingTold (replayed (scanned, popStart, popStart + 100)));

    // ...the same one backwards is not.
    CHECK (nothingTold (replayed (scanned, popStart + 100, popStart)));
    CHECK (nothingTold (replayed (scanned, popStart + 1, popStart)));
    CHECK (nothingTold (replayed (scanned, passageEnd + 100, popStart)));

    // Nothing scanned: nothing to tell.
    CHECK (nothingTold (replayed (scan::Scan(), 0, 1000)));
    CHECK (nothingTold (replayed (scan::Scan(), popStart, popStart + 100)));
    CHECK (nothingTold (replayed (scan::Scan (sampleRate, {}), popStart, popStart + 100)));

    // The ends of what a position can be.
    const auto lowest = std::numeric_limits<std::int64_t>::min(), highest = std::numeric_limits<std::int64_t>::max();
    CHECK (nothingTold (replayed (scanned, lowest, lowest + 10)));
    CHECK (nothingTold (replayed (scanned, highest - 10, highest)));
    CHECK (nothingTold (replayed (scanned, lowest, highest)));

    // From the lowest position to a sample of the passage: the passage up to there.
    const auto fromFar = replayed (scanned, lowest, popStart + 10);
    REQUIRE (fromFar.claims.size() == 1);
    CHECK (fromFar.claims[0].first == passageStart);
    CHECK (fromFar.claims[0].last == popStart + 10);
    CHECK (fromFar.pops.size() == 11);
}
