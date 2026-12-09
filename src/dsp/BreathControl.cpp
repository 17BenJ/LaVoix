#include "BreathControl.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <cmath>
#include <limits>

namespace
{
// Listening
constexpr double stepSeconds = 0.002;
constexpr double listenAboveHz = 300.0;      // mains hum and rumble are not breath, and wander by themselves
constexpr double listenDamping[] = { 1.8478, 0.7654 }; // two sections, flat down to the corner

// Applying
constexpr double depthSeconds = 0.010;
constexpr double onSeconds = 0.010;
constexpr double listenSeconds = 0.005;

constexpr std::int64_t never = std::numeric_limits<std::int64_t>::min() / 2;

float towards (float value, float target, float step) noexcept
{
    return value < target ? juce::jmin (target, value + step) : juce::jmax (target, value - step);
}

float between0and1 (float value) noexcept
{
    return std::isfinite (value) ? juce::jlimit (0.0f, 1.0f, value) : 0.0f;
}

std::int64_t floorDivide (std::int64_t value, std::int64_t by) noexcept
{
    return value >= 0 ? value / by : -((-value + by - 1) / by);
}
} // namespace

void BreathControl::HighPass::tune (double rate, double frequencyHz, double k) noexcept
{
    const double g = std::tan (juce::MathConstants<double>::pi * juce::jmin (frequencyHz, 0.45 * rate) / rate);
    a1 = (float) (1.0 / (1.0 + g * (g + k)));
    a2 = (float) (g * a1);
    a3 = (float) (g * a2);
    damping = (float) k;
}

//==============================================================================
void BreathControl::prepare (double newSampleRate, int, int foresightSamples)
{
    sampleRate = newSampleRate;
    foresight = juce::jmax (0, foresightSamples);
    stepLength = juce::jmax (1, (int) std::lround (stepSeconds * sampleRate));

    for (size_t i = 0; i < highPass.size(); ++i)
        highPass[i].tune (sampleRate, listenAboveHz, listenDamping[i]);

    // process() must find a step decided, and the next one too, by the time
    // it plays it: the judge is told how long the sound waits.
    judge.prepare (sampleRate, stepLength, foresight);

    depthStep = 1.0f / (float) juce::jmax (1, (int) std::lround (depthSeconds * sampleRate));
    onStep = 1.0f / (float) juce::jmax (1, (int) std::lround (onSeconds * sampleRate));
    listenStep = 1.0f / (float) juce::jmax (1, (int) std::lround (listenSeconds * sampleRate));

    reset();
}

void BreathControl::reset() noexcept
{
    for (auto& section : highPass)
        section.reset();

    inStep = 0;
    energySum = sibilanceSum = 0.0;
    heard = 0;
    judge.reset();

    depth = settings.amount;
    drop = BreathJudge::dropFor (depth);
    onMix = settings.on ? 1.0f : 0.0f;
    listenMix = settings.on && settings.listen ? 1.0f : 0.0f;
    knotStep = never;
    knotHere = knotNext = 0.0f;
    shownReductionDb = 0.0f;
}

void BreathControl::setSettings (const Settings& newSettings) noexcept
{
    settings = newSettings;
    settings.amount = between0and1 (settings.amount);
}

void BreathControl::setSensitivity (float newSensitivity) noexcept
{
    judge.setSensitivity (newSensitivity);
}

//==============================================================================
void BreathControl::hear (float monoSample, const VoiceAnalyzer& analyzer) noexcept
{
    float sample = monoSample;

    for (auto& section : highPass)
        sample = section.process (sample);

    if (! (std::abs (sample) < 1.0e6f)) // an invalid sample, or one out of all proportion: forget it
    {
        for (auto& section : highPass)
            section.reset();

        sample = 0.0f;
    }

    energySum += (double) sample * sample;
    sibilanceSum += between0and1 (analyzer.getSibilance());
    ++heard;

    if (++inStep < stepLength)
        return;

    const float energy = (float) (energySum / stepLength);
    const float sibilance = (float) (sibilanceSum / stepLength);
    inStep = 0;
    energySum = sibilanceSum = 0.0;

    // Sung: what has a pitch. The analysis knows a little after the fact;
    // that is when a step is told of, with all that the judge is handed.
    judge.push (energy, sibilance, [this, &analyzer] (std::int64_t step)
    {
        const bool pitched = analyzer.getFrameAt (step * stepLength + stepLength / 2).pitched;

        if (findings != nullptr)
            findings->breathStep (step, judge.getEnergy (step), judge.getSibilance (step), pitched);

        return pitched;
    });
}

int BreathControl::getFindingsDelaySamples() const noexcept
{
    // A step is decided once those that follow it have been handed in, and
    // each of those is told of a little after it was heard.
    return (judge.getDecisionDelaySteps() + judge.getSortDelaySteps() + 2) * stepLength;
}

//==============================================================================
/** The reduction decided for the middle of a step, in dB, with Quantité where it is now. */
float BreathControl::knot (std::int64_t index) const noexcept
{
    return BreathJudge::reductionDb (judge.getDecision (index), drop);
}

void BreathControl::process (const float* input, float* output, int numChannels) noexcept
{
    const int channels = juce::jmin (numChannels, maxChannels);

    if (! juce::exactlyEqual (depth, settings.amount))
    {
        depth = towards (depth, settings.amount, depthStep);
        drop = BreathJudge::dropFor (depth);
    }

    onMix = towards (onMix, settings.on ? 1.0f : 0.0f, onStep);
    listenMix = towards (listenMix, settings.on && settings.listen ? 1.0f : 0.0f, listenStep);

    // The sample played now was heard `foresight` ago. Between the middles
    // of two steps, the reduction goes in a straight line.
    const std::int64_t played = heard - 1 - foresight;
    float reduction = 0.0f;

    if (played >= 0)
    {
        const std::int64_t pastFirstMiddle = played - stepLength / 2;
        const std::int64_t index = floorDivide (pastFirstMiddle, stepLength);

        if (index != knotStep || ! juce::exactlyEqual (drop, knotDrop))
        {
            knotHere = knot (index);
            knotNext = knot (index + 1);
            knotStep = index;
            knotDrop = drop;
        }

        if (knotHere > 0.0f || knotNext > 0.0f)
            reduction = knotHere + (knotNext - knotHere) * (float) (pastFirstMiddle - index * stepLength) / (float) stepLength;
    }

    shownReductionDb = reduction * onMix;

    const bool untouched = (juce::exactlyEqual (reduction, 0.0f) || juce::exactlyEqual (onMix, 0.0f))
                        && juce::exactlyEqual (listenMix, 0.0f);
    const float gain = untouched ? 1.0f : std::exp (reduction * -0.115129255f); // 10 ^ (-dB / 20)

    for (int ch = 0; ch < channels; ++ch)
    {
        const float x = input[ch];

        if (untouched)
        {
            output[ch] = x;
            continue;
        }

        const float taken = onMix * (x - x * gain);
        const float left = x - taken;
        output[ch] = left + listenMix * (taken - left);
    }

    for (int ch = channels; ch < numChannels; ++ch)
        output[ch] = input[ch];
}
