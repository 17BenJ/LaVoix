#include "AntiPop.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <cmath>

namespace
{
// Listening. A voice does not sing below 58 Hz: what lives under 50 Hz and
// comes in a burst is air on the microphone.
constexpr double deepHz = 50.0;
constexpr double deepQ[4] = { 0.5098, 0.6013, 0.9000, 2.5629 }; // eighth-order, flat
constexpr double seenLateSeconds = 0.036; // what those filters take to answer, at their slowest
constexpr double fastSeconds = 0.008;
constexpr double slowSeconds = 0.150;
constexpr double lingerSeconds = 0.050; // a sound that stops short still counts for this long
constexpr float quietestEnergy = 2.5e-8f; // -76 dBFS: with the 6 dB below, nothing starts under -70
constexpr float burstRiseDb = 6.0f;       // over what was usual: where a burst starts...
constexpr float burstFullDb = 12.0f;      // ...and where it counts in full
constexpr float shareLowDb = -20.0f;      // of everything heard: where the deep part starts to count...
constexpr float shareFullDb = -14.0f;     // ...and counts in full
constexpr float endLowDb = -20.0f;        // under the burst's own peak: over...
constexpr float endFullDb = -14.0f;       // ...and nearly over
constexpr double longestBurstSeconds = 0.150; // past this it is not a pop but a sound that lasts

// Applying
constexpr double leadSeconds = 0.012;
constexpr double openSeconds = 0.003;
constexpr double closeSeconds = 0.040;
constexpr double depthSeconds = 0.010;
constexpr double onSeconds = 0.010;
constexpr double listenSeconds = 0.005;
constexpr double cutoffSeconds = 0.004;
constexpr float openCutoffHz = 300.0f;
constexpr float belowNote = 0.5f; // under a sung note the cut stays below this share of its fundamental
constexpr float surelySungHz = 150.0f; // inside a burst, a lower "note" may be the burst itself
constexpr double frameSeconds = 0.0007;

float toDb (float ratio) noexcept
{
    return 10.0f * std::log10 (ratio);
}

float between (float value, float low, float full) noexcept
{
    return juce::jlimit (0.0f, 1.0f, (value - low) / (full - low));
}

int samplesIn (double seconds, double rate) noexcept
{
    return juce::jmax (1, (int) std::lround (seconds * rate));
}
} // namespace

void AntiPop::LowPass::tune (double rate, double frequencyHz, double q) noexcept
{
    const double g = std::tan (juce::MathConstants<double>::pi * juce::jmin (frequencyHz, 0.45 * rate) / rate);
    const double k = 1.0 / q;
    a1 = 1.0 / (1.0 + g * (g + k));
    a2 = g * a1;
    a3 = g * a2;
}

void AntiPop::prepare (double newSampleRate, int, int foresightSamples)
{
    sampleRate = newSampleRate;
    foresight = juce::jmax (0, foresightSamples);

    for (size_t i = 0; i < depths.size(); ++i)
        depths[i].tune (sampleRate, deepHz, deepQ[i]);

    // The strength found for an instant is known a little later, and must
    // be read a little before: both have to fit in the wait.
    seenLate = juce::jmin (foresight, samplesIn (seenLateSeconds, sampleRate));
    lead = juce::jmin (foresight - seenLate, samplesIn (leadSeconds, sampleRate));
    strengths.prepare (foresight + 1);
    told.prepare (foresight + 1);
    fullDepth = 1.0f - std::pow (10.0f, -maxReductionDb / 40.0f);
    popInterval = samplesIn (0.001, sampleRate);

    fastCoefficient = 1.0f - (float) std::exp (-1.0 / (fastSeconds * sampleRate));
    slowCoefficient = 1.0f - (float) std::exp (-1.0 / (slowSeconds * sampleRate));
    lingerFactor = (float) std::exp (-1.0 / (lingerSeconds * sampleRate));
    longestBurst = samplesIn (longestBurstSeconds, sampleRate);

    openStep = 1.0f / (float) samplesIn (openSeconds, sampleRate);
    closeStep = 1.0f / (float) samplesIn (closeSeconds, sampleRate);
    depthStep = 1.0f / (float) samplesIn (depthSeconds, sampleRate);
    onStep = 1.0f / (float) samplesIn (onSeconds, sampleRate);
    listenStep = 1.0f / (float) samplesIn (listenSeconds, sampleRate);
    cutoffGlide = 1.0f - (float) std::exp (-1.0 / (cutoffSeconds * sampleRate));
    openCutoff = cutoffCoefficient (openCutoffHz);
    frameEvery = samplesIn (frameSeconds, sampleRate);

    setSettings (settings);
    reset();
}

