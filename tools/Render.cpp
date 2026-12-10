// Runs a sound through LaVoix without a host, writes the result and measures
// it: nobody can listen while the plugin is being built, so this is how its
// sound is checked from a plain command line.
//
//   lavoix_render <entrée.wav | demo> <sortie.wav> [preset=nom ou rang] [id=valeur ...]
//                 [--stereo] [--spectrogramme fichier.png] [--scan]
//
// "demo" is a sung phrase made on the spot. Settings are given as the host
// shows them, for instance: tuneLock=1 tuneKey=9 tuneScale=1 tuneSpeed=100
//
// "preset=" names a preset of the menu ("Chœur large") or gives its rank
// (5); wherever it stands, it is applied first, and the settings given
// beside it then change what it set. "--stereo" plays a mono sound on a
// stereo track, as Ableton does: the harmonies and the doubler then have
// a left and a right to spread over.
//
// The cleaning settings the host does not see are given the same way:
// popOn= breathOn= mouthOn= (0 or 1), breathSens= (0 to 100), and
// popListen= breathListen= mouthListen= (0 or 1).
//
// "--scan" then renders the same sound in Scan mode: a host that says where
// it plays has the plugin scan it once (its first channel, and the 0.2 s of
// silence that follow it), then plays it again as an export. That export is
// what the output file holds in the end - the measures printed above it stay
// those of the Live mode. What the plugin found and how much of the sound it
// recognised is printed, and again for the sound 6 dB louder and 50 ms late.
//
// Exit code: 0 when all went well, 1 for a file that cannot be read or
// written (or a scan that does not come), 2 for a setting or a preset that
// does not exist.

#include "PluginProcessor.h"
#include "dsp/VoiceAnalyzer.h"
#include "music/KeyDetector.h"
#include "music/Scales.h"
#include "params/ParamIDs.h"
#include "presets/Presets.h"
#include "support/FakeHost.h"
#include "support/Measure.h"
#include "support/Phrases.h"
#include "support/ScanBench.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>
#include <iostream>
#include <vector>

namespace
{
constexpr int blockSize = 512;

struct Sound
{
    juce::AudioBuffer<float> samples;
    double sampleRate = 48000.0;
};

//==============================================================================
bool readWav (const juce::File& file, Sound& sound)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();

    const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));

    if (reader == nullptr || reader->lengthInSamples <= 0 || reader->numChannels == 0)
        return false;

    // The plugin takes mono or stereo; anything wider keeps its first two channels.
    const int channels = juce::jmin (2, (int) reader->numChannels);
    sound.sampleRate = reader->sampleRate;
    sound.samples.setSize (channels, (int) reader->lengthInSamples);
    return reader->read (&sound.samples, 0, (int) reader->lengthInSamples, 0, true, channels > 1);
}

bool writeWav (const juce::File& file, const Sound& sound)
{
    file.deleteFile();
    std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();

    if (stream == nullptr)
        return false;

    juce::WavAudioFormat format;
    const auto options = juce::AudioFormatWriterOptions()
                             .withSampleRate (sound.sampleRate)
                             .withNumChannels (sound.samples.getNumChannels())
                             .withBitsPerSample (24);

    const auto writer = format.createWriterFor (stream, options);
    return writer != nullptr && writer->writeFromAudioSampleBuffer (sound.samples, 0, sound.samples.getNumSamples());
}

//==============================================================================
/** How far the sung notes are from the nearest semitone, on average, in
    cents; -1 when nothing was sung. */
double meanCentsOffSemitone (const Sound& sound)
{
    VoiceAnalyzer analyzer;
    analyzer.prepare (sound.sampleRate);

    const int channels = sound.samples.getNumChannels();
    double sum = 0.0;
    std::int64_t count = 0, framesSeen = 0;

    for (int i = 0; i < sound.samples.getNumSamples(); ++i)
    {
        float mono = 0.0f;

        for (int ch = 0; ch < channels; ++ch)
            mono += sound.samples.getSample (ch, i);

        analyzer.push (mono / (float) channels);

        if (analyzer.getFrameCount() == framesSeen)
            continue;

        framesSeen = analyzer.getFrameCount();
        const auto frame = analyzer.getFrameAt (analyzer.getNewestFrameTime());

        if (frame.voiced && frame.frequencyHz > 0.0f && frame.clarity > 0.9f)
        {
            const double note = testing::hzToMidi (frame.frequencyHz);
            sum += 100.0 * std::abs (note - std::round (note));
            ++count;
        }
    }

    return count > 0 ? sum / (double) count : -1.0;
}

