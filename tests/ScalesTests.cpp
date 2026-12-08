#include "PluginProcessor.h"
#include "music/Scales.h"
#include "params/ParamIDs.h"

#include <catch2/catch_test_macros.hpp>

#include <bitset>
#include <cstdlib>

using scales::Mask;
using scales::Type;

namespace
{
const Type keyedTypes[] = { Type::major, Type::minor, Type::harmonicMinor, Type::majorPentatonic,
                            Type::minorPentatonic, Type::blues, Type::dorian, Type::mixolydian,
                            Type::chromatic };

int noteCount (Mask mask)
{
    return (int) std::bitset<16> (mask).count();
}

Mask rotated (Mask mask, int semitones)
{
    return (Mask) (((mask << semitones) | (mask >> (12 - semitones))) & 0xFFF);
}

juce::String utf8 (const char* text)
{
    return juce::String::fromUTF8 (text);
}
} // namespace

TEST_CASE ("Do majeure = touches blanches", "[scales]")
{
    CHECK (scales::maskFor (0, Type::major, 0) == 0b101010110101);
}

TEST_CASE ("La mineure a les mêmes notes que Do majeure", "[scales]")
{
    CHECK (scales::maskFor (9, Type::minor, 0) == scales::maskFor (0, Type::major, 0));
}

TEST_CASE ("transposition = rotation du masque", "[scales]")
{
    for (Type type : keyedTypes)
        for (int key = 0; key < 12; ++key)
        {
            INFO ("type " << (int) type << ", tonique " << key);
            CHECK (scales::maskFor (key, type, 0) == rotated (scales::maskFor (0, type, 0), key));
        }
}

TEST_CASE ("nombre de notes par gamme", "[scales]")
{
    const int expected[] = { 7, 7, 7, 5, 5, 6, 7, 7, 12 };
    int index = 0;

    for (Type type : keyedTypes)
    {
        INFO ("type " << (int) type);
        CHECK (noteCount (scales::maskFor (4, type, 0)) == expected[index++]);
    }
}

TEST_CASE ("la tonique fait toujours partie de la gamme", "[scales]")
{
    for (Type type : keyedTypes)
        for (int key = 0; key < 12; ++key)
            CHECK (scales::contains (scales::maskFor (key, type, 0), key));
}

TEST_CASE ("intervalles de chaque gamme", "[scales]")
{
    CHECK (scales::maskFor (0, Type::minor, 0) == 0b010110101101);            // 0 2 3 5 7 8 10
    CHECK (scales::maskFor (0, Type::harmonicMinor, 0) == 0b100110101101);    // 0 2 3 5 7 8 11
    CHECK (scales::maskFor (0, Type::majorPentatonic, 0) == 0b001010010101);  // 0 2 4 7 9
    CHECK (scales::maskFor (0, Type::minorPentatonic, 0) == 0b010010101001);  // 0 3 5 7 10
    CHECK (scales::maskFor (0, Type::blues, 0) == 0b010011101001);            // 0 3 5 6 7 10
    CHECK (scales::maskFor (0, Type::dorian, 0) == 0b011010101101);           // 0 2 3 5 7 9 10
    CHECK (scales::maskFor (0, Type::mixolydian, 0) == 0b011010110101);       // 0 2 4 5 7 9 10
}

TEST_CASE ("chromatique = 12 notes quelle que soit la tonique", "[scales]")
{
    for (int key = 0; key < 12; ++key)
        CHECK (scales::maskFor (key, Type::chromatic, 0) == 0xFFF);
}

TEST_CASE ("custom renvoie le masque fourni", "[scales]")
{
    CHECK (scales::maskFor (0, Type::custom, 0x0AB5) == 0x0AB5);
    CHECK (scales::maskFor (7, Type::custom, 0x0AB5) == 0x0AB5);
}

TEST_CASE ("toggled n'accepte pas de vider la gamme", "[scales]")
{
    CHECK (scales::toggled (0b1, 0) == 0b1);
    CHECK (scales::toggled (0b11, 0) == 0b10);
    CHECK (scales::toggled (0b10, 0) == 0b11);
    CHECK (scales::toggled (0xFFF, 11) == 0x7FF);
}

