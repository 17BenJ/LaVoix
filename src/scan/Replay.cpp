#include "Replay.h"

#include <algorithm>

namespace scan
{
namespace
{
/** The cell a sample of the song lies in, before the song starts too. */
std::int64_t cellOf (std::int64_t sample, std::int64_t cellLength) noexcept
{
    const std::int64_t cell = sample / cellLength;
    return sample % cellLength < 0 ? cell - 1 : cell;
}

// Below, `from` and `to` are the first and the last sample to tell of,
// counted from the start of the passage; a sample came in at its place plus
// `shift`.

//==============================================================================
/** Each sample of a pop: its strength, in a straight line between the two
    kept around it. */
void tellPops (const Passage& passage, std::int64_t from, std::int64_t to, std::int64_t shift, CleanerOrders& orders) noexcept
{
    const std::int64_t interval = passage.popInterval;

    if (interval <= 0)
        return;

    // A pop is told from its first strength to its last.
    const auto lastOf = [interval] (const Pop& pop)
    {
        return pop.start + ((std::int64_t) pop.strengths.size() - 1) * interval;
    };

    // The first one that has not ended before the stretch.
    auto pop = std::lower_bound (passage.pops.begin(), passage.pops.end(), from,
                                 [&lastOf] (const Pop& one, std::int64_t sample) { return lastOf (one) < sample; });

    for (; pop != passage.pops.end() && pop->start <= to; ++pop)
    {
        const Choice choice = choiceAt (passage.popChoices, (size_t) (pop - passage.pops.begin()));
        const auto count = (std::int64_t) pop->strengths.size();

        if (choice == Choice::kept || count == 0)
            continue;

        const bool inFull = choice == Choice::removed;
        const std::int64_t begin = juce::jmax (from, (std::int64_t) pop->start), end = juce::jmin (to, lastOf (*pop));

        for (std::int64_t at = begin; at <= end; ++at)
        {
            const std::int64_t past = at - pop->start;
            const std::int64_t rank = past / interval;
            const float here = (float) pop->strengths[(size_t) rank];
            const float next = rank + 1 < count ? (float) pop->strengths[(size_t) (rank + 1)] : here;
            const float strength = (here + (next - here) * (float) (past - rank * interval) / (float) interval) / 255.0f;

            if (strength > 0.0f)
                orders.pop (at + shift, strength, inFull);
        }
    }
}

//==============================================================================
/** Each mouth noise that starts in the stretch, whole. */
void tellClicks (const Passage& passage, std::int64_t from, std::int64_t to, std::int64_t shift, float sensitivity,
                 CleanerOrders& orders) noexcept
{
    // At 0 the mouth cleaner takes nothing at all: no choice changes that.
    if (! (sensitivity > 0.0f))
        return;

    auto click = std::lower_bound (passage.clicks.begin(), passage.clicks.end(), from,
                                   [] (const Click& one, std::int64_t sample) { return one.first < sample; });

    for (; click != passage.clicks.end() && click->first <= to; ++click)
    {
        const Choice choice = choiceAt (passage.clickChoices, (size_t) (click - passage.clicks.begin()));

        // The amount is the scan's, removed by hand or not: it brings the
        // spike down to the level of what is around it already.
        if (choice == Choice::removed || (choice == Choice::automatic && isClickTaken (click->leastSensitivity, sensitivity)))
            orders.click (click->first + shift, click->last + shift, (float) click->amount / 255.0f, click->underVoice);
    }
}

//==============================================================================
/** How much of a breath a step is: for the Sensibilité of then, or - for a
    breath removed by hand - the most any Sensibilité makes of it. */
float weightOf (const Breath& breath, size_t step, const SensitivityPlace& place, bool inFull) noexcept
{
    const auto weightAt = [&breath, step] (int sensitivity)
    {
        const auto& weights = breath.weight[(size_t) sensitivity];
        return step < weights.size() ? weights[step] : (std::uint8_t) 0;
    };

    if (inFull)
    {
        std::uint8_t most = 0;

        for (int s = 0; s < numSensitivities; ++s)
            most = juce::jmax (most, weightAt (s));

        return (float) most / 255.0f;
    }

    const float lower = (float) weightAt (place.below);
    const float upper = (float) weightAt (juce::jmin (numSensitivities - 1, place.below + 1));
    return (lower + (upper - lower) * place.towardsNext) / 255.0f;
}

float levelOf (const std::vector<std::uint8_t>& halfDecibels, size_t step) noexcept
{
    return step < halfDecibels.size() ? (float) halfDecibels[step] * breathDbStep : 0.0f;
}

/** Each sample of a breath: its weight and its two levels, in a straight
    line between the middles of the two steps around it. The weight comes
    from 0 one step before the middle of the first step, and is back to 0
    one step after the middle of the last; there the levels are those of
    the step at hand. */
void tellBreaths (const Passage& passage, std::int64_t from, std::int64_t to, std::int64_t shift, float sensitivity,
                  CleanerOrders& orders) noexcept
{
    const std::int64_t step = passage.stepSamples;

    if (step <= 0)
        return;

    const auto place = placeOf (sensitivity);

    // Where the weight of a breath leaves 0, and where it is back to it.
    const auto riseOf = [&passage, step] (const Breath& breath)
    {
        return passage.firstStepMiddle + (breath.firstStep - 1) * step;
    };

    const auto fallOf = [&riseOf, step] (const Breath& breath)
    {
        return riseOf (breath) + ((std::int64_t) breath.underVoice.size() + 1) * step;
    };

    // The first one that is not back to 0 before the stretch.
    auto breath = std::lower_bound (passage.breaths.begin(), passage.breaths.end(), from,
                                    [&fallOf] (const Breath& one, std::int64_t sample) { return fallOf (one) <= sample; });

    for (; breath != passage.breaths.end() && riseOf (*breath) < to; ++breath)
    {
        const Choice choice = choiceAt (passage.breathChoices, (size_t) (breath - passage.breaths.begin()));
        const auto steps = (std::int64_t) breath->underVoice.size();

        if (choice == Choice::kept || steps == 0)
            continue;

        const bool inFull = choice == Choice::removed;
        const std::int64_t rise = riseOf (*breath);
        const std::int64_t begin = juce::jmax (from, rise + 1), end = juce::jmin (to, fallOf (*breath) - 1);

        // The stretch between two middles a sample lies in: number `between`
        // runs from the middle of step `between - 1` - or from where the
        // weight leaves 0 - to the middle of step `between` - or to where it
        // is back to 0.
        std::int64_t between = -1;
        float weightHere = 0.0f, weightNext = 0.0f, underHere = 0.0f, underNext = 0.0f, aboveHere = 0.0f, aboveNext = 0.0f;

        for (std::int64_t at = begin; at <= end; ++at)
        {
            const std::int64_t past = at - rise;
            const std::int64_t rank = past / step;

            if (rank != between)
            {
                between = rank;
                const auto before = (size_t) juce::jmax (std::int64_t (0), rank - 1);
                const auto after = (size_t) juce::jmin (steps - 1, rank);

                weightHere = rank >= 1 ? weightOf (*breath, before, place, inFull) : 0.0f;
                weightNext = rank < steps ? weightOf (*breath, after, place, inFull) : 0.0f;
                underHere = levelOf (breath->underVoice, before);
                underNext = levelOf (breath->underVoice, after);
                aboveHere = levelOf (breath->aboveRoom, before);
                aboveNext = levelOf (breath->aboveRoom, after);
            }

            const float along = (float) (past - rank * step) / (float) step;
            const float weight = weightHere + (weightNext - weightHere) * along;

            // The scan keeps how far under the singing a step is; the
            // cleaner is told where it stands next to it: below.
            if (weight > 0.0f)
                orders.breath (at + shift, weight, -(underHere + (underNext - underHere) * along),
                               aboveHere + (aboveNext - aboveHere) * along, inFull);
        }
    }
}
} // namespace

//==============================================================================
void replay (const Scan& scan, std::int64_t first, std::int64_t last, std::int64_t offset,
             const Sensitivities& then, CleanerOrders& orders) noexcept
{
    const std::int64_t cellLength = scan.getCellSamples();

    if (cellLength <= 0 || first > last)
        return;

    const auto* passage = scan.passageAt (cellOf (last, cellLength));

    if (passage == nullptr)
        return;

    // No further back than the start of that passage.
    const std::int64_t start = passage->firstCell * cellLength;
    const std::int64_t from = juce::jmax (first, start) - start, to = last - start;
    const std::int64_t shift = start + offset;

    orders.claim (from + shift, to + shift);

    tellPops (*passage, from, to, shift, orders);
    tellClicks (*passage, from, to, shift, then.mouth, orders);
    tellBreaths (*passage, from, to, shift, then.breath, orders);
}
} // namespace scan
