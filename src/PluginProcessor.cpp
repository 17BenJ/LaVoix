#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "dsp/Timing.h"
#include "music/Scales.h"
#include "params/ParamIDs.h"
#include "params/ParameterLayout.h"
#include "presets/Presets.h"

namespace
{
const juce::Identifier stateType { "LAVOIX" };
const juce::Identifier stateVersionProperty { "stateVersion" };
const juce::Identifier customNotesProperty { "customNotes" };
const juce::Identifier selectedEffectProperty { "selectedEffect" };
const juce::Identifier editorWidthProperty { "editorWidth" };
const juce::Identifier popOnProperty { "popOn" };
const juce::Identifier breathOnProperty { "breathOn" };
const juce::Identifier mouthOnProperty { "mouthOn" };
const juce::Identifier breathSensitivityProperty { "breathSens" };
const juce::Identifier selectedCleanerProperty { "selectedCleaner" };
const juce::Identifier presetProperty { "preset" };
const juce::Identifier modeProperty { "mode" };
const juce::Identifier scanProperty { "scan" };
const juce::Identifier scanChoicesProperty { "scanChoices" };
const juce::Identifier stripSecondsProperty { "stripSeconds" };
const char* const liveModeName = "live";
const char* const scanModeName = "scan";
const juce::Identifier parameterIdProperty { "id" };
const juce::Identifier parameterValueProperty { "value" };

constexpr float largestSaneSample = 100.0f; // +40 dB: beyond this, an upstream plugin has gone wrong
constexpr int lockWatchHz = 20;
constexpr float presetTolerance = 0.001f; // of a setting's range: closer than that, it is the preset's value
constexpr int firstVersionWithVoiceEffects = 3; // harmonies, doubler and formant heard from there on

/** A number a person could have typed: digits, a sign, a decimal point, an exponent. */
bool isReadableNumber (const juce::String& text)
{
    const auto trimmed = text.trim();
    return trimmed.isNotEmpty()
        && trimmed.containsOnly ("0123456789.+-eE")
        && trimmed.containsAnyOf ("0123456789")
        && std::isfinite (trimmed.getDoubleValue());
}
} // namespace

LaVoixProcessor::LaVoixProcessor()
    : juce::AudioProcessor (BusesProperties()
                                .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      state (*this, nullptr, stateType, createParameterLayout())
{
    inGainDb = state.getRawParameterValue (ParamIDs::inGain);
    outGainDb = state.getRawParameterValue (ParamIDs::outGain);

    voice.deEsserOn = state.getRawParameterValue (ParamIDs::deessOn);
    voice.deEsserListen = state.getRawParameterValue (ParamIDs::deessListen);
    voice.deEsserAmount = state.getRawParameterValue (ParamIDs::deessAmount);
    voice.deEsserSoftness = state.getRawParameterValue (ParamIDs::deessSoft);
    voice.tuneOn = state.getRawParameterValue (ParamIDs::tuneOn);
    voice.tuneSpeed = state.getRawParameterValue (ParamIDs::tuneSpeed);
    voice.tuneHumanize = state.getRawParameterValue (ParamIDs::tuneHuman);
    voice.tuneAmount = state.getRawParameterValue (ParamIDs::tuneAmount);
    voice.tuneLock = state.getRawParameterValue (ParamIDs::tuneLock);
    voice.tuneKey = state.getRawParameterValue (ParamIDs::tuneKey);
    voice.tuneScale = state.getRawParameterValue (ParamIDs::tuneScale);
    voice.popAmount = state.getRawParameterValue (ParamIDs::popAmount);
    voice.breathAmount = state.getRawParameterValue (ParamIDs::breathAmount);
    voice.mouthSensitivity = state.getRawParameterValue (ParamIDs::mouthSens);
    voice.harmonyOn = state.getRawParameterValue (ParamIDs::harmOn);
    voice.harmonyInterval = { state.getRawParameterValue (ParamIDs::harm1Int),
                              state.getRawParameterValue (ParamIDs::harm2Int),
                              state.getRawParameterValue (ParamIDs::harm3Int) };
    voice.harmonyLevel = { state.getRawParameterValue (ParamIDs::harm1Lvl),
                           state.getRawParameterValue (ParamIDs::harm2Lvl),
                           state.getRawParameterValue (ParamIDs::harm3Lvl) };
    voice.harmonyWidth = state.getRawParameterValue (ParamIDs::harmWidth);
    voice.doublerOn = state.getRawParameterValue (ParamIDs::dblOn);
    voice.doublerAmount = state.getRawParameterValue (ParamIDs::dblAmount);
    voice.doublerDetune = state.getRawParameterValue (ParamIDs::dblDetune);
    voice.doublerWidth = state.getRawParameterValue (ParamIDs::dblWidth);
    voice.formantOn = state.getRawParameterValue (ParamIDs::fmtOn);
    voice.formantShift = state.getRawParameterValue (ParamIDs::fmtShift);

    // What the cleaners find is told to the Scan mode, which keeps it while
    // it scans; and what it has kept, it tells them when the take comes by.
    signalPath.setFindings (&scanEngine.getFindings());
    scanEngine.setOrders (&signalPath.getOrders());

    startTimerHz (lockWatchHz);
}

LaVoixProcessor::~LaVoixProcessor()
{
    stopTimer();
}

void LaVoixProcessor::prepareToPlay (double sampleRate, int)
{
    signalPath.prepare (sampleRate, juce::jmax (1, getTotalNumOutputChannels()));

    // The analysis looks at the voice before deciding: the host is told how
    // late the sound comes out and lines the track up with the others.
    setLatencySamples (signalPath.getLatencySamples());

    // Start exactly on the current setting: no fade when playback begins.
    for (auto* gain : { &inGain, &outGain })
        gain->reset (sampleRate, gainSmoothingSeconds);

    inGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (inGainDb->load()));
    outGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (outGainDb->load()));

    inputPeakThen.prepare (sampleRate, signalPath.getLatencySamples());
    clock = 0;
    outGainKnown = false;

    scan::CaptureFormat format;
    format.sampleRate = sampleRate;
    format.stepSamples = signalPath.getBreathStepSamples();
    format.foresightSamples = signalPath.getForesightSamples();
    format.popInterval = signalPath.getPopInterval();
    format.findingsDelay = signalPath.getFindingsDelaySamples();
    scanEngine.prepare (sampleRate, format);
    scanSliceSamples = juce::jmax (1, scan::cellSamples (sampleRate) / 2);
}

