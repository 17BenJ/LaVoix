#include "MouthCleaner.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <cmath>
#include <limits>

namespace
{
// Listening
constexpr double listenAboveHz = 2000.0;
constexpr double envelopeFallSeconds = 0.0005;
constexpr double slotsPerSecond = 8000.0;
constexpr int slotMemory = 2048;          // a quarter of a second at least
constexpr std::int64_t never = std::numeric_limits<std::int64_t>::min() / 2;
constexpr double hindsightSeconds = 0.110; // a click is judged once what follows it has been seen
constexpr double localSeconds = 0.001;     // a spike is the highest point of the millisecond on either side
constexpr float extentShare = 0.25f;       // a spike lasts as long as the sound stays above this share of its top
constexpr double shortestLimitSeconds = 0.004; // the longest spike taken for a click, at the lowest Sensibilité...
constexpr double longestLimitSeconds = 0.020;  // ...and at the highest
constexpr double guardSeconds = 0.002;     // left out on either side: the spike's own tail
constexpr double nearSeconds = 0.015;      // what a click must stand out from, on either side
constexpr float strictestRatio = 6.0f;     // how far above its surroundings, at the lowest Sensibilité...
constexpr float loosestRatio = 2.0f;       // ...and at the highest
constexpr double farSeconds = 0.060;       // two spikes like it this close: a creaky voice, not clicks
constexpr float alikeShare = 0.5f;
constexpr float quietestSpike = 1.0e-5f;   // -100 dBFS: below, nothing is looked at
constexpr float deepestCut = 0.97f;        // 30 dB

// A consonant: a spike followed by a note that starts
constexpr double beforeNoteSeconds = 0.030;
constexpr double noteStartsFirstSeconds = 0.005;
constexpr double noteStartsLastSeconds = 0.080;
constexpr float noteStartsDb = 6.0f;
constexpr double sungAroundSeconds = 0.030;

// A consonant too: a spike after the voice has stopped, the end of a word
constexpr double wordEndLongestSeconds = 0.250;  // how long after the voice, at the lowest Sensibilité...
constexpr double wordEndShortestSeconds = 0.060; // ...and at the highest

// Erasing
constexpr double keptSeconds = 0.002;
constexpr double lowBelowHz = 1400.0; // the high part starts around here
constexpr double beforeSeconds = 0.0005;
constexpr double afterSeconds = 0.001;
constexpr double edgeSeconds = 0.0005;
constexpr double onSeconds = 0.010;
constexpr double listenSeconds = 0.005;

float towards (float value, float target, float step) noexcept
{
    return value < target ? juce::jmin (target, value + step) : juce::jmax (target, value - step);
}
} // namespace

void MouthCleaner::HighPass::tune (double rate, double frequencyHz) noexcept
{
    const double g = std::tan (juce::MathConstants<double>::pi * juce::jmin (frequencyHz, 0.45 * rate) / rate);
    const double k = juce::MathConstants<double>::sqrt2; // no bump
    a1 = (float) (1.0 / (1.0 + g * (g + k)));
    a2 = (float) (g * a1);
    a3 = (float) (g * a2);
    damping = (float) k;
}

int MouthCleaner::slotsIn (double seconds) const noexcept
{
    return juce::jmax (1, (int) std::lround (seconds * sampleRate / slotLength));
}