juce::String describe (const KeyDetector::Estimate& estimate, bool locked)
{
    if (locked)
        return juce::String::fromUTF8 ("(verrou : le plugin n'écoute pas)");

    if (estimate.confidence == KeyDetector::Confidence::none)
        return "aucune";

    const auto name = scales::displayName (estimate.tonic, estimate.minor ? scales::Type::minor : scales::Type::major);
    return name + juce::String::fromUTF8 (estimate.confidence == KeyDetector::Confidence::sure ? " (sûre)" : " (probable)");
}

//==============================================================================
/** One sound as a picture: time from left to right, 60 Hz at the bottom to
    16 kHz at the top on a logarithmic scale, 80 dB from black to white. */
void drawSpectrogram (juce::Image& image, juce::Rectangle<int> area, const Sound& sound)
{
    constexpr int window = 2048;
    constexpr double lowHz = 60.0, highHz = 16000.0, range = 80.0;

    const int length = sound.samples.getNumSamples();
    const int channels = sound.samples.getNumChannels();
    std::vector<float> mono ((size_t) length + window, 0.0f);

    for (int i = 0; i < length; ++i)
        for (int ch = 0; ch < channels; ++ch)
            mono[(size_t) (i + window / 2)] += sound.samples.getSample (ch, i) / (float) channels;

    for (int x = 0; x < area.getWidth(); ++x)
    {
        const auto start = (size_t) ((double) x / area.getWidth() * length);
        const auto spectrum = testing::detail::spectrumOf (mono.data() + start, window, sound.sampleRate);

        for (int y = 0; y < area.getHeight(); ++y)
        {
            // The loudest bin among those this row of pixels stands for.
            const auto hzAt = [&] (double row) { return lowHz * std::pow (highHz / lowHz, 1.0 - row / area.getHeight()); };
            const auto firstBin = (size_t) std::floor (hzAt (y + 1.0) / spectrum.binHz);
            const auto lastBin = juce::jmax (firstBin, (size_t) std::ceil (hzAt (y) / spectrum.binHz));
            double power = 0.0;

            for (size_t bin = firstBin; bin <= lastBin && bin < spectrum.power.size(); ++bin)
                power = juce::jmax (power, spectrum.power[bin]);

            // 0 dB: a sine at full scale.
            const double level = testing::detail::toDb (power) + 10.0 * std::log10 (window / 3.0);
            const auto brightness = (float) juce::jlimit (0.0, 1.0, 1.0 + level / range);
            const auto colour = juce::Colour::fromHSV (0.72f - 0.6f * brightness, 0.85f - 0.5f * brightness * brightness,
                                                       brightness, 1.0f);
            image.setPixelAt (area.getX() + x, area.getY() + y, colour);
        }
    }
}

bool writeSpectrogram (const juce::File& file, const Sound& before, const Sound& after)
{
    constexpr int width = 1400, height = 360, gap = 8;
    juce::Image image (juce::Image::RGB, width, 2 * height + gap, true);

    drawSpectrogram (image, { 0, 0, width, height }, before);
    drawSpectrogram (image, { 0, height + gap, width, height }, after);

    file.deleteFile();
    juce::FileOutputStream stream (file);
    return stream.openedOk() && juce::PNGImageFormat().writeImageToStream (image, stream);
}

juce::String text (const char* utf8)
{
    return juce::String::fromUTF8 (utf8);
}

/** Sets a cleaning setting kept out of the host's list; false when `id` is
    not one of them. */
