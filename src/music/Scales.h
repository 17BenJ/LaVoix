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

/** "Do", "Do♯", "Ré", "Mi♭", … */
juce::String noteName (int note);

/** "Majeure", "Mineure", … as listed by the tuneScale parameter. */
juce::String typeName (Type type);

/** "La mineure", "Mi♭ blues", "Chromatique", "Personnalisée". */
juce::String displayName (int key, Type type);
} // namespace scales