void LaVoixProcessor::releaseResources()
{
}

bool LaVoixProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto input = layouts.getMainInputChannelSet();
    const auto output = layouts.getMainOutputChannelSet();

    const auto isMonoOrStereo = [] (const juce::AudioChannelSet& set)
    {
        return set == juce::AudioChannelSet::mono() || set == juce::AudioChannelSet::stereo();
    };

    return isMonoOrStereo (input)
        && isMonoOrStereo (output)
        && output.size() >= input.size();
}

void LaVoixProcessor::reset()
{
    signalPath.reset();
    scanEngine.pathWasReset();
    inGain.setCurrentAndTargetValue (inGain.getTargetValue());
    outGain.setCurrentAndTargetValue (outGain.getTargetValue());

    inputPeakThen.reset();
    clock = 0;
    outGainKnown = false;
}

void LaVoixProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    process (buffer, false);
}

void LaVoixProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    process (buffer, true);
}

void LaVoixProcessor::process (juce::AudioBuffer<float>& buffer, bool bypassed) noexcept
{
    juce::ScopedNoDenormals noDenormals;

    // Hosts do not always hand over as many channels as the layout says.
    const int numChannels = juce::jmin (buffer.getNumChannels(), getTotalNumOutputChannels());
    const int inputChannels = juce::jmin (getTotalNumInputChannels(), numChannels);
    const int numSamples = buffer.getNumSamples();

    if (numChannels <= 0)
        return;

    // A sample that is not a number, or absurdly loud, would poison every
    // filter after it for good: it becomes silence.
    for (int ch = 0; ch < inputChannels; ++ch)
    {
        float* samples = buffer.getWritePointer (ch);

        for (int i = 0; i < numSamples; ++i)
            if (! (std::abs (samples[i]) <= largestSaneSample))
                samples[i] = 0.0f;
    }

    // A mono voice on a stereo track: the host only fills the first channel.
    if (inputChannels > 0)
        for (int ch = inputChannels; ch < numChannels; ++ch)
            buffer.copyFrom (ch, 0, buffer, 0, 0, numSamples);

    applyGain (buffer, numChannels, inGain, bypassed ? 1.0f : juce::Decibels::decibelsToGain (inGainDb->load()));

    // The input meter shows the sound when it comes out, like the output meter.
    float inputPeak = 0.0f;

    for (int ch = 0; ch < numChannels; ++ch)
        inputPeak = juce::jmax (inputPeak, buffer.getMagnitude (ch, 0, numSamples));

    inputMeter.pushPeak (inputPeakThen.push (inputPeak, clock, numSamples));

    SignalPath::Settings settings;
    settings.deEsserOn = ! bypassed && voice.deEsserOn->load() > 0.5f;
    settings.deEsserListen = voice.deEsserListen->load() > 0.5f;
    settings.deEsserAmount = 0.01f * voice.deEsserAmount->load();
    settings.deEsserSoftness = 0.01f * voice.deEsserSoftness->load();
    settings.tuneOn = ! bypassed && voice.tuneOn->load() > 0.5f;
    settings.tuneSpeed = 0.01f * voice.tuneSpeed->load();
    settings.tuneHumanize = 0.01f * voice.tuneHumanize->load();
    settings.tuneAmount = 0.01f * voice.tuneAmount->load();
    settings.scaleLocked = voice.tuneLock->load() > 0.5f;
    settings.lockedMask = scales::maskFor (juce::roundToInt (voice.tuneKey->load()),
                                           (scales::Type) juce::roundToInt (voice.tuneScale->load()),
                                           (scales::Mask) getCustomNotes());

    // The Écoute of the cleaners is for the ear, while one works: in what
    // the host renders (an export, a freeze), one left on is not heard.
    const bool forTheEar = ! isNonRealtime();

    settings.popOn = ! bypassed && cleanerOn[(size_t) Cleaner::antiPop].load();
    settings.popListen = forTheEar && cleanerListening[(size_t) Cleaner::antiPop].load();
    settings.popAmount = 0.01f * voice.popAmount->load();
    settings.breathOn = ! bypassed && cleanerOn[(size_t) Cleaner::breaths].load();
    settings.breathListen = forTheEar && cleanerListening[(size_t) Cleaner::breaths].load();
    settings.breathAmount = 0.01f * voice.breathAmount->load();
    settings.breathSensitivity = 0.01f * breathSensitivity.load();
    settings.mouthOn = ! bypassed && cleanerOn[(size_t) Cleaner::mouth].load();
    settings.mouthListen = forTheEar && cleanerListening[(size_t) Cleaner::mouth].load();
    settings.mouthSensitivity = 0.01f * voice.mouthSensitivity->load();

    settings.voices.harmonyOn = ! bypassed && voice.harmonyOn->load() > 0.5f;

    for (size_t i = 0; i < (size_t) VoiceStack::numHarmonies; ++i)
    {
        settings.voices.harmonyInterval[i] = juce::roundToInt (voice.harmonyInterval[i]->load());
        settings.voices.harmonyLevel[i] = 0.01f * voice.harmonyLevel[i]->load();
    }

    settings.voices.harmonyWidth = 0.01f * voice.harmonyWidth->load();
    settings.voices.doublerOn = ! bypassed && voice.doublerOn->load() > 0.5f;
    settings.voices.doublerAmount = 0.01f * voice.doublerAmount->load();
    settings.voices.doublerDetuneCents = voice.doublerDetune->load();
    settings.voices.doublerWidth = 0.01f * voice.doublerWidth->load();
    settings.formantOn = ! bypassed && voice.formantOn->load() > 0.5f;
    settings.formantSemitones = voice.formantShift->load();

    // The Scan mode listens to what goes in, before the path works on it.
    const auto transport = readTransport();
    const scan::Sensitivities sensitivities { settings.mouthSensitivity, settings.breathSensitivity };
    scanEngine.hostBlock (transport, numSamples);

    if (scanEngine.isScanMode() && numChannels <= maxScanChannels)
    {
        // What the scan remembers of the take is told to the cleaners a
        // tenth of a second after the sound came in, and they work on it
        // 40 ms later: the block is taken a few milliseconds at a time, so
        // that nothing is worked on before it was spoken of, however long
        // the host's blocks.
        for (int done = 0; done < numSamples;)
        {
            const int length = juce::jmin (scanSliceSamples, numSamples - done);
            const float* in[maxScanChannels] = {};
            float* out[maxScanChannels] = {};

            for (int ch = 0; ch < numChannels; ++ch)
            {
                in[ch] = buffer.getReadPointer (ch, done);
                out[ch] = buffer.getWritePointer (ch, done);
            }

            auto here = transport;

            if (here.playing && here.hasPosition)
                here.position += done;

            scanEngine.process (in, numChannels, length, signalPath.getInputTime(), here, forTheEar,
                                signalPath.getSibilantFrequencyHz(), sensitivities);
            signalPath.process (out, numChannels, length, settings);
            done += length;
        }
    }
    else
    {
        scanEngine.process (buffer.getArrayOfReadPointers(), numChannels, numSamples, signalPath.getInputTime(), transport,
                            forTheEar, signalPath.getSibilantFrequencyHz(), sensitivities);
        signalPath.process (buffer.getArrayOfWritePointers(), numChannels, numSamples, settings);
    }

    // The output gain set now is for the sound that comes in now: what
    // comes out now gets the gain of when it came in.
    const float outGainNow = bypassed ? 1.0f : juce::Decibels::decibelsToGain (outGainDb->load());

    if (outGainKnown)
        outGainThen.set (clock, outGainNow);
    else
        outGainThen.reset (outGainNow);

    outGainKnown = true;
    applyGain (buffer, numChannels, outGain, outGainThen.at (clock - signalPath.getLatencySamples()));

    for (int ch = 0; ch < numChannels; ++ch)
        outputMeter.push (buffer.getReadPointer (ch), numSamples);

    clock += numSamples;
}

