#include "Fingerprint.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace scan
{
int subCellSamples (double sampleRate) noexcept
{
    return std::max (1, (int) std::lround (sampleRate / 1000.0));
}

int cellSamples (double sampleRate) noexcept
{
    return subCellSamples (sampleRate) * subCellsPerCell;
}

float levelDbOf (Cell cell) noexcept
{
    return cell.level == 0 ? -200.0f : silenceDb + (float) (cell.level - 1) * levelStepDb;
}

float tiltDbOf (Cell cell) noexcept
{
    return tiltFloorDb + (float) cell.tilt * tiltStepDb;
}

Cell packCell (double energy, double difference, int numSamples) noexcept
{
    if (numSamples <= 0 || ! std::isfinite (energy) || ! std::isfinite (difference) || ! (energy > 0.0))
        return {};

    const double levelDb = 10.0 * std::log10 (energy / (double) numSamples);

    if (levelDb < (double) silenceDb)
        return {};

    Cell cell;
    cell.level = (std::uint8_t) std::clamp (1L + std::lround ((levelDb - (double) silenceDb) / (double) levelStepDb), 1L, 255L);

    if (difference > 0.0)
    {
        const double tiltDb = 10.0 * std::log10 (difference / energy);
        cell.tilt = (std::uint8_t) std::clamp (std::lround ((tiltDb - (double) tiltFloorDb) / (double) tiltStepDb), 0L, 255L);
    }

    return cell;
}

void Fingerprinter::prepare (double sampleRate)
{
    subSamples = subCellSamples (sampleRate);
    reset();
}

void Fingerprinter::reset() noexcept
{
    running = false;
    whole = hasPrevious = false;
    previous = 0.0f;
    energy = difference = 0.0;
    offset = 0;
    runLength = 0;
}

int Fingerprinter::getRunLength() const noexcept
{
    return (int) std::min (runLength, (std::int64_t) std::numeric_limits<int>::max());
}

bool Fingerprinter::hasCellEndingAt (std::int64_t last) const noexcept
{
    const std::int64_t first = last - (subCellsPerCell - 1);
    return runLength > 0 && last <= lastSubCell && first >= runStart && lastSubCell - first < ringSize;
}

Cell Fingerprinter::cellEndingAt (std::int64_t last) const noexcept
{
    if (! hasCellEndingAt (last))
        return {};

    double cellEnergy = 0.0, cellDifference = 0.0;

    for (std::int64_t u = last - (subCellsPerCell - 1); u <= last; ++u)
    {
        const auto& part = ring[(std::size_t) (u & ringMask)];
        cellEnergy += (double) part.energy;
        cellDifference += (double) part.difference;
    }

    return packCell (cellEnergy, cellDifference, getCellSamples());
}
} // namespace scan