void AntiPop::reset() noexcept
{
    for (auto& filter : depths)
        filter.reset();

    deepEnergy = allEnergy = recentEnergy = usualDeepEnergy = 0.0f;

    bursting = false;
    burstPeak = burstBase = 0.0f;
    burstAge = 0;
    strengths.reset();
    told.reset();
    fullLeft = 0;

    heldStrength = 0.0f;
    holdLeft = 0;
    opening = 0.0f;
    depth = depthTarget;
    onMix = settings.on ? 1.0f : 0.0f;
    listenMix = settings.on && settings.listen ? 1.0f : 0.0f;
    cutoff = cutoffTarget = openCutoff;
    untilFrame = 0;
    first.fill (0.0f);
    second.fill (0.0f);
    gainBelow = 1.0f;
}

void AntiPop::setSettings (const Settings& newSettings) noexcept
{
    settings = newSettings;

    // Each of the two sections takes half of the cut.
    const float amount = std::isfinite (settings.amount) ? juce::jlimit (0.0f, 1.0f, settings.amount) : 0.0f;
    depthTarget = 1.0f - std::pow (10.0f, -maxReductionDb * amount / 40.0f);
}

float AntiPop::getReductionDb() const noexcept
{
    return gainBelow < 1.0f ? juce::jmin (maxReductionDb, -20.0f * std::log10 (gainBelow)) : 0.0f;
}

float AntiPop::towards (float value, float target, float up, float down) noexcept
{
    return value < target ? juce::jmin (target, value + up) : juce::jmax (target, value - down);
}

float AntiPop::cutoffCoefficient (float frequencyHz) const noexcept
{
    return 1.0f - (float) std::exp (-juce::MathConstants<double>::twoPi * frequencyHz / sampleRate);
}

//==============================================================================
void AntiPop::hear (float monoSample, const VoiceAnalyzer&) noexcept
{
    strengths.advance();
    told.advance();

    double deep = monoSample;

    for (auto& filter : depths)
        deep = filter.process (deep);

    deepEnergy += ((float) (deep * deep) - deepEnergy) * fastCoefficient;
    allEnergy += (monoSample * monoSample - allEnergy) * fastCoefficient;

    if (! (deepEnergy >= 0.0f && allEnergy >= 0.0f)) // a NaN came in: start again
    {
        for (auto& filter : depths)
            filter.reset();

        deepEnergy = allEnergy = recentEnergy = 0.0f;
    }

    // The deep part comes out of its filters late. It is measured against
    // everything heard in the last moments: a note that starts or stops
    // short leaves a thud down there, which next to the note is nothing.
    recentEnergy = juce::jmax (allEnergy, recentEnergy * lingerFactor);

    if (! bursting)
    {
        const float usual = juce::jmax (usualDeepEnergy, quietestEnergy);

        if (deepEnergy > 4.0f * usual && deepEnergy > 0.01f * recentEnergy)
        {
            bursting = true;
            burstBase = usual;
            burstPeak = deepEnergy;
            burstAge = 0;
        }
        else
        {
            usualDeepEnergy += (deepEnergy - usualDeepEnergy) * slowCoefficient;
        }
    }

    if (bursting)
    {
        burstPeak = juce::jmax (burstPeak, deepEnergy);

        if (++burstAge > longestBurst || deepEnergy < 0.01f * burstPeak)
        {
            // Over. What is left is the usual from now on, not a new burst.
            bursting = false;
            usualDeepEnergy = deepEnergy;
            return;
        }

        const float strength = between (toDb (burstPeak / burstBase), burstRiseDb, burstFullDb)
                             * between (toDb (deepEnergy / juce::jmax (recentEnergy, 1.0e-30f)), shareLowDb, shareFullDb)
                             * between (toDb (deepEnergy / burstPeak), endLowDb, endFullDb);

        const std::int64_t time = strengths.getNow() - seenLate;
        strengths.raise (time, strength);

        if (findings != nullptr && strength > 0.0f && time >= 0 && time % popInterval == 0)
            findings->popStrength (time, strength);
    }
}

