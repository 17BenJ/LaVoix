#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

/** What the Scan mode keeps of a sound to know it again: no sample of it,
    two numbers every 10 ms.

    The time of the song is cut into sub-cells of a millisecond and cells of
    ten sub-cells, both counted from the very start of the song: sub-cell
    `u` holds the samples from `u * subCellSamples` on. A cell is "aligned"
    when it ends on a sub-cell `u` with `u % 10 == 9`; its rank is `u / 10`.
    The same sound at the same place in the song gives the same cells,
    wherever the playback started and whatever the blocks were. */
namespace scan
{
/** A millisecond, in whole samples. */
int subCellSamples (double sampleRate) noexcept;

inline constexpr int subCellsPerCell = 10;

/** Ten milliseconds: 440 samples at 44.1 kHz, 480 at 48 kHz. */
int cellSamples (double sampleRate) noexcept;

/** How loud 10 ms of sound are, and how bright. */
struct Cell
{
    /** 0 for silence (under -96 dB), then steps of 0.4 dB from -96 dB. */
    std::uint8_t level = 0;

    /** The energy of the difference between neighbouring samples against
        the energy of the samples, in steps of 0.26 dB from -60 dB: low for
        a dull sound, high for a hiss. The gain does not move it. 0 in
        silence. */
    std::uint8_t tilt = 0;

    bool operator== (const Cell& other) const noexcept { return level == other.level && tilt == other.tilt; }
    bool operator!= (const Cell& other) const noexcept { return ! (*this == other); }
};

inline constexpr float silenceDb = -96.0f, levelStepDb = 0.4f;
inline constexpr float tiltFloorDb = -60.0f, tiltStepDb = 0.26f;

/** The level a cell stands for, in dB; -200 for silence. */
float levelDbOf (Cell cell) noexcept;

/** The tilt a cell stands for, in dB. */
float tiltDbOf (Cell cell) noexcept;

/** The cell of `numSamples` samples whose squares add up to `energy`, and
    the squares of their differences to `difference`. */
Cell packCell (double energy, double difference, int numSamples) noexcept;

/** Makes the cells of a sound as it comes, block after block. Audio thread:
    nothing here allocates or waits. */
class Fingerprinter
{
public:
    void prepare (double sampleRate);

    /** Forgets everything heard. */
    void reset() noexcept;

    int getSubCellSamples() const noexcept { return subSamples; }
    int getCellSamples() const noexcept { return subSamples * subCellsPerCell; }

    /** Hears a block whose first sample is at `position` in the song. The
        channels are averaged. `each (std::int64_t subCell)` is called as
        soon as a sub-cell is whole: every one of its samples, and the one
        before it, came in a row. A position that does not follow the end of
        the block before, or a negative one, starts over from nothing. */
    template <typename EachSubCell>
    void push (const float* const* channels, int numChannels, int numSamples, std::int64_t position,
               EachSubCell&& each) noexcept
    {
        if (subSamples <= 0 || numChannels <= 0 || position < 0)
        {
            reset();
            return;
        }

        if (! running || position != nextPosition)
        {
            reset();
            running = true;
            subCell = position / subSamples;
            offset = (int) (position % subSamples);
        }

        const float scale = 1.0f / (float) numChannels;

        for (int i = 0; i < numSamples; ++i)
        {
            float x = channels[0][i];

            for (int ch = 1; ch < numChannels; ++ch)
                x += channels[ch][i];

            x *= scale;

            if (offset == 0)
            {
                energy = difference = 0.0;
                whole = hasPrevious;
            }

            if (whole)
            {
                const double step = (double) x - (double) previous;
                energy += (double) x * (double) x;
                difference += step * step;
            }

            previous = x;
            hasPrevious = true;

            if (++offset == subSamples)
            {
                if (whole)
                {
                    ring[(std::size_t) (subCell & ringMask)] = { (float) energy, (float) difference };

                    if (runLength == 0)
                        runStart = subCell;

                    lastSubCell = subCell;
                    ++runLength;
                    each (subCell);
                }

                whole = false;
                offset = 0;
                ++subCell;
            }
        }

        nextPosition = position + numSamples;
    }

    /** How many whole sub-cells came in a row, up to the last one. */
    int getRunLength() const noexcept;

    /** Whether the ten sub-cells that end on this one are all there: whole,
        in a row, and among the last 1024. */
    bool hasCellEndingAt (std::int64_t subCell) const noexcept;

    /** The cell made of the ten sub-cells that end on this one; silence if
        they are not all there. */
    Cell cellEndingAt (std::int64_t subCell) const noexcept;

    static constexpr int ringSize = 1024;

private:
    struct SubCell
    {
        float energy = 0.0f, difference = 0.0f;
    };

    static constexpr std::int64_t ringMask = ringSize - 1;

    int subSamples = 0;
    std::array<SubCell, ringSize> ring {};

    bool running = false;
    std::int64_t nextPosition = 0;

    // The sub-cell being heard.
    std::int64_t subCell = 0;
    int offset = 0;
    bool whole = false, hasPrevious = false;
    float previous = 0.0f;
    double energy = 0.0, difference = 0.0;

    // The whole sub-cells that came in a row.
    std::int64_t runStart = 0, lastSubCell = 0, runLength = 0;
};
} // namespace scan
