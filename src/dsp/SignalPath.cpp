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

bool SignalPath::Settings::operator== (const Settings& other) const noexcept
{
    return deEsserOn == other.deEsserOn && deEsserListen == other.deEsserListen
        && juce::exactlyEqual (deEsserAmount, other.deEsserAmount)
        && juce::exactlyEqual (deEsserSoftness, other.deEsserSoftness)
        && tuneOn == other.tuneOn
        && juce::exactlyEqual (tuneSpeed, other.tuneSpeed)
        && juce::exactlyEqual (tuneHumanize, other.tuneHumanize)
        && juce::exactlyEqual (tuneAmount, other.tuneAmount)
        && scaleLocked == other.scaleLocked && lockedMask == other.lockedMask;
}

void SignalPath::Wait::prepare (int length, float fill)
{
    emptyValue = fill;
    line.assign ((size_t) juce::jmax (0, length), fill);
    position = 0;
}

void SignalPath::Wait::reset() noexcept
{
    std::fill (line.begin(), line.end(), emptyValue);
    position = 0;
}

void SignalPath::prepare (double sampleRate, int numChannels)
{
    rate = sampleRate;
    channels = juce::jlimit (1, PitchShifter::maxChannels, numChannels);
    latency = timing::pluginLatencySamples (rate);

    analyzer.prepare (rate);
    deEsser.prepare (rate, channels);

    // The de-esser and the autotune take their 45 ms at the end. The wait
    // before them is a whole number of analysis frames, so that the
    // analysis of that long ago is exactly what they would have had; the
    // few samples left over are waited after them.
    const int engine = timing::engineLatencySamples (rate);
    const int interval = analyzer.getFrameInterval();
    const int frames = juce::jlimit (0, VoiceAnalyzer::maxViewFrames, (latency - engine) / interval);
    foresight = frames * interval;
    tail = juce::jmax (0, latency - engine - foresight);

    for (auto& wait : soundWait)
        wait.prepare (foresight);

    for (auto& wait : tailWait)
        wait.prepare (tail);

    sibilanceWait.prepare (foresight);
    sibilantHzWait.prepare (foresight, analyzer.getSibilantFrequencyHz());

    shifter.prepare (rate, channels, deEsser.getDelaySamples(), engine);
    shifter.setListener (this);

    tuneFadeStep = (float) (1.0 / juce::jmax (1.0, tuneFadeSeconds * rate));
    pointInterval = juce::jmax (1, (int) std::lround (rate / PitchHistory::pointsPerSecond));

    lateGrains.store (0, std::memory_order_relaxed);
    reset();
}

void SignalPath::reset() noexcept
{
    clock = 0;
    settingsKnown = false;

    analyzer.reset();
    deEsser.reset();
    shifter.reset();
    corrector.reset();

    for (auto& wait : soundWait)
        wait.reset();

    for (auto& wait : tailWait)
        wait.reset();

    sibilanceWait.reset();
    sibilantHzWait.reset();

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
void SignalPath::apply (const Settings& settings) noexcept
{
    // Écoute starts from nothing each time the lock is released.
    if (locked && ! settings.scaleLocked)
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

    mixTarget = tuneOn ? 1.0f : 0.0f;

    if (! tuneMixSettled)
    {
        tuneMix = mixTarget;
        tuneMixSettled = true;
    }
}

void SignalPath::process (float* const* channelData, int numChannels, int numSamples, const Settings& settings) noexcept
{
    const int active = juce::jmin (numChannels, channels);

    if (active <= 0)
        return;

    // The settings of this block belong to the sound that comes in now.
    if (settingsKnown)
        settingsThen.set (clock, settings);
    else
        settingsThen.reset (settings);

    settingsKnown = true;

    // Écoute also starts from nothing each time it is asked to.
    if (restartRequested.exchange (false, std::memory_order_acquire))
        forgetKey();

    // What stands at the end of the wait works on the sound of `foresight`
    // ago, with the settings and the analysis of that moment.
    const VoiceView voice (analyzer, foresight);
    std::int64_t then = clock - foresight;
    std::int64_t nextChange = settingsThen.nextChangeAfter (then);
    apply (settingsThen.at (then));

    float strongestReduction = 0.0f;

    for (int i = 0; i < numSamples; ++i, ++clock, ++then)
    {
        float in[PitchShifter::maxChannels] = {}, out[PitchShifter::maxChannels] = {};
        float mono = 0.0f;

        for (int ch = 0; ch < active; ++ch)
            mono += channelData[ch][i];

        analyzer.push (mono / (float) active);

        // In goes the newest sound and what the analysis makes of it; out
        // comes the sound of `foresight` ago.
        for (int ch = 0; ch < active; ++ch)
            in[ch] = soundWait[(size_t) ch].exchange (channelData[ch][i]);

        const float sibilance = sibilanceWait.exchange (analyzer.getSibilance());
        const float sibilantHz = sibilantHzWait.exchange (analyzer.getSibilantFrequencyHz());

        // Nothing has come out of the wait yet: the rest has not begun.
        if (then >= 0)
        {
            if (then >= nextChange)
            {
                apply (settingsThen.at (then));
                nextChange = settingsThen.nextChangeAfter (then);
            }

            float deEssed[PitchShifter::maxChannels] = {};
            float shifted[PitchShifter::maxChannels] = {}, dry[PitchShifter::maxChannels] = {};

            if (voice.getFrameCount() != framesHeard)
            {
                framesHeard = voice.getFrameCount();
                hearFrame (voice);
            }

            deEsser.process (in, deEssed, active, sibilance, sibilantHz);
            strongestReduction = juce::jmax (strongestReduction, deEsser.getReductionDb());

            shifter.process (voice, deEssed, shifted, dry, active);

            // Autotune on or off: a short fade from one sound to the other.
            if (tuneMix < mixTarget)
                tuneMix = juce::jmin (mixTarget, tuneMix + tuneFadeStep);
            else if (tuneMix > mixTarget)
                tuneMix = juce::jmax (mixTarget, tuneMix - tuneFadeStep);

            for (int ch = 0; ch < active; ++ch)
                out[ch] = tuneMix <= 0.0f ? dry[ch]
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

        for (int ch = 0; ch < active; ++ch)
            channelData[ch][i] = tailWait[(size_t) ch].exchange (out[ch]);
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

void SignalPath::hearFrame (const VoiceView& voice) noexcept
{
    if (locked)
        return; // the scale is chosen: nothing to learn

    const auto frame = voice.getFrameAt (voice.getNewestFrameTime());
    const float note = frame.frequencyHz > 0.0f ? 69.0f + 12.0f * std::log2 (frame.frequencyHz / 440.0f) : 0.0f;
    keyDetector.push (frame.voiced, note, frame.clarity, (float) (voice.getFrameInterval() / rate));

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