/** Where the host says it is: the position in samples if it gives one, or
    worked out from the seconds if that is all it gives. */
scan::Transport LaVoixProcessor::readTransport() const noexcept
{
    scan::Transport transport;

    if (auto* head = getPlayHead())
    {
        if (const auto position = head->getPosition())
        {
            transport.playing = position->getIsPlaying();

            if (const auto samples = position->getTimeInSamples())
            {
                transport.hasPosition = true;
                transport.position = (std::int64_t) *samples;
            }
            else if (const auto seconds = position->getTimeInSeconds())
            {
                if (std::isfinite (*seconds))
                {
                    transport.hasPosition = true;
                    transport.position = (std::int64_t) std::llround (*seconds * getSampleRate());
                }
            }
        }
    }

    return transport;
}

void LaVoixProcessor::applyGain (juce::AudioBuffer<float>& buffer, int numChannels, SmoothedGain& gain, float target) noexcept
{
    const int numSamples = buffer.getNumSamples();
    gain.setTargetValue (target);

    if (gain.isSmoothing())
    {
        // Glide to the new setting sample by sample so automation never clicks.
        for (int i = 0; i < numSamples; ++i)
        {
            const float value = gain.getNextValue();

            for (int ch = 0; ch < numChannels; ++ch)
                buffer.getWritePointer (ch)[i] *= value;
        }
    }
    else if (const float value = gain.getTargetValue(); ! juce::approximatelyEqual (value, 1.0f))
    {
        for (int ch = 0; ch < numChannels; ++ch)
            buffer.applyGain (ch, 0, numSamples, value);
    }
}

