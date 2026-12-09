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

/** `value` moved towards `target`, by `step` at most. */
float towards (float value, float target, float step) noexcept
{
    return value < target ? juce::jmin (target, value + step) : juce::jmax (target, value - step);
}

/** Raises what the window will read to `strongest`, if that is more. */
void showAtLeast (std::atomic<float>& shown, float strongest) noexcept
{
    float current = shown.load (std::memory_order_relaxed);

    while (strongest > current
           && ! shown.compare_exchange_weak (current, strongest, std::memory_order_relaxed))
    {
    }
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
        && scaleLocked == other.scaleLocked && lockedMask == other.lockedMask
        && popOn == other.popOn && popListen == other.popListen
        && juce::exactlyEqual (popAmount, other.popAmount)
        && mouthOn == other.mouthOn && mouthListen == other.mouthListen
        && juce::exactlyEqual (mouthSensitivity, other.mouthSensitivity)
        && breathOn == other.breathOn && breathListen == other.breathListen
        && juce::exactlyEqual (breathAmount, other.breathAmount)
        && juce::exactlyEqual (breathSensitivity, other.breathSensitivity)
        && voices == other.voices
        && formantOn == other.formantOn
        && juce::exactlyEqual (formantSemitones, other.formantSemitones);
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

    // The cleaners listen at the door and work at the end of the wait, in
    // this order: pops, mouth noises, breaths. The mouth cleaner keeps the
    // sound a moment itself: the wait is that much shorter, and the
    // anti-pop, which stands before it, that much earlier.
    mouth.prepare (rate, channels, foresight);
    mouthDelay = juce::jmin (foresight, mouth.getDelaySamples());
    jassert (mouthDelay == mouth.getDelaySamples());
    antiPop.prepare (rate, channels, foresight - mouthDelay);
    breaths.prepare (rate, channels, foresight);

    for (auto& wait : soundWait)
        wait.prepare (foresight - mouthDelay);

    for (auto& wait : tailWait)
        wait.prepare (tail);

    sibilanceWait.prepare (foresight);
    sibilantHzWait.prepare (foresight, analyzer.getSibilantFrequencyHz());

    shifter.prepare (rate, channels, deEsser.getDelaySamples(), engine);
    shifter.setListener (this);
    stack.prepare (rate, channels > 1);

    tuneFadeStep = (float) (1.0 / juce::jmax (1.0, tuneFadeSeconds * rate));
    formantStep = 12.0f * tuneFadeStep; // an octave in one fade
    pointInterval = juce::jmax (1, (int) std::lround (rate / PitchHistory::pointsPerSecond));

    lateGrains.store (0, std::memory_order_relaxed);
    reset();
}

void SignalPath::reset() noexcept
{
    clock = 0;
    settingsKnown = false;

    analyzer.reset();
    antiPop.reset();
    mouth.reset();
    breaths.reset();
    cleanersSettled = false;
    deEsser.reset();
    shifter.reset();
    corrector.reset();
    stack.reset();
    cycleCorrection = 0.0f;
    engineHold = 0;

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
    popReductionDb.store (0.0f, std::memory_order_relaxed);
    breathReductionDb.store (0.0f, std::memory_order_relaxed);
    mouthClick.store (false, std::memory_order_relaxed);
    sungNote.store (-1.0f, std::memory_order_relaxed);
    targetNote.store (-1.0f, std::memory_order_relaxed);
}

//==============================================================================
// Orders: all three cleaners count time as the path does.
void SignalPath::claim (std::int64_t first, std::int64_t last) noexcept
{
    antiPop.claim (first, last);
    mouth.claim (first, last);
    breaths.claim (first, last);
}

void SignalPath::pop (std::int64_t time, float strength, bool inFull) noexcept
{
    antiPop.orderPop (time, strength, inFull);
}

void SignalPath::click (std::int64_t firstSample, std::int64_t lastSample, float amount, bool underVoice) noexcept
{
    mouth.orderClick (firstSample, lastSample, amount, underVoice);
}

void SignalPath::breath (std::int64_t time, float weight, float underVoiceDb, float aboveRoomDb, bool inFull) noexcept
{
    breaths.orderBreath (time, weight, underVoiceDb, aboveRoomDb, inFull);
}

void SignalPath::voiceHisses (float sibilantHz) noexcept
{
    analyzer.suggestSibilantFrequencyHz (sibilantHz);
}

void SignalPath::setFindings (CleanerFindings* findings) noexcept
{
    antiPop.setFindings (findings);
    mouth.setFindings (findings);
    breaths.setFindings (findings);
}

