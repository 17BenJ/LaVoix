#include "VoiceAnalyzer.h"

#include "Timing.h"

#include <juce_core/juce_core.h>

#include <cmath>

namespace
{
constexpr double framesPerSecond = 375.0;
constexpr double rumbleHz = 45.0;

// Sibilance. What gives an "s" away is how much of the sound sits high up,
// not how loud it is. Above 4.5 kHz a sung vowel has next to nothing (a few
// percent of its energy for the brightest voice, under 10 % for a raw
// sawtooth), a consonant nearly everything, and a consonant sounding over a
// held vowel as loud as itself about a third.
constexpr double hissHz = 4500.0;
constexpr double envelopeSeconds = 0.003;
constexpr float shareLow = 0.10f;            // share of high energy where an "s" begins…
constexpr float shareHigh = 0.30f;           // …and where it is certain
constexpr double persistenceSeconds = 0.001;  // a click is all high frequencies too, but does not last
constexpr double voiceLevelReleaseSeconds = 5.0;
constexpr float gateOpenDb = -40.0f;         // relative to the recent level of the voice
constexpr float gateWidthDb = 10.0f;
constexpr float silenceEnergy = 1.0e-10f;    // -100 dB

// The background. A hiss that is always there (a preamp, a room) is all
// high frequencies too. What tells it from an "s" is that it lasts: the
// floor is the least the high band has held lately, and only what stands
// clear of it is a consonant.
constexpr double steadySeconds = 0.05;        // over which the high band is averaged for the floor
constexpr double floorRiseDbPerSecond = 12.0; // how fast the floor comes up to a hiss that stays
constexpr float floorClearDb = 6.0f;          // this far above the floor an "s" begins…
constexpr float floorWidthDb = 6.0f;          // …and this much further it is certain
constexpr float lowestFloor = 1.0e-9f;        // -90 dB
constexpr double crossingMemorySeconds = 0.25;
constexpr double crossingMinimumSeconds = 0.02;
constexpr float minSibilantHz = 4000.0f, maxSibilantHz = 10000.0f;

/** Floor of numerator / denominator, for a positive denominator. */
std::int64_t floorDivide (std::int64_t numerator, std::int64_t denominator) noexcept
{
    const auto quotient = numerator / denominator;
    return (numerator % denominator != 0 && numerator < 0) ? quotient - 1 : quotient;
}
} // namespace

void VoiceAnalyzer::Biquad::setHighPass (double rate, double frequencyHz, double q) noexcept
{
    const double w = juce::MathConstants<double>::twoPi * frequencyHz / rate;
    const double cosine = std::cos (w);
    const double alpha = std::sin (w) / (2.0 * q);
    const double a0 = 1.0 + alpha;

    b0 = (float) ((1.0 + cosine) * 0.5 / a0);
    b1 = (float) (-(1.0 + cosine) / a0);
    b2 = b0;
    a1 = (float) (-2.0 * cosine / a0);
    a2 = (float) ((1.0 - alpha) / a0);
}

void VoiceAnalyzer::prepare (double rate)
{
    sampleRate = rate;

    decimator.prepare (rate);
    decimation = decimator.getFactor();
    jassert (decimator.getDelaySamples() == filterDelay * decimation);

    const double slowRate = decimator.getOutputRate();
    rumbleFilter.setHighPass (slowRate, rumbleHz, 0.7071);

    detector.prepare (slowRate);
    windowSize = detector.getWindowSize();
    jassert (windowSize < visibleDecimated);
    window.assign ((size_t) windowSize, 0.0f);
    frameHop = juce::jmax (1, (int) std::lround (slowRate / framesPerSecond));
    frameInterval = frameHop * decimation;

    // Room for what can be asked for now, and for what could maxViewFrames ago.
    const int memory = juce::nextPowerOfTwo (visibleDecimated + maxViewFrames * frameHop);
    decimated.assign ((size_t) memory, 0.0f);
    decimatedMask = memory - 1;

    // Sibilants need room above 4.5 kHz; a very low sample rate has none.
    sibilanceAvailable = rate * 0.45 > hissHz;

    if (sibilanceAvailable)
    {
        // Two sections make a fourth-order Butterworth high-pass.
        hissFilterA.setHighPass (rate, hissHz, 0.5412);
        hissFilterB.setHighPass (rate, hissHz, 1.3066);
    }

    envelopeCoefficient = (float) (1.0 - std::exp (-1.0 / (envelopeSeconds * rate)));
    steadyCoefficient = (float) (1.0 - std::exp (-1.0 / (steadySeconds * rate)));
    floorRise = (float) std::pow (10.0, floorRiseDbPerSecond / (10.0 * rate));
    levelRelease = (float) std::exp (-1.0 / (voiceLevelReleaseSeconds * rate));
    crossingDecay = (float) std::exp (-1.0 / (crossingMemorySeconds * rate));
    persistenceSamples = juce::jmax (1, (int) std::lround (persistenceSeconds * rate));

    reset();
}