TEST_CASE ("contains lit le bon bit", "[scales]")
{
    CHECK (scales::contains (0b100, 2));
    CHECK_FALSE (scales::contains (0b100, 1));
    CHECK (scales::contains (0b1, 12));   // octave above: same note
    CHECK (scales::contains (0b100000000000, -1));
}

TEST_CASE ("noms affichés", "[scales]")
{
    // A key is named as musicians say it: "La mineur", not "La mineure".
    CHECK (scales::displayName (9, Type::minor) == juce::String ("La mineur"));
    CHECK (scales::displayName (0, Type::major) == juce::String ("Do majeur"));
    CHECK (scales::displayName (9, Type::harmonicMinor) == juce::String ("La mineur harmonique"));
    CHECK (scales::displayName (0, Type::majorPentatonic) == juce::String ("Do pentatonique majeure"));
    CHECK (scales::displayName (9, Type::minorPentatonic) == juce::String ("La pentatonique mineure"));
    CHECK (scales::displayName (7, Type::mixolydian) == juce::String ("Sol mixolydien"));
    CHECK (scales::displayName (3, Type::blues) == utf8 ("Mi♭ blues"));
    CHECK (scales::displayName (2, Type::dorian) == utf8 ("Ré dorien"));
    CHECK (scales::displayName (5, Type::chromatic) == juce::String ("Chromatique"));
    CHECK (scales::displayName (5, Type::custom) == utf8 ("Personnalisée"));
    CHECK (scales::noteName (6) == utf8 ("Fa♯"));
    CHECK (scales::noteName (13) == utf8 ("Do♯"));
}

TEST_CASE ("les listes Tonique et Gamme du plugin suivent scales", "[scales]")
{
    LaVoixProcessor processor;

    auto* key = dynamic_cast<juce::AudioParameterChoice*> (processor.getState().getParameter (ParamIDs::tuneKey));
    auto* scale = dynamic_cast<juce::AudioParameterChoice*> (processor.getState().getParameter (ParamIDs::tuneScale));
    REQUIRE (key != nullptr);
    REQUIRE (scale != nullptr);
    REQUIRE (key->choices.size() == 12);
    REQUIRE (scale->choices.size() == scales::numTypes);

    for (int note = 0; note < 12; ++note)
        CHECK (key->choices[note] == scales::noteName (note));

    for (int type = 0; type < scales::numTypes; ++type)
        CHECK (scale->choices[type] == scales::typeName ((Type) type));
}

//==============================================================================
// The note a harmony sings

using scales::Interval;

TEST_CASE ("une tierce au-dessus reste dans la gamme", "[scales][harmonie]")
{
    const Mask doMajeur = scales::maskFor (0, Type::major, 0);
    CHECK (scales::harmonyNote (60, Interval::thirdUp, doMajeur) == 64);
    CHECK (scales::harmonyNote (62, Interval::thirdUp, doMajeur) == 65);
    CHECK (scales::harmonyNote (64, Interval::thirdUp, doMajeur) == 67);
    CHECK (scales::harmonyNote (71, Interval::thirdUp, doMajeur) == 74);

    const Mask laMineur = scales::maskFor (9, Type::minor, 0);
    CHECK (scales::harmonyNote (57, Interval::thirdUp, laMineur) == 60);
    CHECK (scales::harmonyNote (59, Interval::thirdUp, laMineur) == 62);
}

TEST_CASE ("quarte, quinte et sixte prennent la note de la gamme la plus proche de l'intervalle", "[scales][harmonie]")
{
    const Mask doMajeur = scales::maskFor (0, Type::major, 0);
    CHECK (scales::harmonyNote (60, Interval::fourthUp, doMajeur) == 65);
    CHECK (scales::harmonyNote (65, Interval::fourthUp, doMajeur) == 71); // Fa → Si
    CHECK (scales::harmonyNote (60, Interval::fifthUp, doMajeur) == 67);
    CHECK (scales::harmonyNote (71, Interval::fifthUp, doMajeur) == 77);  // Si → Fa
    CHECK (scales::harmonyNote (60, Interval::sixthUp, doMajeur) == 69);
    CHECK (scales::harmonyNote (64, Interval::sixthUp, doMajeur) == 72);
}

