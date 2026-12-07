#pragma once

#include "Scales.h"

#include <array>

/** Works out the key of a song from the notes actually sung.

    It adds up the time spent on each of the twelve notes, counting only
    notes that are held (not slides, not consonants) and trusting a note
    less the further it is from a true semitone. The scale is the major
    scale, or its relative minor, that holds the most of that time.

    Being sure takes a lot; once sure of a scale it takes less to stay so,
    as long as that scale remains the best one: a wrong note is what the
    scale is there to correct, not a reason to doubt it.

    Meant to be fed from the audio thread; nothing here allocates. */
class KeyDetector
{
public:
    enum class Confidence
    {
        none,     // not enough heard to say anything
        probable, // a best guess: good enough to show, not to impose
        sure      // enough singing, and the notes that tell this scale from its neighbours
    };

    struct Estimate
    {
        Confidence confidence = Confidence::none;
        int tonic = 0;      // 0 = Do … 11 = Si
        bool minor = false; // the relative minor of the scale found
        scales::Mask mask = scales::allNotes; // its seven notes; all twelve while confidence is none
    };

    void reset() noexcept;

    /** One frame of the analysis: `seconds` of singing on `midiNote`, or of
        anything else when `voiced` is false. */
    void push (bool voiced, float midiNote, float clarity, float seconds) noexcept;

    Estimate getEstimate() const noexcept { return estimate; }

    /** Singing taken into account so far, all notes together. */
    float getListenedSeconds() const noexcept { return (float) total; }

private:
    Estimate judge() const noexcept;

    std::array<double, 12> timeOn {};
    double total = 0.0;
    Estimate estimate; // as of the last note counted

    // The note being held
    bool holding = false;
    float quick = 0.0f, slow = 0.0f; // the note followed closely, and its centre
    float heldSeconds = 0.0f;
};
