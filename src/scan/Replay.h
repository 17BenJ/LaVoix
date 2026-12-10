#pragma once

#include "Scan.h"
#include "dsp/Orders.h"

#include <cstdint>

namespace scan
{
/** The two Sensibilités, 0 to 1, as they were when the sound came in. */
struct Sensitivities
{
    float mouth = 0.0f, breath = 0.0f;
};

/** Tells the cleaners all the scan knows of the samples `first` to `last`
    of the song - no further than the passage that holds `last`; nothing
    when no passage does. A sample of the song came in at its place plus
    `offset`, in the path's input time.

    The stretch is claimed. Then:
    - each sample of a pop: its strength, in a straight line between the two
      strengths kept around it; nothing before the first one, nor after the
      last;
    - each mouth noise that starts in the stretch, whole, if the Sensibilité
      of then takes it; none when it is at 0;
    - each sample of a breath: its weight - between those of the two
      Sensibilités kept around the one of then - and its two levels, in a
      straight line between the middles of the two steps around it; the
      weight comes from 0 one step before the first, and is back to 0 one
      step after the last.
    A noise kept by hand is not told; one removed by hand is told whatever
    the Sensibilité (unless that of the mouth noises is at 0), a pop or a
    breath "in full", a breath with the largest of its eleven weights.

    What is told of a sample depends on its place in the song alone: a
    stretch told in one go or in pieces gives the same orders. The noises of
    a passage are looked for in the order the capture writes them. No
    allocation, no lock: the audio thread calls. */
void replay (const Scan& scan, std::int64_t first, std::int64_t last, std::int64_t offset,
             const Sensitivities& then, CleanerOrders& orders) noexcept;
} // namespace scan