void VoiceAnalyzer::reset() noexcept
{
    sampleCount = 0;

    decimator.reset();
    rumbleFilter.reset();
    std::fill (decimated.begin(), decimated.end(), 0.0f);
    decimatedCount = 0;

    frames.fill ({});
    frameCount = 0;
    untilNextFrame = frameHop;

    hissFilterA.reset();
    hissFilterB.reset();
    hissEnergy = totalEnergy = voiceLevel = 0.0f;
    steadyHiss = 0.0f;
    hissFloor = lowestFloor;
    lastHiss = 0.0f;
    persistence = 0;
    crossings = crossingTime = 0.0f;
    sibilance = 0.0f;
    sibilantHz = defaultSibilantHz;
    sibilantLearnt = false;
}

void VoiceAnalyzer::suggestSibilantFrequencyHz (float frequencyHz) noexcept
{
    if (sibilantLearnt || ! (frequencyHz > 0.0f) || ! std::isfinite (frequencyHz))
        return;

    sibilantHz = juce::jlimit (minSibilantHz, maxSibilantHz, frequencyHz);
}

void VoiceAnalyzer::push (float sample) noexcept
{
    ++sampleCount;
    followSibilance (sample);

    float slow = 0.0f;

    if (! decimator.push (sample, slow))
        return;

    decimated[(size_t) (decimatedCount & decimatedMask)] = rumbleFilter.process (slow);
    ++decimatedCount;

    if (--untilNextFrame == 0)
    {
        untilNextFrame = frameHop;
        analyseFrame();
    }
}

void VoiceAnalyzer::analyseFrame() noexcept
{
    // The newest windowSize reduced-rate samples, oldest first.
    const std::int64_t first = decimatedCount - windowSize;
    double energy = 0.0;

    for (int i = 0; i < windowSize; ++i)
    {
        const std::int64_t position = first + i;
        const float value = position >= 0 ? decimated[(size_t) (position & decimatedMask)] : 0.0f;
        window[(size_t) i] = value;
        energy += (double) value * value;
    }

    const VoiceFrame& previous = frames[(size_t) ((frameCount - 1) & (frameMemory - 1))];
    const float previousHz = frameCount > 0 && previous.voiced ? previous.frequencyHz : 0.0f;
    const auto found = detector.analyse (window.data(), previousHz);

    VoiceFrame frame;
    frame.frequencyHz = found.frequencyHz;
    frame.clarity = found.clarity;
    frame.levelDb = energy > 0.0 ? juce::jmax (-120.0f, (float) (10.0 * std::log10 (energy / windowSize))) : -120.0f;
    frame.pitched = found.clarity >= voicedClarity
                 && frame.levelDb >= pitchedLevelDb
                 && found.frequencyHz >= (float) timing::minPitchHz
                 && found.frequencyHz <= (float) timing::maxPitchHz;
    frame.voiced = frame.pitched && frame.levelDb >= voicedLevelDb;

    frames[(size_t) (frameCount & (frameMemory - 1))] = frame;
    ++frameCount;
}

std::int64_t VoiceAnalyzer::frameTime (std::int64_t frameIndex) const noexcept
{
    // Frame k ends on reduced-rate sample (k + 1) × frameHop - 1; its centre
    // is half a window earlier, and the filter delay comes off as well.
    const std::int64_t lastSample = (frameIndex + 1) * frameHop - 1 - filterDelay;
    return floorDivide ((2 * lastSample - (windowSize - 1)) * decimation, 2);
}

std::int64_t VoiceAnalyzer::newestFrameTime (std::int64_t count) const noexcept
{
    return count > 0 ? frameTime (count - 1) : std::numeric_limits<std::int64_t>::min() / 4;
}

VoiceFrame VoiceAnalyzer::frameAt (std::int64_t inputTime, int framesAgo) const noexcept
{
    // The frames there were `framesAgo` ago.
    const std::int64_t count = frameCount - framesAgo;

    if (count <= 0)
        return {};

    // Limit the request first so that the arithmetic below cannot overflow.
    const std::int64_t newest = count - 1;
    const std::int64_t oldest = juce::jmax ((std::int64_t) 0, count - visibleFrames);
    const std::int64_t time = juce::jlimit (frameTime (oldest), frameTime (newest), inputTime);

    const std::int64_t nearest = floorDivide (2 * (time - frameTime (0)) + frameInterval, 2 * (std::int64_t) frameInterval);
    return frames[(size_t) (juce::jlimit (oldest, newest, nearest) & (frameMemory - 1))];
}

