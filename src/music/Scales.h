#pragma once

#include <juce_core/juce_core.h>

#include <cstdint>

/** Musical scales as sets of pitch classes.

    A scale is a 12-bit mask: bit 0 is Do (C), bit 1 is Do♯, … bit 11 is Si (B).
    Notes are numbered the same way; any integer is accepted and wrapped to
    its pitch class. */
namespace scales
{
/** Same order as the choices of the tuneScale parameter. */
enum class Type
{
    major,
    minor,
    harmonicMinor,
    majorPentatonic,
    minorPentatonic,
    blues,
    dorian,
    mixolydian,
    chromatic,
    custom
};

inline constexpr int numTypes = 10;

using Mask = std::uint16_t;

inline constexpr Mask allNotes = 0xFFF;

/** The notes of a scale. For Type::custom, returns customNotes as is. */
Mask maskFor (int key, Type type, Mask customNotes);

/** Flips one note in or out of the scale. A change that would leave the
    scale without any note is refused: the mask comes back unchanged. */
Mask toggled (Mask mask, int note);

bool contains (Mask mask, int note);

/** What a harmony sings with the voice. Same order as the choices of the
    harm1Int, harm2Int and harm3Int parameters. */
enum class Interval
{
    octaveDown,
    sixthDown,
    fifthDown,
    fourthDown,
    thirdDown,
    thirdUp,
    fourthUp,
    fifthUp,
    sixthUp,
    octaveUp
};

inline constexpr int numIntervals = 10;

/** The note that sings `interval` with `note` (a MIDI note number) inside
    the scale: a third is three or four semitones away, whichever the scale
    has; in a scale with gaps, the nearest note it has. With every note in
    the scale the intervals are fixed: major third, fourth, fifth, major
    sixth, octave. Never further than an octave, never the note itself. */
int harmonyNote (int note, Interval interval, Mask mask);

/** "Do", "Do♯", "Ré", "Mi♭", … */
juce::String noteName (int note);

/** "Majeure", "Mineure", … as listed by the tuneScale parameter. */
juce::String typeName (Type type);

/** "La mineur", "Mi♭ blues", "Chromatique", "Personnalisée". */
juce::String displayName (int key, Type type);
} // namespace scales
