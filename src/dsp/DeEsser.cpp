#include "DeEsser.h"

#include "Timing.h"

#include <juce_core/juce_core.h>

#include <cmath>

namespace
{
constexpr float bellQ = 0.8f;              // wide: an "s" covers more than an octave
constexpr float bellDamping = 1.0f / bellQ;
constexpr float silentDb = 0.01f;          // below this the reduction is over
constexpr double offReleaseSeconds = 0.005;
constexpr double listenFadeSeconds = 0.005;
constexpr float decibelsToNepers = 0.11512925f; // ln (10) / 20

float onePole (double seconds, double sampleRate) noexcept
{
    return (float) (1.0 - std::exp (-1.0 / (seconds * sampleRate)));
}
} // namespace

void DeEsser::prepare (double rate, int numChannels)
{
    jassert (numChannels >= 1 && numChannels <= maxChannels);
    juce::ignoreUnused (numChannels);

    sampleRate = rate;
    delaySamples = timing::deEsserLookaheadSamples (rate);

    for (auto& line : delayed)
        line.assign ((size_t) juce::jmax (1, delaySamples), 0.0f);

    held.assign ((size_t) delaySamples + 2, {});
    releaseWhenOff = onePole (offReleaseSeconds, rate);
    listenStep = (float) (1.0 / (listenFadeSeconds * rate));

    centreHz = 0.0f;
    tune (6500.0f);
    setSettings (settings);
    reset();
}

void DeEsser::reset() noexcept
{
    for (auto& line : delayed)
        std::fill (line.begin(), line.end(), 0.0f);

    for (auto& band : bands)
        band.reset();

    delayPosition = 0;
    heldFirst = heldCount = 0;
    time = 0;
    reductionDb = 0.0f;
    listenMix = settings.on && settings.listen ? 1.0f : 0.0f;
}

void DeEsser::setSettings (const Settings& newSettings) noexcept
{
    settings = newSettings;
    settings.amount = juce::jlimit (0.0f, 1.0f, settings.amount);
    settings.softness = juce::jlimit (0.0f, 1.0f, settings.softness);

    const float softness = settings.softness;
    thresholdLow = 0.35f * (1.0f - softness);
    thresholdHigh = 0.65f + 0.35f * softness;
    attack = onePole (0.001 + 0.002 * softness, sampleRate);
    release = onePole (0.025 + 0.100 * softness, sampleRate);
}

void DeEsser::tune (float newCentreHz) noexcept
{
    newCentreHz = juce::jlimit (20.0f, (float) (0.45 * sampleRate), newCentreHz);

    if (std::abs (newCentreHz - centreHz) < 1.0f)
        return;

    centreHz = newCentreHz;
    const float g = std::tan (juce::MathConstants<float>::pi * centreHz / (float) sampleRate);
    a1 = 1.0f / (1.0f + g * (g + bellDamping));
    a2 = g * a1;
    a3 = g * a2;
}

float DeEsser::holdHighest (float target) noexcept
{
    const int capacity = (int) held.size();

    // Whatever is older and no higher will never be the highest again.
    while (heldCount > 0 && held[(size_t) ((heldFirst + heldCount - 1) % capacity)].value <= target)
        --heldCount;

    held[(size_t) ((heldFirst + heldCount) % capacity)] = { target, time };
    ++heldCount;

    if (held[(size_t) heldFirst].time < time - delaySamples)
    {
        heldFirst = (heldFirst + 1) % capacity;
        --heldCount;
    }

    ++time;
    return held[(size_t) heldFirst].value;
}

void DeEsser::process (const float* input, float* output, int numChannels, float sibilance, float sibilantHz) noexcept
{
    // How much to take off for a sound this sibilant.
    float target = 0.0f;

    if (settings.on && sibilance > thresholdLow)
    {
        const float t = juce::jmin (1.0f, (sibilance - thresholdLow) / (thresholdHigh - thresholdLow));
        target = maxReductionDb * settings.amount * t * t * (3.0f - 2.0f * t);
    }

    // The sound leaving now went in delaySamples ago: keeping the highest
    // target since then puts the reduction in place before an "s" and holds
    // it until the "s" is through.
    const float wanted = holdHighest (target);

    if (wanted > reductionDb)
        reductionDb += (wanted - reductionDb) * attack;
    else
        reductionDb += (wanted - reductionDb) * (settings.on ? release : releaseWhenOff);

    if (wanted <= 0.0f && reductionDb < silentDb)
        reductionDb = 0.0f;

    const float removed = reductionDb > 0.0f ? 1.0f - std::exp (-reductionDb * decibelsToNepers) : 0.0f;

    tune (sibilantHz);

    const float listenTarget = settings.on && settings.listen ? 1.0f : 0.0f;

    if (listenMix < listenTarget)
        listenMix = juce::jmin (listenTarget, listenMix + listenStep);
    else if (listenMix > listenTarget)
        listenMix = juce::jmax (listenTarget, listenMix - listenStep);

    const bool untouched = juce::exactlyEqual (removed, 0.0f) && juce::exactlyEqual (listenMix, 0.0f);

    for (int ch = 0; ch < numChannels; ++ch)
    {
        auto& line = delayed[(size_t) ch];
        const float sample = delaySamples > 0 ? line[(size_t) delayPosition] : input[ch];
        line[(size_t) delayPosition] = input[ch];

        // The band runs all the time, so that it is ready when needed.
        const float band = bands[(size_t) ch].process (sample, a1, a2, a3, bellDamping);

        if (untouched)
        {
            output[ch] = sample;
            continue;
        }

        const float taken = removed * band;
        const float kept = sample - taken;
        output[ch] = kept + listenMix * (taken - kept);
    }

    if (++delayPosition >= delaySamples)
        delayPosition = 0;
}