float VoiceAnalyzer::decimatedAt (std::int64_t index, int decimatedAgo) const noexcept
{
    // The reduced-rate samples there were `decimatedAgo` ago.
    const std::int64_t count = decimatedCount - decimatedAgo;
    const std::int64_t position = index + filterDelay;

    if (position < 0 || position >= count || position < count - visibleDecimated)
        return 0.0f;

    return decimated[(size_t) (position & decimatedMask)];
}

//==============================================================================
VoiceView::VoiceView (const VoiceAnalyzer& analyzerToRead, int samplesAgo) noexcept
    : analyzer (analyzerToRead)
{
    if (samplesAgo > 0)
    {
        const int interval = analyzer.getFrameInterval();
        jassert (interval > 0 && samplesAgo % interval == 0);
        framesAgo = juce::jmin (samplesAgo / juce::jmax (1, interval), VoiceAnalyzer::maxViewFrames);
        jassert (framesAgo * interval == samplesAgo); // no further back than maxViewFrames
        decimatedAgo = framesAgo * analyzer.frameHop;
    }
}

std::int64_t VoiceView::getNewestFrameTime() const noexcept
{
    return analyzer.newestFrameTime (getFrameCount());
}

std::int64_t VoiceView::getNewestDecimatedIndex() const noexcept
{
    return juce::jmax ((std::int64_t) 0, analyzer.decimatedCount - decimatedAgo) - 1 - VoiceAnalyzer::filterDelay;
}

void VoiceAnalyzer::followSibilance (float sample) noexcept
{
    if (! sibilanceAvailable)
        return;

    const float hiss = hissFilterB.process (hissFilterA.process (sample));
    hissEnergy += (hiss * hiss - hissEnergy) * envelopeCoefficient;
    totalEnergy += (sample * sample - totalEnergy) * envelopeCoefficient;

    // The recent level of the voice: jumps up with it, sinks slowly.
    voiceLevel = juce::jmax (totalEnergy, voiceLevel * levelRelease);

    // The floor follows the high band down at once, and up slowly. During
    // a sung note it does not come up at all: however long the note is
    // held, its own brightness is not the background, and the "s" that
    // ends it must still stand clear.
    steadyHiss += (hiss * hiss - steadyHiss) * steadyCoefficient;

    const bool singing = frameCount > 0 && frames[(size_t) ((frameCount - 1) & (frameMemory - 1))].voiced;

    if (! singing)
        hissFloor *= floorRise;

    hissFloor = juce::jmax (lowestFloor, juce::jmin (hissFloor, steadyHiss));

    const bool crossed = (hiss >= 0.0f) != (lastHiss >= 0.0f);
    lastHiss = hiss;

    if (totalEnergy < silenceEnergy)
    {
        sibilance = 0.0f;
        persistence = 0;
        return;
    }

    const float share = hissEnergy / totalEnergy;
    float index = juce::jlimit (0.0f, 1.0f, (share - shareLow) / (shareHigh - shareLow));

    if (index > 0.0f)
    {
        // Far below the voice it is background hiss, not a consonant.
        const float relativeDb = 10.0f * std::log10 (totalEnergy / voiceLevel);
        index *= juce::jlimit (0.0f, 1.0f, (relativeDb - (gateOpenDb - gateWidthDb)) / gateWidthDb);

        // So is a hiss no stronger than the one that is always there.
        const float aboveFloorDb = 10.0f * std::log10 (hissEnergy / hissFloor);
        index *= juce::jlimit (0.0f, 1.0f, (aboveFloorDb - floorClearDb) / floorWidthDb);
    }

    // Only what lasts is a consonant: a click is over within a few samples.
    persistence = index > 0.0f ? juce::jmin (persistence + 1, persistenceSamples) : 0;
    sibilance = persistence >= persistenceSamples ? index : 0.0f;

    if (sibilance > 0.5f)
    {
        // Count how often the hiss changes sign: that gives its frequency.
        crossings = crossings * crossingDecay + (crossed ? 1.0f : 0.0f);
        crossingTime = crossingTime * crossingDecay + 1.0f;

        if (crossingTime >= (float) (crossingMinimumSeconds * sampleRate))
        {
            sibilantHz = juce::jlimit (minSibilantHz, maxSibilantHz,
                                       0.5f * (float) sampleRate * crossings / crossingTime);
            sibilantLearnt = true;
        }
    }
}