TEST_CASE ("les intervalles vers le bas sont les mêmes à l'envers", "[scales][harmonie]")
{
    const Mask doMajeur = scales::maskFor (0, Type::major, 0);
    CHECK (scales::harmonyNote (60, Interval::thirdDown, doMajeur) == 57);
    CHECK (scales::harmonyNote (64, Interval::thirdDown, doMajeur) == 60);
    CHECK (scales::harmonyNote (65, Interval::fourthDown, doMajeur) == 60);
    CHECK (scales::harmonyNote (67, Interval::fifthDown, doMajeur) == 60);
    CHECK (scales::harmonyNote (69, Interval::sixthDown, doMajeur) == 60);
    CHECK (scales::harmonyNote (60, Interval::octaveDown, doMajeur) == 48);
}

TEST_CASE ("en chromatique, les intervalles sont fixes", "[scales][harmonie]")
{
    const int expected[scales::numIntervals] = { -12, -9, -7, -5, -4, 4, 5, 7, 9, 12 };

    for (int interval = 0; interval < scales::numIntervals; ++interval)
        for (int note = 48; note < 72; ++note)
            CHECK (scales::harmonyNote (note, (Interval) interval, scales::allNotes) == note + expected[interval]);
}

TEST_CASE ("dans une gamme à trous, la note la plus proche de l'intervalle", "[scales][harmonie]")
{
    // La Do Ré Mi Sol: neither Fa♯ nor Fa above Ré, so Sol.
    const Mask pentatonique = scales::maskFor (9, Type::minorPentatonic, 0);
    CHECK (scales::harmonyNote (62, Interval::thirdUp, pentatonique) == 67);
}

TEST_CASE ("une gamme à une seule note ne fait rien planter", "[scales][harmonie]")
{
    const Mask doSeul = 1;
    CHECK (scales::harmonyNote (60, Interval::thirdUp, doSeul) == 64);

    for (int interval = 0; interval < scales::numIntervals; ++interval)
    {
        for (int note = 0; note < 128; ++note)
        {
            const int harmony = scales::harmonyNote (note, (Interval) interval, doSeul);
            CHECK (std::abs (harmony - note) <= 12);
            CHECK (harmony != note);
        }
    }
}

TEST_CASE ("une note hors de la gamme trouve quand même son harmonie dans la gamme", "[scales][harmonie]")
{
    const Mask doMajeur = scales::maskFor (0, Type::major, 0);
    CHECK (scales::harmonyNote (61, Interval::thirdUp, doMajeur) == 65);
}

TEST_CASE ("dans une gamme, une harmonie est toujours une note de la gamme", "[scales][harmonie]")
{
    for (const Type type : keyedTypes)
    {
        for (int key = 0; key < 12; ++key)
        {
            const Mask mask = scales::maskFor (key, type, 0);

            for (int interval = 0; interval < scales::numIntervals; ++interval)
                for (int note = 36; note < 96; ++note)
                    if (scales::contains (mask, note))
                        CHECK (scales::contains (mask, scales::harmonyNote (note, (Interval) interval, mask)));
        }
    }
}

TEST_CASE ("les listes Voix 1, 2 et 3 du plugin suivent scales", "[scales][harmonie]")
{
    LaVoixProcessor processor;

    for (const char* id : { ParamIDs::harm1Int, ParamIDs::harm2Int, ParamIDs::harm3Int })
    {
        auto* choice = dynamic_cast<juce::AudioParameterChoice*> (processor.getState().getParameter (id));
        REQUIRE (choice != nullptr);
        REQUIRE (choice->choices.size() == scales::numIntervals);
        CHECK (choice->choices[(int) Interval::octaveDown] == juce::String::fromUTF8 ("Octave ↓"));
        CHECK (choice->choices[(int) Interval::thirdDown] == juce::String::fromUTF8 ("Tierce ↓"));
        CHECK (choice->choices[(int) Interval::thirdUp] == juce::String::fromUTF8 ("Tierce ↑"));
        CHECK (choice->choices[(int) Interval::fifthUp] == juce::String::fromUTF8 ("Quinte ↑"));
        CHECK (choice->choices[(int) Interval::octaveUp] == juce::String::fromUTF8 ("Octave ↑"));
    }
}
