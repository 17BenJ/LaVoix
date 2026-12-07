#include "Scales.h"

#include <initializer_list>

namespace scales
{
namespace
{
int pitchClass (int note)
{
    return ((note % 12) + 12) % 12;
}

Mask fromIntervals (std::initializer_list<int> semitonesFromTonic)
{
    Mask mask = 0;

    for (int interval : semitonesFromTonic)
        mask = (Mask) (mask | (1u << interval));

    return mask;
}

/** The scale built on Do. */
Mask rootMask (Type type)
{
    switch (type)
    {
        case Type::major:           return fromIntervals ({ 0, 2, 4, 5, 7, 9, 11 });
        case Type::minor:           return fromIntervals ({ 0, 2, 3, 5, 7, 8, 10 });
        case Type::harmonicMinor:   return fromIntervals ({ 0, 2, 3, 5, 7, 8, 11 });
        case Type::majorPentatonic: return fromIntervals ({ 0, 2, 4, 7, 9 });
        case Type::minorPentatonic: return fromIntervals ({ 0, 3, 5, 7, 10 });
        case Type::blues:           return fromIntervals ({ 0, 3, 5, 6, 7, 10 });
        case Type::dorian:          return fromIntervals ({ 0, 2, 3, 5, 7, 9, 10 });
        case Type::mixolydian:      return fromIntervals ({ 0, 2, 4, 5, 7, 9, 10 });
        case Type::chromatic:
        case Type::custom:          break;
    }

    return allNotes;
}

juce::String utf8 (const char* text)
{
    return juce::String::fromUTF8 (text);
}
} // namespace

Mask maskFor (int key, Type type, Mask customNotes)
{
    if (type == Type::custom)
        return customNotes;

    const int shift = pitchClass (key);
    const unsigned root = rootMask (type);

    // Moving the tonic up rotates the whole pattern around the octave.
    return (Mask) (((root << shift) | (root >> (12 - shift))) & allNotes);
}

Mask toggled (Mask mask, int note)
{
    const auto flipped = (Mask) ((mask ^ (1u << pitchClass (note))) & allNotes);
    return flipped != 0 ? flipped : mask;
}

bool contains (Mask mask, int note)
{
    return (mask & (1u << pitchClass (note))) != 0;
}

juce::String noteName (int note)
{
    static const char* const names[12] = { "Do", "Do♯", "Ré", "Mi♭", "Mi", "Fa",
                                           "Fa♯", "Sol", "La♭", "La", "Si♭", "Si" };
    return utf8 (names[pitchClass (note)]);
}

juce::String typeName (Type type)
{
    switch (type)
    {
        case Type::major:           return "Majeure";
        case Type::minor:           return "Mineure";
        case Type::harmonicMinor:   return "Mineure harmonique";
        case Type::majorPentatonic: return "Pentatonique majeure";
        case Type::minorPentatonic: return "Pentatonique mineure";
        case Type::blues:           return "Blues";
        case Type::dorian:          return "Dorien";
        case Type::mixolydian:      return "Mixolydien";
        case Type::chromatic:       return "Chromatique";
        case Type::custom:          return utf8 ("Personnalisée");
    }

    return {};
}

juce::String displayName (int key, Type type)
{
    // These two do not depend on a tonic.
    if (type == Type::chromatic || type == Type::custom)
        return typeName (type);

    // A key is named the way musicians say it — "La mineur", "Do majeur" —
    // which is not the wording of the scale list ("Mineure", "Majeure").
    const auto quality = [type]() -> juce::String
    {
        switch (type)
        {
            case Type::major:           return "majeur";
            case Type::minor:           return "mineur";
            case Type::harmonicMinor:   return "mineur harmonique";
            case Type::majorPentatonic:
            case Type::minorPentatonic:
            case Type::blues:
            case Type::dorian:
            case Type::mixolydian:
            case Type::chromatic:
            case Type::custom:          break;
        }

        return typeName (type).toLowerCase();
    }();

    return noteName (key) + " " + quality;
}
} // namespace scales