void MouthCleaner::prepare (double newSampleRate, int, int foresightSamples)
{
    sampleRate = newSampleRate;
    foresight = juce::jmax (0, foresightSamples);

    // Erasing: a symmetric low-pass, read around the sample given back.
    delaySamples = juce::jmin (foresight, juce::jmax (1, (int) std::lround (keptSeconds * sampleRate)));
    keptLength = 2 * delaySamples + 1;

    for (auto& channel : kept)
        channel.assign ((size_t) (2 * keptLength), 0.0f);

    lowTaps.resize ((size_t) keptLength);
    const double turn = 2.0 * juce::jmin (lowBelowHz, 0.45 * sampleRate) / sampleRate;
    double sum = 0.0;

    for (int i = 0; i < keptLength; ++i)
    {
        const double x = juce::MathConstants<double>::pi * turn * (i - delaySamples);
        const double window = 0.54 - 0.46 * std::cos (juce::MathConstants<double>::twoPi * i / (keptLength - 1));
        const double tap = (i == delaySamples ? 1.0 : std::sin (x) / x) * window;
        lowTaps[(size_t) i] = (float) tap;
        sum += tap;
    }

    for (auto& tap : lowTaps)
        tap = (float) (tap / sum);

    // Listening
    highPass.tune (sampleRate, listenAboveHz);
    envelopeFall = (float) std::exp (-1.0 / (envelopeFallSeconds * sampleRate));
    slotLength = juce::jmax (1, (int) std::ceil (sampleRate / slotsPerSecond));
    slots.assign ((size_t) slotMemory, 0.0f);
    slotSensitivities.assign ((size_t) slotMemory, 0.0f);

    localSlots = slotsIn (localSeconds);
    guardSlots = slotsIn (guardSeconds);
    nearSlots = slotsIn (nearSeconds);
    farSlots = slotsIn (farSeconds);

    beforeSamples = (int) std::lround (beforeSeconds * sampleRate);
    afterSamples = (int) std::lround (afterSeconds * sampleRate);
    edgeSamples = juce::jmax (1, (int) std::lround (edgeSeconds * sampleRate));

    frameBefore = (int) std::lround (beforeNoteSeconds * sampleRate);
    frameAfterFirst = (int) std::lround (noteStartsFirstSeconds * sampleRate);
    frameAfterLast = (int) std::lround (noteStartsLastSeconds * sampleRate);
    frameAround = (int) std::lround (sungAroundSeconds * sampleRate);
    frameStep = juce::jmax (1, (int) std::lround (0.0025 * sampleRate));

    // A click is judged `hindsight` after its top, and written from a
    // little before its start: all of it must still be waiting.
    const int earliest = slotsIn (longestLimitSeconds + beforeSeconds + edgeSeconds) + 2;
    hindsight = juce::jmax (0, juce::jmin (slotsIn (hindsightSeconds), foresight / slotLength - earliest));

    everything.prepare (foresight + 1);
    highOnly.prepare (foresight + 1);

    onStep = 1.0f / (float) juce::jmax (1, (int) std::lround (onSeconds * sampleRate));
    listenStep = 1.0f / (float) juce::jmax (1, (int) std::lround (listenSeconds * sampleRate));

    reset();
}

void MouthCleaner::reset() noexcept
{
    highPass.reset();
    envelope = slotPeak = 0.0f;
    inSlot = 0;
    std::fill (slots.begin(), slots.end(), 0.0f);
    slotCount = 0;

    everything.reset();
    highOnly.reset();

    for (auto& channel : kept)
        std::fill (channel.begin(), channel.end(), 0.0f);

    keptPosition = 0;
    lastVoice = never;
    onMix = settings.on ? 1.0f : 0.0f;
    listenMix = settings.on && settings.listen ? 1.0f : 0.0f;
    erasing = false;
}

void MouthCleaner::setSettings (const Settings& newSettings) noexcept
{
    settings = newSettings;
}

void MouthCleaner::setSensitivity (float newSensitivity) noexcept
{
    sensitivity = std::isfinite (newSensitivity) ? juce::jlimit (0.0f, 1.0f, newSensitivity) : 0.0f;
}

float MouthCleaner::slotAt (std::int64_t index) const noexcept
{
    return index >= 0 && index < slotCount && index >= slotCount - slotMemory ? slots[(size_t) (index & (slotMemory - 1))] : 0.0f;
}

