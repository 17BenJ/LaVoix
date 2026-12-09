#include "Recognizer.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace scan
{
namespace
{
// The search for the take elsewhere. A cell of the scan says something
// about where the take is only where the sound moves: its level against
// the cell before it. What comes in is tried against each such cell, at
// each shift; it passes when its own level moved as much and its tilt is
// the same. A clip is moved by any number of samples: the take is seldom a
// whole number of sub-cells away, and must pass all the same.
//
// The counts fade: what was heard eight seconds ago weighs a third of what
// is heard now. A take that moves again is found again, and a loop too
// short to tell in one pass tells in a few.
constexpr int movedSteps = 8;          // 3.2 dB from a cell to the next: the sound moves
constexpr int sameMoveSteps = 4;       // 1.6 dB
constexpr int evaluateEvery = 1000;    // sub-cells: a second
constexpr float kept = 0.875f;         // of the counts, from a second to the next
constexpr float enoughTrials = 24.0f;
constexpr float passesOf = 2.0f, trialsOf = 3.0f; // a place holds when two trials in three pass
constexpr int aloneWithin = 2;         // every place that holds must lie this close to the best, in sub-cells

std::int64_t floorDivide (std::int64_t value, std::int64_t by) noexcept
{
    return value >= 0 ? value / by : -((-value + by - 1) / by);
}

std::int64_t ceilDivide (std::int64_t value, std::int64_t by) noexcept
{
    return -floorDivide (-value, by);
}

int stepsIn (float decibels, float stepDb) noexcept
{
    return (int) std::floor (decibels / stepDb + 1.0e-3f);
}
} // namespace

void Recognizer::prepare (double newSampleRate)
{
    sampleRate = newSampleRate;
    subSamples = subCellSamples (newSampleRate);
    forget();
}

void Recognizer::startReading() noexcept
{
    firstCell = lastCell = -1;
    lastDisagreement = -1;
    states.fill (State::unknown);
    gapCount = gapNext = 0;
}

void Recognizer::reset() noexcept
{
    startReading();

    // No move is measured across the jump.
    for (auto& one : sliding)
        one = {};
}

void Recognizer::forget() noexcept
{
    reset();
    trials.fill (0.0f);
    successes.fill (0.0f);
    sinceEvaluation = 0;
    shiftKnown = false;
    shift = 0;
}

Recognizer::Judged Recognizer::push (const Fingerprinter& heard, std::int64_t subCell, const Scan& scan) noexcept
{
    if (scan.isEmpty() || ! (std::abs (scan.getSampleRate() - sampleRate) < 1.0e-6))
        return {};

    if (! heard.hasCellEndingAt (subCell))
        return {};

    const Cell now = heard.cellEndingAt (subCell);
    search (subCell, now, scan);
    sliding[(size_t) (subCell & (memory - 1))] = { subCell, now };

    if (subCell % subCellsPerCell != subCellsPerCell - 1)
        return {};

    const std::int64_t rank = subCell / subCellsPerCell;

    // Cells come one after the other; anything else is a reading of its own.
    if (lastCell >= 0 && rank != lastCell + 1)
        startReading();

    if (firstCell < 0)
        firstCell = rank;

    const State state = compare (now, rank, scan);
    states[(size_t) (rank & (memory - 1))] = state;
    lastCell = rank;

    if (state == State::disagrees)
        lastDisagreement = rank;

    // The cell that now has its nine followers.
    const std::int64_t judged = rank - (lookAheadCells - 1);

    if (judged < firstCell)
        return {};

    const State then = states[(size_t) (judged & (memory - 1))];

    if (then == State::outside)
        return { Verdict::outside, judged };

    // No disagreement from a second before it to the last of its followers:
    // the latest one, if any, is older than that.
    const bool trusted = lastDisagreement < 0 || lastDisagreement < judged - distrustCells;
    return { then == State::agrees && trusted ? Verdict::recognised : Verdict::changed, judged };
}

int Recognizer::finish (Judged* into) noexcept
{
    if (lastCell < 0)
        return 0;

    int count = 0;

    // Those that push() has not judged yet: the last nine, or fewer when
    // the reading was shorter than that.
    for (auto judged = std::max (firstCell, lastCell - (lookAheadCells - 2)); judged <= lastCell; ++judged)
    {
        const State then = states[(size_t) (judged & (memory - 1))];
        const bool trusted = lastDisagreement < 0 || lastDisagreement < judged - distrustCells;

        into[count].cell = judged;
        into[count].verdict = then == State::outside ? Verdict::outside
                            : then == State::agrees && trusted ? Verdict::recognised
                            : Verdict::changed;
        ++count;
    }

    // Said once.
    firstCell = lastCell + 1;
    return count;
}

Recognizer::State Recognizer::compare (Cell heard, std::int64_t rank, const Scan& scan) noexcept
{
    Cell scanned;

    if (! scan.cellAt (rank, scanned))
        return State::outside;

    if (scanned.level == 0)
        return heard.level == 0 || levelDbOf (heard) < quietDb ? State::agrees : State::disagrees;

    if (heard.level == 0)
        return State::disagrees;

    if (std::abs ((int) heard.tilt - (int) scanned.tilt) > stepsIn (tiltToleranceDb, tiltStepDb))
        return State::disagrees;

    // The gain: within bounds, and the one this reading has shown so far.
    const int gap = (int) heard.level - (int) scanned.level;

    if (std::abs (gap) > stepsIn (largestGainDb, levelStepDb))
        return State::disagrees;

    if (gapCount > 0)
    {
        int sum = 0;

        for (int i = 0; i < gapCount; ++i)
            sum += gaps[(size_t) i];

        if (std::abs ((float) gap - (float) sum / (float) gapCount) * levelStepDb > levelToleranceDb)
            return State::disagrees;
    }

    gaps[(size_t) gapNext] = gap;
    gapNext = (gapNext + 1) % gapsKept;
    gapCount = std::min (gapCount + 1, gapsKept);
    return State::agrees;
}

/** Tries the cell that ends on `subCell` against every cell of the scan
    that ends within half a second of it, where the scan's sound moves. */
void Recognizer::search (std::int64_t subCell, Cell now, const Scan& scan) noexcept
{
    if (++sinceEvaluation >= evaluateEvery)
    {
        evaluate();
        sinceEvaluation = 0;
    }

    const auto& before = sliding[(size_t) ((subCell - subCellsPerCell) & (memory - 1))];

    if (before.subCell != subCell - subCellsPerCell || now.level == 0 || before.cell.level == 0)
        return;

    const int moved = (int) now.level - (int) before.cell.level;
    const int sameTilt = stepsIn (tiltToleranceDb, tiltStepDb);

    // The scan's cell of rank r ends on sub-cell 10 r + 9: it is what came
    // in `subCell - 10 r - 9` sub-cells ago, if the take is that much late.
    const std::int64_t reach = subCell - (subCellsPerCell - 1);
    const std::int64_t lowest = std::max (std::int64_t (1), ceilDivide (reach - largestShiftSubCells, subCellsPerCell));
    const std::int64_t highest = floorDivide (reach + largestShiftSubCells, subCellsPerCell);

    const auto& passages = scan.getPassages();

    // The first passage that ends after `lowest`.
    auto passage = std::partition_point (passages.begin(), passages.end(), [lowest] (const Passage& one)
    {
        return one.firstCell + (std::int64_t) one.cells.size() <= lowest;
    });

    for (; passage != passages.end() && passage->firstCell < highest; ++passage)
    {
        const std::int64_t first = passage->firstCell;
        const std::int64_t from = std::max (lowest, first + 1);
        const std::int64_t to = std::min (highest, first + (std::int64_t) passage->cells.size() - 1);
        const Cell* cells = passage->cells.data();

        for (std::int64_t rank = from; rank <= to; ++rank)
        {
            const Cell here = cells[rank - first], previous = cells[rank - first - 1];

            if (here.level == 0 || previous.level == 0)
                continue;

            const int scanMoved = (int) here.level - (int) previous.level;

            if (std::abs (scanMoved) < movedSteps)
                continue;

            const auto index = (size_t) (reach - rank * subCellsPerCell + largestShiftSubCells);
            trials[index] += 1.0f;

            if (std::abs (moved - scanMoved) <= sameMoveSteps && std::abs ((int) now.tilt - (int) here.tilt) <= sameTilt)
                successes[index] += 1.0f;
        }
    }
}

/** Once a second: is there one place, and only one, where the take passes
    most of the time? */
void Recognizer::evaluate() noexcept
{
    int best = -1, lowest = numShifts, highest = -1;

    for (int i = 0; i < numShifts; ++i)
    {
        float& tried = trials[(size_t) i];
        float& passed = successes[(size_t) i];
        tried *= kept;
        passed *= kept;

        if (tried < enoughTrials || passed * trialsOf < tried * passesOf)
            continue;

        lowest = std::min (lowest, i);
        highest = i;

        if (best < 0)
        {
            best = i;
            continue;
        }

        // The larger share of passes; when the same, the smaller shift:
        // a take that is where it was scanned passes every time there.
        const float mine = passed * trials[(size_t) best], its = successes[(size_t) best] * tried;
        const bool same = ! (mine < its) && ! (mine > its);

        if (mine > its || (same && std::abs (i - largestShiftSubCells) < std::abs (best - largestShiftSubCells)))
            best = i;
    }

    if (best >= 0)
    {
        // There, and nowhere else. "Here" is no shift.
        const bool alone = best - lowest <= aloneWithin && highest - best <= aloneWithin;
        const int found = best - largestShiftSubCells;
        shiftKnown = alone && found != 0;
        shift = shiftKnown ? found : 0;
    }
    else if (shiftKnown && trials[(size_t) (shift + largestShiftSubCells)] >= enoughTrials)
    {
        // Enough was tried where the take had been found, and it is no longer there.
        shiftKnown = false;
        shift = 0;
    }
}
} // namespace scan