//==============================================================================
float LaVoixProcessor::plainValue (const char* parameterID) const noexcept
{
    return state.getRawParameterValue (parameterID)->load();
}

void LaVoixProcessor::setPlainValue (const char* parameterID, float value)
{
    if (auto* parameter = state.getParameter (parameterID))
    {
        const float normalised = parameter->convertTo0to1 (value);

        if (! juce::approximatelyEqual (parameter->getValue(), normalised))
        {
            parameter->beginChangeGesture();
            parameter->setValueNotifyingHost (normalised);
            parameter->endChangeGesture();
        }
    }
}

void LaVoixProcessor::copyHeardScale()
{
    const auto heard = signalPath.getKeyEstimate();

    if (heard.confidence == KeyDetector::Confidence::none)
        return; // nothing heard yet: the settings stay as they are

    setPlainValue (ParamIDs::tuneKey, (float) heard.tonic);
    setPlainValue (ParamIDs::tuneScale, (float) (int) (heard.minor ? scales::Type::minor : scales::Type::major));
}

void LaVoixProcessor::lockScale (bool copyDetected)
{
    if (copyDetected && plainValue (ParamIDs::tuneLock) <= 0.5f)
        copyHeardScale();

    lockSeen.store (true);
    setPlainValue (ParamIDs::tuneLock, 1.0f);
}