int SignalPath::getFindingsDelaySamples() const noexcept
{
    return juce::jmax (antiPop.getFindingsDelaySamples(), mouth.getFindingsDelaySamples(), breaths.getFindingsDelaySamples());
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

    AntiPop::Settings pops;
    pops.on = settings.popOn;
    pops.amount = settings.popAmount;
    pops.listen = settings.popListen;
    antiPop.setSettings (pops);

    MouthCleaner::Settings mouthNoises;
    mouthNoises.on = settings.mouthOn;
    mouthNoises.listen = settings.mouthListen;
    mouth.setSettings (mouthNoises);

    BreathControl::Settings breathing;
    breathing.on = settings.breathOn;
    breathing.amount = settings.breathAmount;
    breathing.listen = settings.breathListen;
    breaths.setSettings (breathing);

    // The first settings after a reset: the cleaners start on them, as if
    // they had never been otherwise. Nothing has been heard yet.
    if (! cleanersSettled)
    {
        antiPop.reset();
        mouth.reset();
        breaths.reset();
        cleanersSettled = true;
    }

    correction.speed = settings.tuneSpeed;
    correction.humanize = settings.tuneHumanize;
    correction.amount = settings.tuneAmount;
    chooseScale();

    stack.setSettings (settings.voices);

    formantOn = settings.formantOn;
    formantTarget = formantOn && std::isfinite (settings.formantSemitones)
                        ? juce::jlimit (-12.0f, 12.0f, settings.formantSemitones)
                        : 0.0f;

    // The engine's sound replaces the sound itself when the autotune or the
    // formant is on.
    mixTarget = tuneOn || formantOn ? 1.0f : 0.0f;

    if (! tuneMixSettled)
    {
        tuneMix = mixTarget;
        leadShare = formantOn && ! tuneOn ? 0.0f : 1.0f;
        tuneShare = tuneOn ? 1.0f : 0.0f;
        formantNow = formantTarget;
        shifter.setFormantRatio (std::exp2 (formantNow / 12.0f));
        engineHold = 0;
        tuneMixSettled = true;
    }
}