bool setLocalSetting (LaVoixProcessor& processor, const juce::String& id, float value)
{
    using Cleaner = LaVoixProcessor::Cleaner;

    struct Named
    {
        const char* on;
        const char* listen;
        Cleaner cleaner;
    };

    for (const Named& named : { Named { "popOn", "popListen", Cleaner::antiPop },
                                Named { "breathOn", "breathListen", Cleaner::breaths },
                                Named { "mouthOn", "mouthListen", Cleaner::mouth } })
    {
        if (id == named.on)
        {
            processor.setCleanerOn (named.cleaner, value > 0.5f);
            return true;
        }

        if (id == named.listen)
        {
            processor.setCleanerListening (named.cleaner, value > 0.5f);
            return true;
        }
    }

    if (id == "breathSens")
    {
        processor.setBreathSensitivity (value);
        return true;
    }

    return false;
}

/** The rank of the preset an argument asks for, by its name or by its rank; -1 when there is none. */
int presetAsked (const juce::String& wanted)
{
    if (wanted.isNotEmpty() && wanted.containsOnly ("0123456789"))
    {
        const int rank = wanted.getIntValue();
        return rank < (int) presets::all().size() ? rank : -1;
    }

    return presets::indexOf (wanted.toRawUTF8());
}
} // namespace

