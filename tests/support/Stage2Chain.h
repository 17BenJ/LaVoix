#pragma once

#include "dsp/DeEsser.h"
#include "dsp/PitchCorrector.h"
#include "dsp/PitchShifter.h"
#include "dsp/SignalPath.h"
#include "dsp/Timing.h"
#include "dsp/VoiceAnalyzer.h"
#include "music/KeyDetector.h"

#include <cmath>

namespace testing
{
/** The de-esser and the autotune wired as they were at stage 2, 45 ms late:
    the analysis hears the sound when it arrives and nothing waits.

    Kept as the reference: with nothing else switched on, the plugin must
    give this very sound, later. */
struct Stage2Chain final : private PitchShifter::CycleListener
{
    void prepare (double sampleRate, int numChannels)
    {
        rate = sampleRate;
        channels = juce::jlimit (1, PitchShifter::maxChannels, numChannels);
        latency = timing::engineLatencySamples (rate);

        analyzer.prepare (rate);
        deEsser.prepare (rate, channels);
        shifter.prepare (rate, channels, deEsser.getDelaySamples(), latency);
        shifter.setListener (this);
        corrector.reset();
        keyDetector.reset();

        tuneFadeStep = (float) (1.0 / juce::jmax (1.0, 0.02 * rate));
        framesHeard = 0;
        key = {};
        tuneMixSettled = false;
        locked = false;
    }

    void process (float* const* channelData, int numChannels, int numSamples, const SignalPath::Settings& settings) noexcept
    {
        const int active = juce::jmin (numChannels, channels);

        if (locked && ! settings.scaleLocked)
        {
            keyDetector.reset();
            key = {};
        }

        locked = settings.scaleLocked;
        lockedMask = settings.lockedMask;

        DeEsser::Settings deEssing;
        deEssing.on = settings.deEsserOn;
        deEssing.amount = settings.deEsserAmount;
        deEssing.softness = settings.deEsserSoftness;
        deEssing.listen = settings.deEsserListen;
        deEsser.setSettings (deEssing);

        correction.speed = settings.tuneSpeed;
        correction.humanize = settings.tuneHumanize;
        correction.amount = settings.tuneAmount;
        chooseScale();

        const float mixTarget = settings.tuneOn ? 1.0f : 0.0f;

        if (! tuneMixSettled)
        {
            tuneMix = mixTarget;
            tuneMixSettled = true;
        }

        for (int i = 0; i < numSamples; ++i)
        {
            float in[PitchShifter::maxChannels] = {}, deEssed[PitchShifter::maxChannels] = {};
            float shifted[PitchShifter::maxChannels] = {}, dry[PitchShifter::maxChannels] = {};
            float mono = 0.0f;

            for (int ch = 0; ch < active; ++ch)
            {
                in[ch] = channelData[ch][i];
                mono += in[ch];
            }

            analyzer.push (mono / (float) active);

            if (analyzer.getFrameCount() != framesHeard)
            {
                framesHeard = analyzer.getFrameCount();
                hearFrame();
            }

            deEsser.process (in, deEssed, active, analyzer.getSibilance(), analyzer.getSibilantFrequencyHz());
            shifter.process (analyzer, deEssed, shifted, dry, active);

            if (tuneMix < mixTarget)
                tuneMix = juce::jmin (mixTarget, tuneMix + tuneFadeStep);
            else if (tuneMix > mixTarget)
                tuneMix = juce::jmax (mixTarget, tuneMix - tuneFadeStep);

            for (int ch = 0; ch < active; ++ch)
                channelData[ch][i] = tuneMix <= 0.0f ? dry[ch]
                                   : tuneMix >= 1.0f ? shifted[ch]
                                                     : dry[ch] + tuneMix * (shifted[ch] - dry[ch]);
        }
    }

    int latency = 0;

private:
    float cycleFound (bool voiced, float midiNote, float seconds) noexcept override
    {
        return std::pow (2.0f, corrector.process (voiced, midiNote, seconds) / 12.0f);
    }

    void chooseScale() noexcept
    {
        correction.mask = locked ? lockedMask
                                 : (key.confidence == KeyDetector::Confidence::sure ? key.mask : scales::allNotes);
        corrector.setSettings (correction);
    }

    void hearFrame() noexcept
    {
        if (locked)
            return;

        const auto frame = analyzer.getFrameAt (analyzer.getNewestFrameTime());
        const float note = frame.frequencyHz > 0.0f ? 69.0f + 12.0f * std::log2 (frame.frequencyHz / 440.0f) : 0.0f;
        keyDetector.push (frame.voiced, note, frame.clarity, (float) (analyzer.getFrameInterval() / rate));

        const auto heard = keyDetector.getEstimate();

        if (heard.confidence != key.confidence || heard.mask != key.mask || heard.tonic != key.tonic || heard.minor != key.minor)
        {
            key = heard;
            chooseScale();
        }
    }

    double rate = 0.0;
    int channels = 0;

    VoiceAnalyzer analyzer;
    DeEsser deEsser;
    PitchShifter shifter;
    PitchCorrector corrector;
    KeyDetector keyDetector;

    PitchCorrector::Settings correction;
    bool locked = false;
    scales::Mask lockedMask = scales::allNotes;
    std::int64_t framesHeard = 0;
    KeyDetector::Estimate key;
    float tuneMix = 1.0f, tuneFadeStep = 0.0f;
    bool tuneMixSettled = false;
};
} // namespace testing
