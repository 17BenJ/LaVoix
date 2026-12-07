#include "SignalPath.h"

#include "Timing.h"

#include <cmath>

namespace
{
// The scale heard, packed in one word so that the window reads it whole.
constexpr std::uint32_t maskBits = 0xFFF;
constexpr int tonicShift = 12, minorShift = 16, confidenceShift = 17;

std::uint32_t pack (const KeyDetector::Estimate& estimate) noexcept
{
    return ((std::uint32_t) estimate.mask & maskBits)
         | ((std::uint32_t) (estimate.tonic & 0xF) << tonicShift)
         | ((std::uint32_t) (estimate.minor ? 1 : 0) << minorShift)
         | ((std::uint32_t) estimate.confidence << confidenceShift);
}

KeyDetector::Estimate unpack (std::uint32_t word) noexcept
{
    KeyDetector::Estimate estimate;
    estimate.mask = (scales::Mask) (word & maskBits);
    estimate.tonic = (int) ((word >> tonicShift) & 0xF);
    estimate.minor = ((word >> minorShift) & 1u) != 0;
    estimate.confidence = (KeyDetector::Confidence) ((word >> confidenceShift) & 0x3);
    return estimate;
}
} // namespace

void SignalPath::prepare (double sampleRate, int numChannels)
{
    rate = sampleRate;
    channels = juce::jlimit (1, PitchShifter::maxChannels, numChannels);
    latency = timing::engineLatencySamples (rate);

    analyzer.prepare (rate);
    deEsser.prepare (rate, channels);
    shifter.prepare (rate, channels, deEsser.getDelaySamples(), latency);
    shifter.setListener (this);

    tuneFadeStep = (float) (1.0 / juce::jmax (1.0, tuneFadeSeconds * rate));
    pointInterval = juce::jmax (1, (int) std::lround (rate / PitchHistory::pointsPerSecond));

    lateGrains.store (0, std::memory_order_relaxed);
    reset();
}

void SignalPath::reset() noexcept
{
    analyzer.reset();
    deEsser.reset();
    shifter.reset();
    corrector.reset();

    framesHeard = 0;
    tuneMixSettled = false;
    untilNextPoint = pointInterval;

    reductionDb.store (0.0f, std::memory_order_relaxed);
    sungNote.store (-1.0f, std::memory_order_relaxed);
    targetNote.store (-1.0f, std::memory_order_relaxed);
}

void SignalPath::restartListening() noexcept
{
    // The audio thread owns the detector and empties it at its next block;
    // the window is told right away.
    restartRequested.store (true, std::memory_order_release);
    publishedKey.store (pack ({}), std::memory_order_relaxed);
}

KeyDetector::Estimate SignalPath::getKeyEstimate() const noexcept
{
    return unpack (publishedKey.load (std::memory_order_relaxed));
}

void SignalPath::forgetKey() noexcept
{
    keyDetector.reset();
    key = {};
    publishKey (key);
}

void SignalPath::publishKey (const KeyDetector::Estimate& estimate) noexcept
{
    publishedKey.store (pack (estimate), std::memory_order_relaxed);
}

void SignalPath::chooseScale() noexcept
{
    // Verrou: the scale chosen. Écoute: the scale heard once it is sure,
    // every semitone until then.
    correction.mask = locked ? lockedMask
                             : (key.confidence == KeyDetector::Confidence::sure ? key.mask : scales::allNotes);
    corrector.setSettings (correction);
}

//==============================================================================
void SignalPath::process (float* const* channelData, int numChannels, int numSamples, const Settings& settings) noexcept
{
    const int active = juce::jmin (numChannels, channels);

    if (active <= 0)
        return;

    // Écoute starts from nothing each time it is asked to, and each time
    // the lock is released.
    const bool restart = restartRequested.exchange (false, std::memory_order_acquire);

    if (restart || (locked && ! settings.scaleLocked))
        forgetKey();

    locked = settings.scaleLocked;
    lockedMask = settings.lockedMask;
    tuneOn = settings.tuneOn;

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

    const float mixTarget = tuneOn ? 1.0f : 0.0f;

    if (! tuneMixSettled)
    {
        tuneMix = mixTarget;
        tuneMixSettled = true;
    }

    float strongestReduction = 0.0f;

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
        strongestReduction = juce::jmax (strongestReduction, deEsser.getReductionDb());

        shifter.process (analyzer, deEssed, shifted, dry, active);

        // Autotune on or off: a short fade from one sound to the other.
        if (tuneMix < mixTarget)
            tuneMix = juce::jmin (mixTarget, tuneMix + tuneFadeStep);
        else if (tuneMix > mixTarget)
            tuneMix = juce::jmax (mixTarget, tuneMix - tuneFadeStep);

        for (int ch = 0; ch < active; ++ch)
            channelData[ch][i] = tuneMix <= 0.0f ? dry[ch]
                               : tuneMix >= 1.0f ? shifted[ch]
                                                 : dry[ch] + tuneMix * (shifted[ch] - dry[ch]);

        if (--untilNextPoint <= 0)
        {
            untilNextPoint = pointInterval;

            PitchPoint point;
            point.sung = corrector.getSungNote();
            point.corrected = tuneOn ? corrector.getCorrectedNote() : -1.0f;
            history.push (point);
        }
    }

    // For the window.
    float shown = reductionDb.load (std::memory_order_relaxed);

    while (strongestReduction > shown
           && ! reductionDb.compare_exchange_weak (shown, strongestReduction, std::memory_order_relaxed))
    {
    }

    sungNote.store (corrector.getSungNote(), std::memory_order_relaxed);
    targetNote.store (tuneOn ? corrector.getTargetNote() : -1.0f, std::memory_order_relaxed);
    lateGrains.store (shifter.getLateGrainCount(), std::memory_order_relaxed);
}

void SignalPath::hearFrame() noexcept
{
    if (locked)
        return; // the scale is chosen: nothing to learn

    const auto frame = analyzer.getFrameAt (analyzer.getNewestFrameTime());
    const float note = frame.frequencyHz > 0.0f ? 69.0f + 12.0f * std::log2 (frame.frequencyHz / 440.0f) : 0.0f;
    keyDetector.push (frame.voiced, note, frame.clarity, (float) (analyzer.getFrameInterval() / rate));

    const auto heard = keyDetector.getEstimate();

    if (heard.confidence != key.confidence || heard.mask != key.mask || heard.tonic != key.tonic || heard.minor != key.minor)
    {
        key = heard;
        publishKey (key);
        chooseScale();
    }
}

float SignalPath::cycleFound (bool voiced, float midiNote, float seconds) noexcept
{
    // The corrector answers in semitones; the shifter wants a ratio.
    return std::pow (2.0f, corrector.process (voiced, midiNote, seconds) / 12.0f);
}