//==============================================================================
void MouthCleaner::hear (float monoSample, const VoiceAnalyzer& analyzer) noexcept
{
    everything.advance();
    highOnly.advance();

    float height = std::abs (highPass.process (monoSample));

    if (! (height < 1.0e10f)) // an invalid sample: forget it
    {
        highPass.reset();
        height = 0.0f;
    }

    // The highest point of each slot, with a short tail so that a click
    // made of several wiggles is one spike.
    envelope = juce::jmax (height, envelope * envelopeFall);
    slotPeak = juce::jmax (slotPeak, envelope);

    if (++inSlot < slotLength)
        return;

    inSlot = 0;
    slots[(size_t) (slotCount & (slotMemory - 1))] = slotPeak;
    slotSensitivities[(size_t) (slotCount & (slotMemory - 1))] = sensitivity;
    slotPeak = 0.0f;
    ++slotCount;

    if (hindsight == 0)
        return;

    // The spot looked at now, and the voice as it was a little before it:
    // later on, that will be too far back to look up.
    const std::int64_t slot = slotCount - 1 - hindsight;
    const std::int64_t earlier = slot * slotLength + slotLength / 2 - frameAround;

    if (analyzer.getFrameAt (earlier).voiced)
        lastVoice = earlier;

    // A spike is judged with the Sensibilité of the moment it was heard,
    // not with that of now: an automation then acts where it was drawn.
    if (slot >= 0)
        if (const float then = slotSensitivities[(size_t) (slot & (slotMemory - 1))]; then > 0.0f)
            examine (slot, then, analyzer);
}

void MouthCleaner::examine (std::int64_t slot, float sensitivityThen, const VoiceAnalyzer& analyzer) noexcept
{
    const float top = slotAt (slot);

    if (top < quietestSpike)
        return;

    // The highest point of its surroundings?
    for (int i = 1; i <= localSlots; ++i)
        if (slotAt (slot - i) >= top || slotAt (slot + i) > top)
            return;

    // How long does it last? Too long, and it is a sound, not a click.
    const int limit = slotsIn (shortestLimitSeconds + sensitivityThen * (longestLimitSeconds - shortestLimitSeconds));
    const float foot = extentShare * top;
    std::int64_t first = slot, last = slot;

    while (slotAt (first - 1) > foot)
        if (slot - --first >= limit || slotAt (first) > top)
            return;

    while (slotAt (last + 1) > foot)
        if (++last - slot >= limit || slotAt (last) > top)
            return;

    if (last - first + 1 > limit)
        return;

    // Does it stand out from what comes before and after? Peaks are compared
    // with peaks: in the high part of a vowel every cycle of the voice is a
    // small spike, and they are all alike.
    float around = 0.0f;

    for (int i = 0; i < nearSlots; ++i)
        around = juce::jmax (around, slotAt (first - 1 - guardSlots - i), slotAt (last + 1 + guardSlots + i));

    const float ratio = top / juce::jmax (around, 1.0e-12f);

    if (ratio < strictestRatio + sensitivityThen * (loosestRatio - strictestRatio))
        return;

    // Two more like it close by: slow, uneven cycles of a creaky voice.
    int alike = 0;
    bool inside = false;

    for (std::int64_t i = first - farSlots; i < first - guardSlots; ++i)
    {
        const bool high = slotAt (i) >= alikeShare * top;
        alike += high && ! inside ? 1 : 0;
        inside = high;
    }

    inside = false;

    for (std::int64_t i = last + guardSlots + 1; i <= last + farSlots; ++i)
    {
        const bool high = slotAt (i) >= alikeShare * top;
        alike += high && ! inside ? 1 : 0;
        inside = high;
    }

    if (alike >= 2)
        return;

    // A note that starts right after it: the consonant that begins a word,
    // or a syllable - the voice was quieter, if only for a moment, before it.
    const std::int64_t topTime = slot * slotLength + slotLength / 2;
    float levelBefore = 0.0f;
    std::int64_t voiceBefore = lastVoice;

    for (int before = frameBefore; before >= frameAfterFirst; before -= frameStep)
    {
        const auto frame = analyzer.getFrameAt (topTime - before);
        levelBefore = juce::jmin (levelBefore, frame.levelDb);

        if (frame.voiced)
            voiceBefore = topTime - before;
    }

    for (int after = frameAfterFirst; after <= frameAfterLast; after += frameStep)
    {
        const auto frame = analyzer.getFrameAt (topTime + after);

        if (frame.voiced && frame.levelDb >= levelBefore + noteStartsDb)
            return;
    }

    // Is the voice still there right after it?
    bool sung = false;

    for (int after = 0; after <= frameAround && ! sung; after += frameStep)
        sung = analyzer.getFrameAt (topTime + after).voiced;

    // The voice has just stopped: the consonant that ends a word.
    const double wordEnd = wordEndLongestSeconds + sensitivityThen * (wordEndShortestSeconds - wordEndLongestSeconds);

    if (! sung && (double) (topTime - voiceBefore) <= wordEnd * sampleRate)
        return;

    // A click. Under a sung note, only the high part goes.
    erase (sung ? highOnly : everything, first, last, juce::jmin (deepestCut, ratio * ratio / (ratio * ratio + 1.0f)));
}