//==============================================================================
void AntiPop::follow (const VoiceAnalyzer& analyzer) noexcept
{
    // The note being sung at the instant now played, if any. A burst of
    // low sound can pass for a low note: while one goes by, only a note
    // well above it is taken for a note.
    const std::int64_t played = strengths.getNow() - foresight;
    const auto frame = analyzer.getFrameAt (analyzer.getSampleCount() - 1 - foresight);
    const Told order = told.read (played);
    const bool inBurst = (order.claimed ? order.strength : strengths.read (played)) > 0.0f;
    const bool sung = frame.voiced && frame.frequencyHz > (inBurst ? surelySungHz : 0.0f);

    cutoffTarget = sung ? cutoffCoefficient (juce::jmin (openCutoffHz, belowNote * frame.frequencyHz)) : openCutoff;
}

void AntiPop::process (const float* input, float* output, int numChannels, const VoiceAnalyzer& analyzer) noexcept
{
    const int channels = juce::jmin (numChannels, maxChannels);
    const std::int64_t played = strengths.getNow() - foresight;

    // The strength found for a little later: the cut opens before the burst
    // and stays until it has gone by. Where somebody else has the say, the
    // strength is the one that was ordered.
    const Told order = told.read (played + lead);
    const float strength = order.claimed ? order.strength : strengths.read (played + lead);

    // Ordered to go in full: as deep as Quantité all the way up, from
    // before the pop to its last sample - unless Quantité says nothing goes.
    if (order.claimed && order.inFull && order.strength > 0.0f)
        fullLeft = lead + 1;
    else if (fullLeft > 0)
        --fullLeft;

    if (strength >= heldStrength)
    {
        heldStrength = strength;
        holdLeft = lead;
    }
    else if (holdLeft > 0)
    {
        --holdLeft;
    }
    else
    {
        heldStrength = strength;
    }

    opening = towards (opening, heldStrength, openStep, closeStep);
    depth = towards (depth, fullLeft > 0 && depthTarget > 0.0f ? fullDepth : depthTarget, depthStep, depthStep);
    onMix = towards (onMix, settings.on ? 1.0f : 0.0f, onStep, onStep);
    listenMix = towards (listenMix, settings.on && settings.listen ? 1.0f : 0.0f, listenStep, listenStep);

    if (--untilFrame <= 0)
    {
        untilFrame = frameEvery;
        follow (analyzer);
    }

    cutoff += (cutoffTarget - cutoff) * cutoffGlide;

    const float k = opening * depth;
    const float kept = 1.0f - k;
    gainBelow = 1.0f - onMix * (1.0f - kept * kept);

    const bool untouched = juce::exactlyEqual (k * onMix, 0.0f) && juce::exactlyEqual (listenMix, 0.0f);

    for (int ch = 0; ch < channels; ++ch)
    {
        // Two gentle shelves in a row: each takes k of what lies below the cutoff.
        const float x = input[ch];
        first[(size_t) ch] += (x - first[(size_t) ch]) * cutoff;
        const float once = x - k * first[(size_t) ch];
        second[(size_t) ch] += (once - second[(size_t) ch]) * cutoff;
        const float twice = once - k * second[(size_t) ch];

        if (! (std::isfinite (first[(size_t) ch]) && std::isfinite (second[(size_t) ch]))) // an invalid sample: forget it
            first[(size_t) ch] = second[(size_t) ch] = 0.0f;

        if (untouched)
        {
            output[ch] = x;
            continue;
        }

        const float taken = onMix * (x - twice);
        const float left = x - taken;
        output[ch] = left + listenMix * (taken - left);
    }

    for (int ch = channels; ch < numChannels; ++ch)
        output[ch] = input[ch];
}

//==============================================================================
void AntiPop::claim (std::int64_t from, std::int64_t to) noexcept
{
    to = juce::jmin (to, told.getNow());

    for (auto time = juce::jmax (from, told.getOldest()); time <= to; ++time)
        told.find (time)->claimed = true;
}

void AntiPop::orderPop (std::int64_t time, float strength, bool inFull) noexcept
{
    if (! (strength > 0.0f) || ! std::isfinite (strength))
        return;

    if (auto* place = told.find (time))
    {
        place->strength = juce::jmin (1.0f, strength);
        place->inFull = inFull;
    }
}
