#pragma once

#include "VoiceSynth.h"

#include <cmath>
#include <vector>

/** Whole phrases shared by the tests that sing through the plugin. All are
    mono, at 48 kHz unless a rate is given. */
namespace testing
{
/** A steady "a" on one note. */
inline juce::AudioBuffer<float> heldNote (double midiNote, double seconds, double sampleRate = 48000.0)
{
    VoiceSpec spec;
    spec.sampleRate = sampleRate;
    spec.midiNote = [midiNote] (double) { return midiNote; };
    return synthVoice (spec, (int) std::lround (seconds * sampleRate));
}

/** The de-esser's test phrase: 1.2 s of "a" on La, an "s" over it from 0.5 to 0.7 s. */
inline juce::AudioBuffer<float> phraseWithSibilant (double sampleRate = 48000.0)
{
    auto voice = heldNote (57.0, 1.2, sampleRate);
    const auto sibilant = synthSibilant (sampleRate, (int) std::lround (0.2 * sampleRate), 6500.0, 0.4f, 7u);
    voice.addFrom (0, (int) std::lround (0.5 * sampleRate), sibilant, 0, 0, sibilant.getNumSamples());
    return voice;
}

/** A tune in La mineur, about 15 s: up and down the scale twice, the chord,
    the fifth dwelt on; notes of 0.3 s with 10 ms of silence between two. */
inline const juce::AudioBuffer<float>& tuneInAMinor()
{
    static const juce::AudioBuffer<float> tune = []
    {
        const std::vector<int> steps { 0, 2, 3, 5, 7, 8, 10, 12, 10, 8, 7, 5, 3, 2, 0,
                                       0, 2, 3, 5, 7, 8, 10, 12, 10, 8, 7, 5, 3, 2, 0,
                                       0, 3, 7, 12, 7, 3, 0, 7, 7, 0, 7, 7 };
        static constexpr double gap = 0.01;

        struct Note { double start, end, midi; };
        std::vector<Note> notes;
        double clock = 0.0;

        const auto add = [&] (double midi, double seconds)
        {
            notes.push_back ({ clock, clock + seconds, midi });
            clock += seconds + gap;
        };

        add (57.0, 1.0);

        for (const int step : steps)
            add (57.0 + step, 0.3);

        add (57.0, 1.0);

        const auto noteAt = [notes] (double t) -> const Note&
        {
            for (const auto& note : notes)
                if (t < note.end + gap)
                    return note;

            return notes.back();
        };

        VoiceSpec spec;
        spec.midiNote = [noteAt] (double t) { return noteAt (t).midi; };
        spec.gain = [noteAt] (double t) { return t < noteAt (t).end ? 1.0 : 0.0; };
        return synthVoice (spec, (int) std::lround (clock * spec.sampleRate));
    }();

    return tune;
}
/** Six seconds of singing in La mineur for the demonstrations: five notes,
    each 20 to 45 cents off, a vibrato on the last, and three "s" between
    the notes. */
inline juce::AudioBuffer<float> demoPhrase()
{
    struct Note { double start, end, midi, centsOff; };
    static constexpr Note notes[] = { { 0.10, 1.00, 57.0, -35.0 },   // La
                                      { 1.20, 2.10, 60.0, 25.0 },    // Do
                                      { 2.35, 3.25, 64.0, -45.0 },   // Mi
                                      { 3.35, 4.40, 62.0, 30.0 },    // Ré
                                      { 4.70, 5.90, 57.0, -20.0 } }; // La, with vibrato
    static constexpr double sibilants[] = { 1.02, 2.14, 4.48 };
    static constexpr double sampleRate = 48000.0, fade = 0.02;

    const auto noteAt = [] (double t) -> const Note&
    {
        for (const auto& note : notes)
            if (t < note.end + 0.05)
                return note;

        return notes[4];
    };

    VoiceSpec spec;
    spec.sampleRate = sampleRate;
    spec.breath = 0.02f;

    spec.midiNote = [noteAt] (double t)
    {
        const auto& note = noteAt (t);
        const bool last = &note == &notes[4];
        const double vibrato = last ? 0.4 * std::sin (juce::MathConstants<double>::twoPi * 5.5 * t)
                                          * juce::jlimit (0.0, 1.0, (t - note.start - 0.25) / 0.3)
                                    : 0.0;
        return note.midi + 0.01 * note.centsOff + vibrato;
    };

    spec.gain = [noteAt] (double t)
    {
        const auto& note = noteAt (t);
        return juce::jlimit (0.0, 1.0, juce::jmin ((t - note.start) / fade, (note.end - t) / fade));
    };

    auto phrase = synthVoice (spec, (int) std::lround (6.0 * sampleRate));

    for (const double start : sibilants)
    {
        const int count = (int) std::lround (0.14 * sampleRate);
        auto sibilant = synthSibilant (sampleRate, count, 6500.0, 0.3f, 7u);

        for (int i = 0; i < count; ++i)
        {
            const double edge = juce::jmin (i, count - 1 - i) / (0.01 * sampleRate);
            sibilant.applyGain (0, i, 1, (float) juce::jlimit (0.0, 1.0, edge));
        }

        phrase.addFrom (0, (int) std::lround (start * sampleRate), sibilant, 0, 0, count);
    }

    return phrase;
}
} // namespace testing