void LaVoixProcessor::restartListening()
{
    signalPath.restartListening();
}

void LaVoixProcessor::timerCallback()
{
    // The lock engaged from outside the window: same copy as the button.
    const bool locked = plainValue (ParamIDs::tuneLock) > 0.5f;

    if (locked && ! lockSeen.load())
        copyHeardScale();

    lockSeen.store (locked);

    scanEngine.tick();

    // A take scanned, or erased: the project has something else to save.
    // The host is told from here - the scan itself changes on other threads.
    if (const auto edits = scanEngine.getScanEdits(); edits != scanEditsSeen)
    {
        scanEditsSeen = edits;
        updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
    }
}

//==============================================================================
void LaVoixProcessor::applyPreset (int index)
{
    const auto& all = presets::all();

    if (index < 0 || index >= (int) all.size())
        return;

    // Every style setting, named by the preset or not: what it does not
    // name goes back to how the plugin is born.
    for (const char* id : presets::styleParameters())
        if (const auto* parameter = state.getParameter (id))
            setPlainValue (id, presets::valueFor (all[(size_t) index], id,
                                                  parameter->convertFrom0to1 (parameter->getDefaultValue())));

    // The name is saved with the project without being a parameter: the
    // host has to be told that the project has changed.
    if (presetIndex.exchange (index) != index)
        updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
}

bool LaVoixProcessor::isPresetModified() const
{
    const auto& preset = presets::all()[(size_t) presetIndex.load()];

    for (const char* id : presets::styleParameters())
    {
        if (const auto* parameter = state.getParameter (id))
        {
            const float given = presets::valueFor (preset, id, parameter->convertFrom0to1 (parameter->getDefaultValue()));

            if (std::abs (parameter->getValue() - parameter->convertTo0to1 (given)) > presetTolerance)
                return true;
        }
    }

    return false;
}

void LaVoixProcessor::setCustomNotes (int mask)
{
    mask &= allNotes;

    // A scale with no note in it would leave the autotune nowhere to go.
    if (mask == 0 || customNotes.exchange (mask) == mask)
        return;

    // These notes are saved with the project but are not a parameter: the
    // host has to be told that the project has changed.
    updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
}

//==============================================================================
bool LaVoixProcessor::isCleanerOn (Cleaner cleaner) const noexcept
{
    return cleaner == Cleaner::deEsser ? plainValue (ParamIDs::deessOn) > 0.5f
                                       : cleanerOn[(size_t) cleaner].load();
}

void LaVoixProcessor::setCleanerOn (Cleaner cleaner, bool on)
{
    if (cleaner == Cleaner::deEsser)
    {
        setPlainValue (ParamIDs::deessOn, on ? 1.0f : 0.0f);
        return;
    }

    // Saved with the project without being a parameter: the host has to be
    // told that the project has changed.
    if (cleanerOn[(size_t) cleaner].exchange (on) != on)
        updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
}

bool LaVoixProcessor::isCleanerListening (Cleaner cleaner) const noexcept
{
    return cleaner == Cleaner::deEsser ? plainValue (ParamIDs::deessListen) > 0.5f
                                       : cleanerListening[(size_t) cleaner].load();
}

void LaVoixProcessor::setCleanerListening (Cleaner cleaner, bool on)
{
    const auto set = [this] (Cleaner which, bool listening)
    {
        if (which == Cleaner::deEsser)
            setPlainValue (ParamIDs::deessListen, listening ? 1.0f : 0.0f);
        else
            cleanerListening[(size_t) which].store (listening);
    };

    // One at a time: with two, one would hear what neither removes.
    if (on)
        for (int other = 0; other < numCleaners; ++other)
            if (other != (int) cleaner)
                set ((Cleaner) other, false);

    set (cleaner, on);
}

void LaVoixProcessor::setBreathSensitivity (float percent)
{
    if (! std::isfinite (percent))
        return;

    const float wanted = juce::jlimit (0.0f, 100.0f, percent);

    if (! juce::exactlyEqual (breathSensitivity.exchange (wanted), wanted))
        updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
}

void LaVoixProcessor::setMode (Mode newMode)
{
    scanEngine.setScanMode (newMode == Mode::scan);

    // Saved with the project without being a parameter: the host is told.
    if (mode.exchange ((int) newMode) != (int) newMode)
        updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
}

