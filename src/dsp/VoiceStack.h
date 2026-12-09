#pragma once

#include "PitchShifter.h"
#include "music/Scales.h"

#include <array>

/** The harmonies and the doubler: which extra voices of the pitch engine
    sing, how loud, where between left and right, and on what note.

    Voices 0 to 2 are the harmonies: each sings an interval above or below
    the note the autotune aims at, taken in the scale, and only the sung
    notes. Voices 3 and 4 are the doubler: two copies of the whole sound, one
    a little flat and one a little sharp, a few milliseconds late. */
class VoiceStack
{
public:
    static constexpr int numHarmonies = 3;

    struct Settings
    {
        bool harmonyOn = false;
        std::array<int, numHarmonies> harmonyInterval { 5, 7, 0 };          // scales::Interval
        std::array<float, numHarmonies> harmonyLevel { 0.6f, 0.4f, 0.0f };  // 0..1
        float harmonyWidth = 0.7f;                                          // 0..1
        bool doublerOn = false;
        float doublerAmount = 0.5f, doublerDetuneCents = 10.0f, doublerWidth = 1.0f;

        bool operator== (const Settings& other) const noexcept;
    };

    /** `stereo`: the voices are spread between left and right; otherwise
        each has one gain and no place. */
    void prepare (double sampleRate, bool stereo);

    /** The next settings are taken at once, without a fade. */
    void reset() noexcept;

    void setSettings (const Settings& newSettings) noexcept;

    /** Once per sample: moves levels and places towards the settings and
        hands them to the shifter. False when every voice is silent. */
    bool advance (PitchShifter& shifter) noexcept;

    /** The pitch ratio of each extra voice for one cycle. `aimedNote`: the
        note the autotune aims at, or the sung note when it aims at none;
        `leadRatio`: the ratio the voice itself gets for that cycle.

        A harmony the correction pushes further than the engine sings comes
        an octave nearer: the same note, never the one beside it. */
    void ratiosFor (float aimedNote, scales::Mask scale, float leadRatio, float* ratios) noexcept;

private:
    static constexpr double fadeSeconds = 0.02;
    static constexpr float maxDetuneCents = 100.0f;

    /** A value that slides to where it is asked instead of jumping there. */
    struct Glide
    {
        bool move (float step) noexcept;

        float now = 0.0f, target = 0.0f;
    };

    template <typename Function>
    void forEachGlide (Function&& function) noexcept;

    PitchShifter::ExtraVoice placed (float gain, float pan, double delaySeconds, bool notesOnly) const noexcept;

    Settings settings;
    bool stereoOut = true;
    float step = 1.0f;   // of a value going from 0 to 1, per sample
    bool snap = true;    // the next advance jumps to the settings
    bool handed = false; // the shifter has what the glides say
    bool sounding = false;

    std::array<int, numHarmonies> octaveNearer {}; // +1: sung an octave up to stay within reach; -1: an octave down

    Glide harmonyMix, doublerMix; // the two switches
    std::array<Glide, numHarmonies> harmonyLevel;
    Glide harmonyWidth, doublerAmount, doublerWidth, doublerDetune;
};
