#pragma once

#include <cstdint>

/** What the cleaners say they found, for whoever wants to keep it.

    Called from the audio thread, while the sound is being heard: nothing
    here may wait, lock or ask for memory. Times are counted in input
    samples since the cleaners were last reset. Telling changes nothing to
    what the cleaners do to the sound. */
class CleanerFindings
{
public:
    virtual ~CleanerFindings() = default;

    /** A step of the breath control (2 ms), once it is known whether it was
        sung: its rank, the mean square of what it holds above 300 Hz, how
        much it hissed (0 to 1), whether it had a pitch. Every step is told,
        once, in order. */
    virtual void breathStep (std::int64_t step, float energy, float sibilance, bool pitched) noexcept = 0;

    /** A spike that a Sensibilité high enough takes for a mouth noise: the
        first and the last sample that would be erased in full, how much of
        them (0 to 1), the lowest Sensibilité (0 to 1) that takes it, and
        whether a note was being sung, in which case only the high part goes. */
    virtual void mouthSpike (std::int64_t firstSample, std::int64_t lastSample, float amount,
                             float leastSensitivity, bool underVoice) noexcept = 0;

    /** How strong the pop going by is at `time`, above 0 and up to 1. Told
        at regular intervals, as long as a pop lasts. */
    virtual void popStrength (std::int64_t time, float strength) noexcept = 0;
};
