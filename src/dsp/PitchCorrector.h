#pragma once

#include "../music/Scales.h"

/** Decides, cycle after cycle of the voice, which note the singer is
    aiming at and by how much to move what was sung.

    The target is the nearest note of the scale, and it stays put until the
    voice has clearly left it. A note that starts (after a consonant, a
    breath, a silence, or a jump of more than a semitone) is a new note:
    for its first 30 ms, the worst measured of all, the last three cycles
    are read together and the nearest note is aimed at. So a single cycle
    read wrong moves nothing, and the first cycle of a new note is never
    dragged back to the note before. The correction then splits in two parts,
    blended by Humaniser: all the way to the target at every instant (no
    vibrato left: the robot), or only as far as the singer's *average*
    distance from the target (vibrato and slides intact, the centre of the
    note in tune). Vitesse smooths the result in time, Quantité scales it.

    Notes are MIDI note numbers with decimals (69 = La 440). */
class PitchCorrector
{
public:
    struct Settings
    {
        float speed = 0.5f;    // 0: slow and natural … 1: instantaneous
        float humanize = 0.5f; // 0: every wobble flattened … 1: only the centre moved
        float amount = 1.0f;   // share of the correction applied
        scales::Mask mask = scales::allNotes;
    };

    void reset() noexcept;
    void setSettings (const Settings&) noexcept;

    /** One cycle of the voice lasting `seconds` (voiced = false for a
        consonant, a breath, silence). Returns the correction to apply to
        it, in semitones, never beyond an octave. */
    float process (bool voiced, float midiNote, float seconds) noexcept;

    /** The note aimed at; -1 when there is none. Kept through a short consonant. */
    float getTargetNote() const noexcept { return target >= 0 ? (float) target : -1.0f; }

    /** The note being sung, lightly smoothed; -1 outside singing. */
    float getSungNote() const noexcept { return voicedNow ? sungNote : -1.0f; }

    /** The note sung plus the correction; -1 outside singing. */
    float getCorrectedNote() const noexcept { return voicedNow ? sungNote + correction : -1.0f; }

private:
    int nearestInScale (float note) const noexcept;
    bool wouldLeave (float note, int from) const noexcept;
    int targetFrom (float note, int from) const noexcept;
    void forget() noexcept;
    void endNote() noexcept;

    Settings settings;
    float speedSeconds = 0.0f;

    bool voicedNow = false;
    float silentSeconds = 0.0f;
    float recent[3] = {};    // the last cycles of the note, newest first
    int recentCount = 0;
    bool settled = false;    // the note has been going for 30 ms
    float settlingSeconds = 0.0f;
    float sungNote = 0.0f;   // followed over 25 ms: what the target is chosen from
    int target = -1;
    float offset = 0.0f;     // how far from the target the singer is on average
    float applied = 0.0f;    // the correction once Vitesse has smoothed it
    float correction = 0.0f; // what the last cycle got
};