void MouthCleaner::erase (Ahead& where, std::int64_t firstSlot, std::int64_t lastSlot, float amount) noexcept
{
    const std::int64_t start = firstSlot * slotLength - beforeSamples;
    const std::int64_t end = (lastSlot + 1) * slotLength - 1 + afterSamples;

    for (std::int64_t time = start; time <= end; ++time)
        where.raise (time, amount);

    // Rounded edges
    for (int i = 1; i <= edgeSamples; ++i)
    {
        const float share = 0.5f + 0.5f * std::cos (juce::MathConstants<float>::pi * (float) i / (float) (edgeSamples + 1));
        where.raise (start - i, amount * share);
        where.raise (end + i, amount * share);
    }
}

//==============================================================================
void MouthCleaner::process (const float* input, float* output, int numChannels) noexcept
{
    const int channels = juce::jmin (numChannels, maxChannels);

    // The sample given back now was heard `foresight` ago.
    const std::int64_t played = everything.getNow() - foresight;
    const float offEverything = everything.read (played);
    const float offHigh = highOnly.read (played);

    onMix = towards (onMix, settings.on ? 1.0f : 0.0f, onStep);
    listenMix = towards (listenMix, settings.on && settings.listen ? 1.0f : 0.0f, listenStep);

    const bool click = offEverything > 0.0f || offHigh > 0.0f;
    erasing = click && onMix > 0.0f;
    const bool untouched = ! erasing && juce::exactlyEqual (listenMix, 0.0f);

    for (int ch = 0; ch < channels; ++ch)
    {
        auto& line = kept[(size_t) ch];
        line[(size_t) keptPosition] = line[(size_t) (keptPosition + keptLength)] = input[ch];

        // The stretch in order, oldest first; the sample given back is in its middle.
        const float* stretch = line.data() + keptPosition + 1;
        const float x = stretch[delaySamples];

        if (untouched)
        {
            output[ch] = x;
            continue;
        }

        float cleaned = x;

        if (offHigh > 0.0f)
        {
            float low = 0.0f;

            for (int i = 0; i < keptLength; ++i)
                low += lowTaps[(size_t) i] * stretch[i];

            cleaned -= offHigh * (x - low);
        }

        cleaned *= 1.0f - offEverything;

        const float taken = onMix * (x - cleaned);
        const float left = x - taken;
        output[ch] = left + listenMix * (taken - left);
    }

    keptPosition = (keptPosition + 1) % keptLength;

    for (int ch = channels; ch < numChannels; ++ch)
        output[ch] = input[ch];
}
