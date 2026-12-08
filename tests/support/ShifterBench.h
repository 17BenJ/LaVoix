#pragma once

#include "dsp/PitchShifter.h"
#include "dsp/Timing.h"
#include "dsp/VoiceAnalyzer.h"
#include "support/Measure.h"
#include "support/VoiceSynth.h"
#include "TestHelpers.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <functional>
#include <vector>

/** The bench the pitch engine is tested on: sung sounds, listeners that ask
    for a pitch, and the analysis wired to the engine as in the plugin. */
namespace testing::shifter
{
inline constexpr double sampleRate = 48000.0;
inline constexpr double allRates[] = { 44100.0, 48000.0, 96000.0, 192000.0 };

inline float semitones (double count)
{
    return (float) std::pow (2.0, count / 12.0);
}

inline int at (double seconds, double rate = sampleRate)
{
    return (int) std::lround (seconds * rate);
}

inline juce::AudioBuffer<float> sung (const std::function<double (double)>& midiNote, double seconds, double rate = sampleRate)
{
    VoiceSpec spec;
    spec.sampleRate = rate;
    spec.midiNote = midiNote;
    return synthVoice (spec, at (seconds, rate));
}

inline juce::AudioBuffer<float> vowelAt (double hz, double seconds, double rate = sampleRate)
{
    return sung ([hz] (double) { return hzToMidi (hz); }, seconds, rate);
}

/** White noise peaking at 0.25. */
inline juce::AudioBuffer<float> hiss (double seconds, double rate, juce::uint32 seed)
{
    auto buffer = makeNoise (1, at (seconds, rate), seed);
    buffer.applyGain (0.5f);
    return buffer;
}

/** 0.4 s of "a" on La, 0.4 s of noise, 0.4 s of "a" again. */
inline juce::AudioBuffer<float> vowelNoiseVowel (double rate = sampleRate)
{
    const int part = at (0.4, rate);
    const auto voice = vowelAt (220.0, 0.4, rate);
    const auto noise = hiss (0.4, rate, 11u);

    juce::AudioBuffer<float> buffer (1, 3 * part);
    buffer.copyFrom (0, 0, voice, 0, 0, part);
    buffer.copyFrom (0, part, noise, 0, 0, part);
    buffer.copyFrom (0, 2 * part, voice, 0, 0, part);
    return buffer;
}

inline bool allFinite (const juce::AudioBuffer<float>& buffer)
{
    for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        for (int i = 0; i < buffer.getNumSamples(); ++i)
            if (! std::isfinite (buffer.getSample (ch, i)))
                return false;

    return true;
}

struct Cycle
{
    bool voiced;
    float midiNote;
    float seconds;
};

/** Asks for the same ratio on every cycle and keeps what it was told. */
struct Fixed final : PitchShifter::CycleListener
{
    explicit Fixed (float ratioToAsk) : ratio (ratioToAsk) { cycles.reserve (1 << 18); }

    float cycleFound (bool voiced, float midiNote, float seconds) noexcept override
    {
        cycles.push_back ({ voiced, midiNote, seconds });
        return ratio;
    }

    int voicedCount() const
    {
        int count = 0;

        for (const auto& cycle : cycles)
            count += cycle.voiced ? 1 : 0;

        return count;
    }

    float ratio;
    std::vector<Cycle> cycles;
};

/** Asks, cycle by cycle, for whatever brings the voice back to one note. */
struct Flatten final : PitchShifter::CycleListener
{
    explicit Flatten (float noteToHold) : held (noteToHold) {}

    float cycleFound (bool voiced, float midiNote, float) noexcept override
    {
        return voiced ? semitones ((double) held - midiNote) : 1.0f;
    }

    float held;
};

struct Run
{
    juce::AudioBuffer<float> shifted, dry;
    juce::AudioBuffer<float> extra; // the extra voices, left then right; empty when not asked for
    int lateGrains = 0;
    int latency = 0;
};

/** The analysis and the pitch shifter wired as in the plugin: the shifter
    receives the sound `inputDelay` samples after the analysis heard it. */
struct Bench
{
    Bench (double rate, int channels, int inputDelayToUse = 0, int latencyToUse = -1)
        : latency (latencyToUse >= 0 ? latencyToUse : timing::engineLatencySamples (rate)), inputDelay (inputDelayToUse)
    {
        analyzer.prepare (rate);
        shifter.prepare (rate, channels, inputDelay, latency);
    }

    void reset()
    {
        analyzer.reset();
        shifter.reset();
    }

    Run run (const juce::AudioBuffer<float>& in)
    {
        const int channels = in.getNumChannels();
        const int length = in.getNumSamples();

        Run result;
        result.shifted.setSize (channels, length);
        result.dry.setSize (channels, length);
        result.latency = latency;

        if (extraWanted)
            result.extra.setSize (2, length);

        for (int i = 0; i < length; ++i)
        {
            if (eachSample != nullptr)
                eachSample (i);

            float input[PitchShifter::maxChannels] = {}, shifted[PitchShifter::maxChannels] = {},
                  dry[PitchShifter::maxChannels] = {};
            float mono = 0.0f;

            for (int ch = 0; ch < channels; ++ch)
            {
                mono += in.getSample (ch, i);
                input[ch] = i >= inputDelay ? in.getSample (ch, i - inputDelay) : 0.0f;
            }

            analyzer.push (mono / (float) channels);

            if (extraWanted)
            {
                float extra[2] = { 123.0f, 123.0f }; // must be written, even with silence
                shifter.process (analyzer, input, shifted, dry, extra, channels);
                result.extra.setSample (0, i, extra[0]);
                result.extra.setSample (1, i, extra[1]);
            }
            else
            {
                shifter.process (analyzer, input, shifted, dry, channels);
            }

            for (int ch = 0; ch < channels; ++ch)
            {
                result.shifted.setSample (ch, i, shifted[ch]);
                result.dry.setSample (ch, i, dry[ch]);
            }
        }

        result.lateGrains = shifter.getLateGrainCount();
        return result;
    }

    VoiceAnalyzer analyzer;
    PitchShifter shifter;
    int latency, inputDelay;

    /** Called before each sample goes in, with its rank: to move a setting while the sound runs. */
    std::function<void (int)> eachSample;

    /** Also asks the engine for its extra voices. */
    bool extraWanted = false;
};

inline Run shift (const juce::AudioBuffer<float>& in, double rate, PitchShifter::CycleListener* listener, int inputDelay = 0)
{
    Bench bench (rate, in.getNumChannels(), inputDelay);
    bench.shifter.setListener (listener);
    return bench.run (in);
}

/** The exact frequency of the partial near `nearHz` between two instants. */
inline double partialOf (const juce::AudioBuffer<float>& x, double from, double to, double nearHz, double rate = sampleRate)
{
    const float* stretch = x.getReadPointer (0) + at (from, rate);
    INFO ("partiel attendu vers " << nearHz << " Hz");
    REQUIRE (hasPartialNear (stretch, at (to - from, rate), rate, nearHz));
    return measureFrequency (stretch, at (to - from, rate), rate, nearHz);
}

inline double bandOf (const juce::AudioBuffer<float>& x, double lowHz, double highHz)
{
    return bandLevelDb (x.getReadPointer (0) + at (0.3), at (0.6), sampleRate, lowHz, highHz);
}
} // namespace testing::shifter
