#pragma once

#include <cmath>

/** The fixed delays of the signal path and the range of notes it follows.

    LaVoix always answers 45 ms late, whatever is switched on: the host is
    told so and lines the track up with the others. That time is what lets
    the analysis look at the voice before deciding. */
namespace timing
{
inline constexpr double latencySeconds = 0.045;
inline constexpr double deEsserLookaheadSeconds = 0.005;
inline constexpr double analysisWindowSeconds = 0.040;

/** Sung notes are followed from 60 to 1100 Hz; a little more is tolerated
    at each end so that a note right on the edge does not flicker. */
inline constexpr double minPitchHz = 58.0;
inline constexpr double maxPitchHz = 1150.0;

/** The plugin's total delay, in samples: 45 ms. */
inline int latencySamples (double sampleRate) noexcept
{
    // Written with whole milliseconds so that 44.1 kHz gives exactly 1984.5 → 1985.
    return (int) std::llround (sampleRate * 45.0 / 1000.0);
}

/** How far ahead the de-esser hears a sibilant coming, in samples: 5 ms. */
inline int deEsserLookaheadSamples (double sampleRate) noexcept
{
    return (int) std::llround (sampleRate * 5.0 / 1000.0);
}
} // namespace timing