void LaVoixProcessor::setStripSeconds (double seconds)
{
    const double wanted = juce::jlimit (minStripSeconds, maxStripSeconds, seconds);

    if (! juce::exactlyEqual (stripSeconds.exchange (wanted), wanted))
        updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
}

void LaVoixProcessor::setSelectedCleaner (int index) noexcept
{
    selectedCleaner.store (juce::jlimit (0, numCleaners - 1, index));
}

void LaVoixProcessor::setMarkChoice (scan::Kind kind, std::int64_t start, scan::Choice choice)
{
    scanEngine.setChoice (kind, start, choice);
}

void LaVoixProcessor::clearMarkChoices()
{
    scanEngine.clearChoices();
}

void LaVoixProcessor::setSelectedEffect (int index) noexcept
{
    selectedEffect.store (juce::jlimit (0, lastEffectIndex, index));
}

void LaVoixProcessor::setEditorWidth (int width) noexcept
{
    editorWidth.store (juce::jlimit (minEditorWidth, maxEditorWidth, width));
}

juce::AudioProcessorEditor* LaVoixProcessor::createEditor()
{
    return new LaVoixEditor (*this);
}

void LaVoixProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto tree = state.copyState();
    tree.setProperty (stateVersionProperty, stateVersion, nullptr);
    tree.setProperty (customNotesProperty, getCustomNotes(), nullptr);
    tree.setProperty (selectedEffectProperty, getSelectedEffect(), nullptr);
    tree.setProperty (editorWidthProperty, getEditorWidth(), nullptr);
    tree.setProperty (popOnProperty, isCleanerOn (Cleaner::antiPop), nullptr);
    tree.setProperty (breathOnProperty, isCleanerOn (Cleaner::breaths), nullptr);
    tree.setProperty (mouthOnProperty, isCleanerOn (Cleaner::mouth), nullptr);
    tree.setProperty (breathSensitivityProperty, getBreathSensitivity(), nullptr);
    tree.setProperty (selectedCleanerProperty, getSelectedCleaner(), nullptr);
    tree.setProperty (presetProperty, juce::String::fromUTF8 (presets::all()[(size_t) getPresetIndex()].name), nullptr);
    tree.setProperty (modeProperty, getMode() == Mode::scan ? scanModeName : liveModeName, nullptr);
    tree.setProperty (stripSecondsProperty, getStripSeconds(), nullptr);

    // The scan goes with the project: no sound, what was found in it.
    // Whether Scanner is pressed, and what the last render was made of, do not.
    const auto scanned = scanEngine.getScan();
    tree.setProperty (scanProperty, scanned->toText(), nullptr);

    // What was decided by hand for its noises, beside it - written only
    // when something was: a version that knows nothing of choices reads
    // the scan all the same.
    if (const auto choices = scanned->choicesToText(); choices.isNotEmpty())
        tree.setProperty (scanChoicesProperty, choices, nullptr);
    else
        tree.removeProperty (scanChoicesProperty, nullptr);

    if (const auto xml = tree.createXml())
        copyXmlToBinary (*xml, destData);
}

void LaVoixProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (data == nullptr || sizeInBytes <= 0)
        return;

    // Anything that is not a LaVoix state (another plugin's data, a damaged
    // project) is ignored: the plugin simply keeps its current settings.
    const auto xml = getXmlFromBinary (data, sizeInBytes);

    if (xml == nullptr || ! xml->hasTagName (stateType))
        return;

    auto tree = juce::ValueTree::fromXml (*xml);

    if (! tree.isValid())
        return;

    const int savedNotes = (int) tree.getProperty (customNotesProperty, allNotes) & allNotes;
    customNotes.store (savedNotes != 0 ? savedNotes : allNotes);
    setSelectedEffect ((int) tree.getProperty (selectedEffectProperty, 0));
    setEditorWidth ((int) tree.getProperty (editorWidthProperty, defaultEditorWidth));

    // The three cleaners that came after the de-esser: a project saved
    // before they existed has none of this, and must sound as it did. They
    // stay off there, and never come back listening.
    cleanerOn[(size_t) Cleaner::antiPop].store ((bool) tree.getProperty (popOnProperty, false));
    cleanerOn[(size_t) Cleaner::breaths].store ((bool) tree.getProperty (breathOnProperty, false));
    cleanerOn[(size_t) Cleaner::mouth].store ((bool) tree.getProperty (mouthOnProperty, false));

    for (auto& listening : cleanerListening)
        listening.store (false);

    const auto savedSensitivity = tree.getProperty (breathSensitivityProperty).toString();
    breathSensitivity.store (isReadableNumber (savedSensitivity)
                                 ? juce::jlimit (0.0f, 100.0f, savedSensitivity.getFloatValue())
                                 : defaultBreathSensitivity);

    const auto savedCleaner = tree.getProperty (selectedCleanerProperty).toString();
    setSelectedCleaner (isReadableNumber (savedCleaner) ? savedCleaner.getIntValue() : 0);

    // The preset, by its name: a project that has none (it was saved before
    // there were presets), or one this version does not know, opens on
    // "Par défaut".
    presetIndex.store (juce::jmax (0, presets::indexOf (tree.getProperty (presetProperty).toString().toRawUTF8())));

    // The mode, by its name too: a project saved before there were modes, or
    // one that names a mode this version does not know, opens in Live.
    mode.store ((int) (tree.getProperty (modeProperty).toString() == scanModeName ? Mode::scan : Mode::live));
    scanEngine.setScanMode (getMode() == Mode::scan);

    const auto savedStrip = tree.getProperty (stripSecondsProperty).toString();
    stripSeconds.store (isReadableNumber (savedStrip) ? juce::jlimit (minStripSeconds, maxStripSeconds, savedStrip.getDoubleValue())
                                                      : defaultStripSeconds);

    // The project's scan takes the place of whatever was scanned, and
    // Scanner is released. A scan that cannot be read - cut short, damaged,
    // written by a later version - is no scan: the rest of the project
    // opens all the same.
    scan::Scan savedScan;
    const auto savedScanText = tree.getProperty (scanProperty).toString();

    if (savedScanText.isNotEmpty() && ! scan::Scan::fromText (savedScanText, savedScan))
        savedScan = {};

    // The choices made by hand come after the scan they belong to. One
    // that cannot be read, or whose noise is not in the scan, is no choice.
    const auto savedChoices = tree.getProperty (scanChoicesProperty).toString();

    if (savedChoices.isNotEmpty())
        savedScan = savedScan.withChoicesFromText (savedChoices);

    scanEngine.setScan (std::move (savedScan));

    // The engine keeps the scan from here on: the settings need no copy of it.
    tree.removeProperty (scanProperty, nullptr);
    tree.removeProperty (scanChoicesProperty, nullptr);

    // A setting that cannot be read (a project edited by hand, a damaged
    // file) goes back to its default instead of to zero.
    for (auto child : tree)
    {
        if (! child.hasProperty (parameterIdProperty) || ! child.hasProperty (parameterValueProperty))
            continue;

        if (auto* parameter = state.getParameter (child[parameterIdProperty].toString()))
            if (! isReadableNumber (child[parameterValueProperty].toString()))
                child.setProperty (parameterValueProperty, parameter->convertFrom0to1 (parameter->getDefaultValue()), nullptr);
    }

    // Harmonies, Doubleur and Formant did nothing before version 3, whatever
    // their switches said: a project saved then must sound as it did, so
    // they open off. Their other settings are kept.
    //
    // The seven effects still to come need the same the day each is built:
    // a new state version, and their switch off for anything saved before it.
    const auto savedVersion = tree.getProperty (stateVersionProperty).toString();

    if (! isReadableNumber (savedVersion) || savedVersion.getIntValue() < firstVersionWithVoiceEffects)
        for (auto child : tree)
            for (const auto* id : { ParamIDs::harmOn, ParamIDs::dblOn, ParamIDs::fmtOn })
                if (child[parameterIdProperty].toString() == id)
                    child.setProperty (parameterValueProperty, 0.0f, nullptr);

    // A setting the project does not have (it was saved before the setting
    // existed) goes to its default as well: replaceState() sees to that.
    state.replaceState (tree);

    // A lock that comes with the project keeps the scale saved with it, and
    // whatever had been heard before belongs to another song.
    lockSeen.store (plainValue (ParamIDs::tuneLock) > 0.5f);
    signalPath.restartListening();
}

// The entry point every plugin format wrapper calls to create the plugin.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new LaVoixProcessor();
}