void SignalPath::steerEngine() noexcept
{
    // Without the formant the voice itself always gets the whole correction,
    // heard or not: the autotune's switch fades between that sound and the
    // sound as it came. With the formant the engine's sound is what is
    // heard either way, and the switch moves the correction instead.
    const float shareTarget = formantOn && ! tuneOn ? 0.0f : 1.0f;
    const float formantBefore = formantNow;

    if (tuneMix <= 0.0f)
    {
        // The engine is not heard: its settings are taken at once, the
        // timbre left alone, and it is not listened to again before every
        // grain laid down the old way has gone out. With no correction to
        // make, the grains go back on their marks: what fades in is the
        // sound itself, and the timbre moves once it is there.
        if (! juce::exactlyEqual (leadShare, shareTarget) || ! juce::exactlyEqual (formantNow, 0.0f))
        {
            if (shareTarget <= 0.0f && leadShare > 0.0f)
                shifter.returnLeadToItsMarks();

            leadShare = shareTarget;
            formantNow = 0.0f;
            engineHold = shifter.getLeadSamplesPending();
        }
    }
    else if (mixTarget > 0.0f)
    {
        // Heard, and staying: everything slides.
        leadShare = towards (leadShare, shareTarget, tuneFadeStep);

        if (tuneMix >= 1.0f)
            formantNow = towards (formantNow, formantTarget, formantStep);
    }
    else
    {
        // Heard, and on its way out: the timbre goes back first.
        formantNow = towards (formantNow, 0.0f, formantStep);
    }

    if (! juce::exactlyEqual (formantNow, formantBefore))
        shifter.setFormantRatio (std::exp2 (formantNow / 12.0f));

    // The extra voices follow the autotune's switch whatever the voice
    // itself does: corrected when it is on, as sung when it is off.
    tuneShare = towards (tuneShare, tuneOn ? 1.0f : 0.0f, tuneFadeStep);

    // Autotune or formant, on or off: a short fade from one sound to the other.
    if (engineHold > 0 && tuneMix <= 0.0f)
        --engineHold;
    else if (tuneMix < mixTarget)
        tuneMix = juce::jmin (mixTarget, tuneMix + tuneFadeStep);
    else if (tuneMix > mixTarget && juce::exactlyEqual (formantNow, 0.0f))
        tuneMix = juce::jmax (mixTarget, tuneMix - tuneFadeStep);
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

    // What a cleaner takes for a noise is decided as the sound comes in,
    // with the settings of now.
    mouth.setSensitivity (settings.mouthSensitivity);
    breaths.setSensitivity (settings.breathSensitivity);

    // What stands at the end of the wait works on the sound of `foresight`
    // ago, with the settings and the analysis of that moment.
    const VoiceView voice (analyzer, foresight);
    std::int64_t then = clock - foresight;
    std::int64_t nextChange = settingsThen.nextChangeAfter (then);
    apply (settingsThen.at (then));

    float strongestReduction = 0.0f, strongestPopReduction = 0.0f, strongestBreathReduction = 0.0f;
    bool erasing = false;

    for (int i = 0; i < numSamples; ++i, ++clock, ++then)
    {
        float waited[PitchShifter::maxChannels] = {}, popped[PitchShifter::maxChannels] = {};
        float in[PitchShifter::maxChannels] = {}, out[PitchShifter::maxChannels] = {};
        float mono = 0.0f;

        for (int ch = 0; ch < active; ++ch)
            mono += channelData[ch][i];

        mono /= (float) active;
        analyzer.push (mono);
        antiPop.hear (mono, analyzer);
        mouth.hear (mono, analyzer);
        breaths.hear (mono, analyzer);

        // In goes the newest sound and what the analysis makes of it; out
        // comes the sound of `foresight` ago, less what the mouth cleaner
        // will keep it.
        for (int ch = 0; ch < active; ++ch)
            waited[ch] = soundWait[(size_t) ch].exchange (channelData[ch][i]);

        const float sibilance = sibilanceWait.exchange (analyzer.getSibilance());
        const float sibilantHz = sibilantHzWait.exchange (analyzer.getSibilantFrequencyHz());

        if (then >= nextChange)
        {
            apply (settingsThen.at (then));
            nextChange = settingsThen.nextChangeAfter (then);
        }

        // Pops, then mouth noises: `in` is the sound of `foresight` ago.
        if (then + mouthDelay >= 0)
        {
            antiPop.process (waited, popped, active, analyzer);
            mouth.process (popped, in, active);
            strongestPopReduction = juce::jmax (strongestPopReduction, antiPop.getReductionDb());
            erasing = erasing || mouth.isErasing();
        }

        // Nothing has come out of the wait yet: the rest has not begun.
        if (then >= 0)
        {
            float breathed[PitchShifter::maxChannels] = {}, deEssed[PitchShifter::maxChannels] = {};
            float shifted[PitchShifter::maxChannels] = {}, dry[PitchShifter::maxChannels] = {};

            breaths.process (in, breathed, active);
            strongestBreathReduction = juce::jmax (strongestBreathReduction, breaths.getReductionDb());

            if (voice.getFrameCount() != framesHeard)
            {
                framesHeard = voice.getFrameCount();
                hearFrame (voice);
            }

            deEsser.process (breathed, deEssed, active, sibilance, sibilantHz);
            strongestReduction = juce::jmax (strongestReduction, deEsser.getReductionDb());

            float extra[2] = {};
            stack.advance (shifter);
            shifter.process (voice, deEssed, shifted, dry, extra, active);
            steerEngine();

            for (int ch = 0; ch < active; ++ch)
            {
                out[ch] = tuneMix <= 0.0f ? dry[ch]
                        : tuneMix >= 1.0f ? shifted[ch]
                                          : dry[ch] + tuneMix * (shifted[ch] - dry[ch]);

                // The harmonies and the doubler, over the voice. Nothing is
                // added where they are silent: not a bit of the voice changes.
                if (! juce::exactlyEqual (extra[ch], 0.0f))
                    out[ch] += extra[ch];
            }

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
    showAtLeast (reductionDb, strongestReduction);
    showAtLeast (popReductionDb, strongestPopReduction);
    showAtLeast (breathReductionDb, strongestBreathReduction);

    if (erasing)
        mouthClick.store (true, std::memory_order_relaxed);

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
    cycleCorrection = corrector.process (voiced, midiNote, seconds);
    return std::pow (2.0f, (leadShare * cycleCorrection) / 12.0f);
}

void SignalPath::extraRatiosFor (bool voiced, float midiNote, float, float* ratios) noexcept
{
    if (! voiced)
        return;

    // The harmonies are counted from the note the autotune aims at, in the
    // scale it follows; the extra voices are corrected as much as the
    // autotune's switch says, whatever the voice itself gets.
    const float aimed = corrector.getTargetNote() >= 0.0f ? corrector.getTargetNote() : midiNote;
    stack.ratiosFor (aimed, correction.mask, std::pow (2.0f, (tuneShare * cycleCorrection) / 12.0f), ratios);
}
