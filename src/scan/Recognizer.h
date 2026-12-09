#pragma once

#include "Fingerprint.h"
#include "Scan.h"

#include <array>
#include <cstdint>

namespace scan
{
/** What is said of a cell of the song, a tenth of a second after it was heard. */
enum class Verdict : std::uint8_t { none, outside, recognised, changed };

/** Tells whether what the host plays is the take that was scanned, at the
    place where it was scanned. Audio thread: nothing here allocates or waits.

    Each whole cell of what comes in is set against the scan's cell at the
    same place in the song: same tilt, same level but for a gain that must
    hold through the reading. A cell is recognised when it and the nine
    that follow agree, and nothing disagreed in the second before it.
    When in doubt, it is not.

    All along, the take is also looked for elsewhere: up to half a second
    earlier or later. This is only told, never acted upon. */
class Recognizer
{
public:
    static constexpr int lookAheadCells = 10;   // a cell is judged with the nine that follow it
    static constexpr int distrustCells = 100;   // after a disagreement, nothing is recognised for this long
    static constexpr float tiltToleranceDb = 2.0f;
    static constexpr float levelToleranceDb = 1.5f; // around the gain the reading has shown so far
    static constexpr float largestGainDb = 12.0f;
    static constexpr float quietDb = -84.0f;        // under this, as good as the silence that was scanned
    static constexpr int largestShiftSubCells = 500;

    struct Judged
    {
        Verdict verdict = Verdict::none;
        std::int64_t cell = 0;
    };

    void prepare (double sampleRate);

    /** A new reading: the position jumped. What the search for the take
        has learnt is kept: a jump does not move the take. */
    void reset() noexcept;

    /** Everything starts again, the search too: the host stopped, or the
        scan is another one. */
    void forget() noexcept;

    /** To be called for each whole sub-cell of what comes in, as the
        Fingerprinter announces it. Returns the verdict that has just
        fallen, if one has. An empty scan, or one made at another sample
        rate: none, ever. */
    Judged push (const Fingerprinter& heard, std::int64_t subCell, const Scan& scan) noexcept;

    /** The reading ends here - a jump, a stop. The cells that were still
        waiting for followers are judged with those they had, in order,
        into `into` (room for lookAheadCells - 1); returns how many. Nothing
        else changes: reset() or forget() comes next. */
    int finish (Judged* into) noexcept;

    /** Whether the take was found elsewhere than where it was scanned. */
    bool isShiftKnown() const noexcept { return shiftKnown; }

    /** By how much, in samples; positive: the sound comes later than it did
        when it was scanned. 0 when not known. */
    int getShiftSamples() const noexcept { return shiftKnown ? shift * subSamples : 0; }

private:
    enum class State : std::uint8_t { unknown, outside, agrees, disagrees };

    struct Sliding
    {
        std::int64_t subCell = -1;
        Cell cell;
    };

    static constexpr int memory = 16; // cells, and sub-cells, remembered
    static constexpr int numShifts = 2 * largestShiftSubCells + 1;
    static constexpr int gapsKept = 8;

    State compare (Cell heard, std::int64_t rank, const Scan& scan) noexcept;
    void search (std::int64_t subCell, Cell now, const Scan& scan) noexcept;
    void evaluate() noexcept;
    void startReading() noexcept;

    double sampleRate = 0.0;
    int subSamples = 48;

    // The reading in progress
    std::int64_t firstCell = -1, lastCell = -1; // the cells compared so far; -1: none
    std::int64_t lastDisagreement = -1;         // -1: none
    std::array<State, memory> states {};
    std::array<int, gapsKept> gaps {};          // level against the scan's, in steps, where they agreed
    int gapCount = 0, gapNext = 0;

    // The search for the take elsewhere
    std::array<Sliding, memory> sliding {};
    std::array<float, numShifts> trials {}, successes {}; // they fade: see evaluate()
    int sinceEvaluation = 0;
    bool shiftKnown = false;
    int shift = 0; // in sub-cells
};
} // namespace scan