int main (int argc, char* argv[])
{
    if (argc < 3)
    {
        std::cerr << "usage : lavoix_render <entrée.wav | demo> <sortie.wav> [preset=nom ou rang] [id=valeur ...] "
                     "[--stereo] [--spectrogramme fichier.png] [--scan]\n";
        return 1;
    }

    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    const auto here = juce::File::getCurrentWorkingDirectory();

    Sound input;

    if (juce::String (argv[1]) == "demo")
    {
        input.samples = testing::demoPhrase();
    }
    else if (! readWav (here.getChildFile (argv[1]), input))
    {
        std::cerr << "fichier illisible ou absent : " << argv[1] << "\n";
        return 1;
    }

    testing::FakeHost host; // for the Scan mode; outlives the plugin it plays to
    LaVoixProcessor processor;
    juce::File spectrogramFile;
    bool onStereoTrack = false, scanAsked = false;

    // The preset first, wherever it stands: the settings given beside it change what it set.
    for (int i = 3; i < argc; ++i)
    {
        const juce::String argument = text (argv[i]);

        if (argument == "--spectrogramme")
        {
            ++i; // the file's name is not a setting
            continue;
        }

        if (! argument.startsWith ("preset="))
            continue;

        const int preset = presetAsked (argument.fromFirstOccurrenceOf ("=", false, false));

        if (preset < 0)
        {
            std::cerr << text ("preset inconnu : ") << argument << "\n";
            return 2;
        }

        processor.applyPreset (preset);
    }

    for (int i = 3; i < argc; ++i)
    {
        const juce::String argument = text (argv[i]);

        if (argument == "--spectrogramme" && i + 1 < argc)
        {
            spectrogramFile = here.getChildFile (argv[++i]);
            continue;
        }

        if (argument == "--stereo")
        {
            onStereoTrack = true;
            continue;
        }

        if (argument == "--scan")
        {
            scanAsked = true;
            continue;
        }

        if (argument.startsWith ("preset="))
            continue;

        const auto id = argument.upToFirstOccurrenceOf ("=", false, false);
        const float value = argument.fromFirstOccurrenceOf ("=", false, false).getFloatValue();
        auto* parameter = processor.getState().getParameter (id);

        if (! argument.contains ("=") || (parameter == nullptr && ! setLocalSetting (processor, id, value)))
        {
            std::cerr << text ("réglage inconnu : ") << argument << "\n";
            return 2;
        }

        if (parameter != nullptr)
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    // A mono sound on a stereo track: the same on both sides.
    if (onStereoTrack && input.samples.getNumChannels() == 1)
    {
        input.samples.setSize (2, input.samples.getNumSamples(), true);
        input.samples.copyFrom (1, 0, input.samples, 0, 0, input.samples.getNumSamples());
    }

    // Through the plugin, block by block, as a host would.
    const int channels = input.samples.getNumChannels();
    const int length = input.samples.getNumSamples();

    juce::AudioProcessor::BusesLayout layout;
    layout.inputBuses.add (juce::AudioChannelSet::canonicalChannelSet (channels));
    layout.outputBuses.add (juce::AudioChannelSet::canonicalChannelSet (channels));
    processor.setBusesLayout (layout);
    processor.setRateAndBufferSizeDetails (input.sampleRate, blockSize);
    processor.prepareToPlay (input.sampleRate, blockSize);

    const int latency = processor.getLatencySamples();

    Sound output;
    output.sampleRate = input.sampleRate;
    output.samples.setSize (channels, length);

    juce::AudioBuffer<float> block (channels, blockSize);
    juce::MidiBuffer midi;
    float strongestReduction = 0.0f, strongestPopReduction = 0.0f, strongestBreathReduction = 0.0f;
    int blocksWithMouthClick = 0;
    const double started = juce::Time::getMillisecondCounterHiRes();

    // The sound comes out `latency` samples late: what is written is lined
    // up with the input again, and just as long.
    for (int position = 0; position < length + latency; position += blockSize)
    {
        block.clear();

        if (position < length)
            for (int ch = 0; ch < channels; ++ch)
                block.copyFrom (ch, 0, input.samples, ch, position, juce::jmin (blockSize, length - position));

        processor.processBlock (block, midi);
        auto& path = processor.getSignalPath();
        strongestReduction = juce::jmax (strongestReduction, path.readDeEsserReductionDb());
        strongestPopReduction = juce::jmax (strongestPopReduction, path.readPopReductionDb());
        strongestBreathReduction = juce::jmax (strongestBreathReduction, path.readBreathReductionDb());
        blocksWithMouthClick += path.readMouthClick() ? 1 : 0;

        const int from = juce::jmax (0, latency - position);
        const int to = juce::jmin (blockSize, length + latency - position);

        for (int ch = 0; ch < channels && from < to; ++ch)
            output.samples.copyFrom (ch, position + from - latency, block, ch, from, to - from);
    }

    const double seconds = (juce::Time::getMillisecondCounterHiRes() - started) / 1000.0;
    const bool locked = processor.getState().getRawParameterValue (ParamIDs::tuneLock)->load() > 0.5f;

    const auto outputFile = here.getChildFile (argv[2]);

    if (! writeWav (outputFile, output))
    {
        std::cerr << text ("impossible d'écrire ") << outputFile.getFullPathName() << "\n";
        return 1;
    }

    if (spectrogramFile != juce::File() && ! writeSpectrogram (spectrogramFile, input, output))
    {
        std::cerr << text ("impossible d'écrire ") << spectrogramFile.getFullPathName() << "\n";
        return 1;
    }

    const auto peakDb = [] (const Sound& sound)
    {
        return juce::Decibels::gainToDecibels (sound.samples.getMagnitude (0, sound.samples.getNumSamples()), -120.0f);
    };

    const auto oneDecimal = [] (double value) { return juce::String (value, 1); };

    std::cout << text ("fréquence : ") << input.sampleRate << " Hz, " << channels << (channels > 1 ? " canaux\n" : " canal\n")
              << text ("latence : ") << latency << text (" échantillons (") << oneDecimal (1000.0 * latency / input.sampleRate) << " ms)\n"
              << text ("vitesse : ") << oneDecimal (length / input.sampleRate / juce::jmax (1.0e-6, seconds)) << text (" × le temps réel\n")
              << text ("crête entrée : ") << oneDecimal (peakDb (input)) << " dB\n"
              << text ("crête sortie : ") << oneDecimal (peakDb (output)) << " dB\n"
              << text ("gamme entendue : ") << describe (processor.getSignalPath().getKeyEstimate(), locked) << "\n"
              << text ("réduction de-esser max : ") << oneDecimal (strongestReduction) << " dB\n"
              << text ("réduction anti-pop max : ") << oneDecimal (strongestPopReduction) << " dB\n"
              << text ("réduction respirations max : ") << oneDecimal (strongestBreathReduction) << " dB\n"
              << text ("bruits de bouche : effacés dans ") << blocksWithMouthClick << " bloc" << (blocksWithMouthClick > 1 ? "s" : "")
              << " de " << blockSize << text (" échantillons\n")
              << text ("écart moyen au demi-ton avant : ") << oneDecimal (meanCentsOffSemitone (input)) << " cents\n"
              << text ("écart moyen au demi-ton après : ") << oneDecimal (meanCentsOffSemitone (output)) << " cents\n"
              << "grains en retard : " << processor.getSignalPath().getLateGrainCount() << "\n";

    if (scanAsked)
    {
        // The Scan mode as a host makes the plugin live it: the sound starts
        // where the song does, and silence follows it for as long as the
        // plugin is late; all of that is scanned once, then played again.
        juce::AudioBuffer<float> song (1, length + latency);
        song.clear();
        song.copyFrom (0, 0, input.samples, 0, 0, length);

        processor.prepareToPlay (input.sampleRate, blockSize);
        auto& engine = processor.getScanEngine();

        if (! testing::scanWithPlugin (processor, host, song, { 0, length + latency }) || engine.getScan()->isEmpty())
        {
            std::cerr << text ("le scan n'a pas abouti\n");
            return 1;
        }

        const auto scanned = engine.getScan();
        int breaths = 0, clicks = 0, pops = 0;

        for (const auto& mark : scanned->getMarks())
        {
            breaths += mark.kind == scan::Kind::breath ? 1 : 0;
            clicks += mark.kind == scan::Kind::click ? 1 : 0;
            pops += mark.kind == scan::Kind::pop ? 1 : 0;
        }

        const double scannedSeconds = scanned->getScannedSeconds();
        const double kilobytes = (double) scanned->toText().getNumBytesAsUTF8() / 1000.0;

        std::cout << "scan : " << (int) scanned->getPassages().size() << " passage(s), " << oneDecimal (scannedSeconds) << " s, "
                  << breaths << " respiration(s), " << clicks << " bruit(s) de bouche, " << pops << " pop(s), "
                  << oneDecimal (kilobytes) << " ko (" << oneDecimal (kilobytes * 60.0 / juce::jmax (1.0e-6, scannedSeconds))
                  << " ko/min)\n";

        // Played as an export, which counts what it recognises.
        juce::AudioBuffer<float> heard;

        const auto exported = [&] (const juce::AudioBuffer<float>& played)
        {
            processor.setNonRealtime (true);
            heard = testing::play (processor, host, played, { 0, played.getNumSamples() });
            processor.setNonRealtime (false);
            testing::idle (processor, host, 0.1);
            return engine.getExportSummary();
        };

        // The take as the Scan mode renders it: that is what the output file
        // holds from here on, lined up with the input like the Live render.
        const auto inScan = exported (song);

        for (int ch = 0; ch < channels; ++ch)
            output.samples.copyFrom (ch, 0, heard, ch, latency, length);

        if (! writeWav (outputFile, output))
        {
            std::cerr << text ("impossible d'écrire ") << outputFile.getFullPathName() << "\n";
            return 1;
        }

        std::cout << text ("rendu en mode Scan : prise reconnue à ") << inScan.recognised << " %\n"
                  << "grains en retard en mode Scan : " << processor.getSignalPath().getLateGrainCount() << "\n";

        juce::AudioBuffer<float> louder (song);
        louder.applyGain (2.0f);
        std::cout << text ("6 dB plus fort : reconnue à ") << exported (louder).recognised << " %\n";

        const auto late = exported (testing::moved (song, (int) std::lround (0.05 * input.sampleRate)));
        std::cout << text ("décalée de 50 ms : reconnue à ") << late.recognised << text (" %, décalage trouvé : ")
                  << (late.shiftKnown ? juce::String (late.shiftMs) + " ms" : juce::String ("aucun")) << "\n";
    }

    return 0;
}
