#include "dsp/MouthCleaner.h"
#include "support/CleanBench.h"
#include "support/Measure.h"
#include "support/Noises.h"
#include "support/Phrases.h"
#include "support/VoiceSynth.h"
#include "TestHelpers.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <vector>

using Catch::Approx;
using namespace testing;

namespace
{
constexpr double sampleRate = 48000.0;
constexpr double clickSeconds = 0.002;

int at (double seconds, double rate = sampleRate)
{
    return (int) std::lround (seconds * rate);
}

/** White noise at `levelDb`: the room, the preamp. */
juce::AudioBuffer<float> background (double seconds, double rate, double levelDb = -70.0, juce::uint32 seed = 11)
{
    auto noise = makeNoise (1, at (seconds, rate), seed);
    noise.applyGain ((float) (std::pow (10.0, levelDb / 20.0) * std::sqrt (3.0) / 0.5));
    return noise;
}

/** A sound cut with scissors starts and ends on a click of its own: the
    test sounds are given the soft edges a voice has. */
juce::AudioBuffer<float> softEdges (juce::AudioBuffer<float> sound, double seconds = 0.01, double rate = sampleRate)
{
    const int length = at (seconds, rate);
    sound.applyGainRamp (0, length, 0.0f, 1.0f);
    sound.applyGainRamp (sound.getNumSamples() - length, length, 1.0f, 0.0f);
    return sound;
}

/** What is sung or breathed, and the same with mouth clicks on top. */
struct Scene
{
    juce::AudioBuffer<float> clean, clicked;
    std::vector<double> centres; // of the clicks, in seconds
};

void addClick (Scene& scene, double atSeconds, double centreHz, double rate, double seconds = clickSeconds, juce::uint32 seed = 1)
{
    mixIn (scene.clicked, synthClick (rate, seconds, centreHz, 0.2f, seed), atSeconds, rate);
    scene.centres.push_back (atSeconds + 0.5 * seconds);
}

/** A second of room noise; a click at 0.40 s (around 3 kHz) and one at 0.70 s (around 6 kHz). */
Scene silenceScene (double rate = sampleRate, float gain = 1.0f)
{
    Scene scene;
    scene.clean = background (1.0, rate);
    scene.clicked.makeCopyOf (scene.clean);
    addClick (scene, 0.40, 3000.0, rate);
    addClick (scene, 0.70, 6000.0, rate, clickSeconds, 2);
    scene.clean.applyGain (gain);
    scene.clicked.applyGain (gain);
    return scene;
}

/** Room noise, an "a" on La (220 Hz) from 0.2 to 1.2 s, and clicks over it at 0.5 and 0.9 s. */
Scene vowelScene (double rate = sampleRate, float gain = 1.0f)
{
    Scene scene;
    scene.clean = background (1.4, rate);
    mixIn (scene.clean, softEdges (heldNote (57.0, 1.0, rate), 0.01, rate), 0.2, rate);
    scene.clicked.makeCopyOf (scene.clean);
    addClick (scene, 0.50, 3000.0, rate);
    addClick (scene, 0.90, 6000.0, rate, clickSeconds, 2);
    scene.clean.applyGain (gain);
    scene.clicked.applyGain (gain);
    return scene;
}

struct Cleaned
{
    juce::AudioBuffer<float> out;
    std::vector<char> erasing; // by the input time of the sample played
    bool everErasing = false;
};

/** The sound through the mouth cleaner alone, as in the plugin. */
Cleaned clean (const juce::AudioBuffer<float>& in, float sensitivity, double rate = sampleRate,
               MouthCleaner::Settings settings = {},
               const std::function<void (std::int64_t, MouthCleaner&)>& onTheWay = nullptr)
{
    const int foresight = foresightFor (rate);
    MouthCleaner cleaner;
    cleaner.prepare (rate, in.getNumChannels(), foresight);
    cleaner.setSettings (settings);
    cleaner.setSensitivity (sensitivity);
    cleaner.reset(); // the settings are those of the start, not a change on the way

    Cleaned result;
    result.erasing.assign ((size_t) in.getNumSamples(), 0);

    result.out = runCleaner (cleaner, in, rate, [&] (std::int64_t time)
    {
        // What the module says now is about the sample it has just given back.
        const std::int64_t played = time - 1 - foresight;

        if (played >= 0 && played < in.getNumSamples() && cleaner.isErasing())
        {
            result.erasing[(size_t) played] = 1;
            result.everErasing = true;
        }

        if (onTheWay != nullptr)
            onTheWay (time, cleaner);
    });

    return result;
}

/** The level of the 4 ms around an instant. */
double levelAround (const juce::AudioBuffer<float>& sound, double centre, double rate = sampleRate)
{
    return levelDb (sound.getReadPointer (0, at (centre - 0.002, rate)), at (0.004, rate));
}

juce::AudioBuffer<float> difference (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
{
    REQUIRE (a.getNumChannels() == b.getNumChannels());
    REQUIRE (a.getNumSamples() == b.getNumSamples());

    juce::AudioBuffer<float> result;
    result.makeCopyOf (a);

    for (int ch = 0; ch < result.getNumChannels(); ++ch)
        result.addFrom (ch, 0, b, ch, 0, b.getNumSamples(), -1.0f);

    return result;
}

/** By how much the click at `centre` has gone down: what is left of it
    next to what it was. */
double clickReductionDb (const Scene& scene, const juce::AudioBuffer<float>& out, double centre, double rate = sampleRate)
{
    return levelAround (difference (scene.clicked, scene.clean), centre, rate) - levelAround (difference (out, scene.clean), centre, rate);
}

/** True if nothing differs further than `margin` seconds from every instant in `centres`. */
bool sameAwayFrom (const juce::AudioBuffer<float>& in, const juce::AudioBuffer<float>& out, const std::vector<double>& centres,
                   double margin = 0.005, double rate = sampleRate)
{
    for (int ch = 0; ch < in.getNumChannels(); ++ch)
    {
        for (int i = 0; i < in.getNumSamples(); ++i)
        {
            bool near = false;

            for (const double centre : centres)
                near = near || std::abs ((double) i / rate - centre) <= margin;

            if (! near && ! juce::exactlyEqual (in.getSample (ch, i), out.getSample (ch, i)))
                return false;
        }
    }

    return true;
}

float largestStep (const juce::AudioBuffer<float>& sound)
{
    float largest = 0.0f;

    for (int i = 1; i < sound.getNumSamples(); ++i)
        largest = juce::jmax (largest, std::abs (sound.getSample (0, i) - sound.getSample (0, i - 1)));

    return largest;
}

/** A hiss between 3 and 9 kHz, steady, with a given peak. */
juce::AudioBuffer<float> hiss (double seconds, float peak, juce::uint32 seed = 5)
{
    auto noise = testing::detail::bandNoise (sampleRate, at (seconds), 3000.0, 9000.0, 2, 2, seed);
    normalise (noise, peak);
    return noise;
}
} // namespace

TEST_CASE ("un clic dans un silence est effacé", "[mouth]")
{
    const auto scene = silenceScene();

    for (const float sensitivity : { 0.1f, 0.5f, 1.0f })
    {
        INFO ("Sensibilité " << sensitivity);
        const auto out = clean (scene.clicked, sensitivity).out;

        for (const double centre : scene.centres)
        {
            INFO ("clic à " << centre << " s");
            CHECK (levelAround (scene.clicked, centre) - levelAround (out, centre) >= 12.0);
        }

        CHECK (sameAwayFrom (scene.clicked, out, scene.centres));
    }
}

TEST_CASE ("Sensibilité 0 : rien n'est pris pour un clic", "[mouth]")
{
    for (const auto& scene : { silenceScene(), vowelScene() })
    {
        const auto cleaned = clean (scene.clicked, 0.0f);
        CHECK (identical (scene.clicked, 0, cleaned.out, 0));
        CHECK_FALSE (cleaned.everErasing);
    }
}

TEST_CASE ("sous -100 dBFS, rien n'est un clic", "[mouth]")
{
    // Nothing to hear down there: the sound goes through as it is.
    juce::AudioBuffer<float> in (1, at (1.0));
    in.clear();
    mixIn (in, synthClick (sampleRate, clickSeconds, 3000.0, 5.0e-6f), 0.40, sampleRate);

    const auto cleaned = clean (in, 1.0f);
    CHECK (identical (in, 0, cleaned.out, 0));
    CHECK_FALSE (cleaned.everErasing);
}

TEST_CASE ("un clic par-dessus une voyelle tenue est effacé, la voyelle reste", "[mouth]")
{
    const auto scene = vowelScene();

    for (const float sensitivity : { 0.5f, 1.0f })
    {
        INFO ("Sensibilité " << sensitivity);
        const auto out = clean (scene.clicked, sensitivity).out;

        for (const double centre : scene.centres)
        {
            INFO ("clic à " << centre << " s");

            // What is left that is not the vowel, next to what the click was.
            CHECK (clickReductionDb (scene, out, centre) >= 12.0);

            // The body of the vowel, around the click.
            const int start = at (centre - 0.01), length = at (0.02);
            const double before = bandLevelDb (scene.clicked.getReadPointer (0, start), length, sampleRate, 100.0, 800.0);
            const double after = bandLevelDb (out.getReadPointer (0, start), length, sampleRate, 100.0, 800.0);
            CHECK (after == Approx (before).margin (0.5));
        }

        CHECK (sameAwayFrom (scene.clicked, out, scene.centres));
    }
}

TEST_CASE ("une consonne d'attaque n'est pas un clic", "[mouth]")
{
    // 15 ms of hiss, 30 ms of the same 10 dB lower, then the vowel: a "t", a "k".
    juce::AudioBuffer<float> in = background (1.0, sampleRate);
    auto consonant = hiss (0.045, 0.2f);
    consonant.applyGain (0, at (0.015), at (0.030), juce::Decibels::decibelsToGain (-10.0f));
    mixIn (in, consonant, 0.30, sampleRate);
    mixIn (in, softEdges (heldNote (57.0, 0.6)), 0.345, sampleRate);

    for (const float sensitivity : { 0.5f, 1.0f })
    {
        INFO ("Sensibilité " << sensitivity);
        const auto out = clean (in, sensitivity).out;
        const double before = levelDb (in.getReadPointer (0, at (0.30)), at (0.015));
        const double after = levelDb (out.getReadPointer (0, at (0.30)), at (0.015));
        CHECK (after == Approx (before).margin (1.0));
    }
}

TEST_CASE ("une consonne très courte juste avant la note n'est pas un clic non plus", "[mouth]")
{
    // As short and as sharp as a click, but a note starts right behind it:
    // the "t" of "ta", the "k" of "ka".
    for (const double gap : { 0.015, 0.030, 0.050 })
    {
        juce::AudioBuffer<float> in = background (1.0, sampleRate);
        mixIn (in, synthClick (sampleRate, 0.004, 4500.0, 0.2f), 0.30, sampleRate);
        mixIn (in, softEdges (heldNote (57.0, 0.6)), 0.304 + gap, sampleRate);

        for (const float sensitivity : { 0.5f, 1.0f })
        {
            INFO ("note " << gap << " s après, Sensibilité " << sensitivity);
            const auto cleaned = clean (in, sensitivity);
            CHECK (identical (in, 0, cleaned.out, 0));
            CHECK_FALSE (cleaned.everErasing);
        }
    }

    // The same burst with nothing behind it is a click.
    juce::AudioBuffer<float> alone = background (1.0, sampleRate);
    mixIn (alone, synthClick (sampleRate, 0.004, 4500.0, 0.2f), 0.30, sampleRate);
    const auto out = clean (alone, 0.5f).out;
    CHECK (levelAround (alone, 0.302) - levelAround (out, 0.302) >= 18.0);
}

TEST_CASE ("la consonne courte qui termine un mot n'est pas un clic", "[mouth]")
{
    // An "a" that stops at 0.5 s, then a burst as short as a click: the "t" of "chat" said out loud, the "k" of "sec".
    const auto wordEndingAfter = [] (double gap)
    {
        juce::AudioBuffer<float> in = background (1.2, sampleRate);
        mixIn (in, softEdges (heldNote (57.0, 0.4)), 0.1, sampleRate);
        mixIn (in, synthClick (sampleRate, 0.004, 4500.0, 0.2f), 0.5 + gap, sampleRate);
        return in;
    };

    for (const double gap : { 0.02, 0.06, 0.12 })
    {
        INFO ("consonne " << gap << " s après la voix");
        const auto in = wordEndingAfter (gap);
        const auto cleaned = clean (in, 0.5f);
        CHECK (identical (in, 0, cleaned.out, 0));
        CHECK_FALSE (cleaned.everErasing);
    }

    // Long after the word, the same burst is a click.
    const auto late = wordEndingAfter (0.40);
    CHECK (levelAround (late, 0.902) - levelAround (clean (late, 0.5f).out, 0.902) >= 18.0);

    // Sensibilité all the way up: only what touches the word is kept.
    const auto touching = wordEndingAfter (0.02);
    CHECK (identical (touching, 0, clean (touching, 1.0f).out, 0));
    const auto apart = wordEndingAfter (0.12);
    CHECK (levelAround (apart, 0.622) - levelAround (clean (apart, 1.0f).out, 0.622) >= 18.0);
}

TEST_CASE ("une consonne courte entre deux voyelles n'est pas un clic", "[mouth]")
{
    // "a-ta": the voice stops for a moment, a burst, the voice again.
    for (const double closure : { 0.03, 0.06, 0.10 })
        for (const double gap : { 0.0, 0.015 })
        {
            juce::AudioBuffer<float> in = background (1.2, sampleRate);
            mixIn (in, softEdges (heldNote (57.0, 0.3)), 0.1, sampleRate);
            mixIn (in, synthClick (sampleRate, 0.004, 4500.0, 0.2f), 0.4 + closure, sampleRate);
            mixIn (in, softEdges (heldNote (57.0, 0.3)), 0.404 + closure + gap, sampleRate);

            for (const float sensitivity : { 0.5f, 1.0f })
            {
                INFO ("voix arrêtée " << closure << " s, reprise " << gap << " s après, Sensibilité " << sensitivity);
                const auto cleaned = clean (in, sensitivity);
                CHECK (identical (in, 0, cleaned.out, 0));
                CHECK_FALSE (cleaned.everErasing);
            }
        }
}

TEST_CASE ("rien à retirer : le son ressort tel quel, à l'échantillon près", "[mouth]")
{
    struct Sound
    {
        const char* name;
        juce::AudioBuffer<float> sound;
    };

    juce::AudioBuffer<float> breath = background (1.0, sampleRate);
    mixIn (breath, synthBreath (sampleRate, 0.4, 0.1f), 0.3, sampleRate);

    juce::AudioBuffer<float> wordEnd = background (1.0, sampleRate);
    mixIn (wordEnd, softEdges (heldNote (57.0, 0.4)), 0.1, sampleRate);
    mixIn (wordEnd, softEdges (hiss (0.03, 0.2f), 0.002), 0.56, sampleRate); // a "t" that ends a word, 60 ms after the vowel

    for (const auto& sound : { Sound { "voyelle à 100 Hz", softEdges (synthPulses (sampleRate, at (2.0), 100.0, 0.03, 1)) },
                               Sound { "voyelle à 220 Hz", softEdges (synthPulses (sampleRate, at (2.0), 220.0, 0.03, 2)) },
                               Sound { "voyelle à 440 Hz", softEdges (synthPulses (sampleRate, at (2.0), 440.0, 0.03, 3)) },
                               Sound { "voyelle de synthèse à 220 Hz", softEdges (heldNote (57.0, 1.0)) },
                               Sound { "phrase avec un s", softEdges (phraseWithSibilant()) },
                               Sound { "souffle", breath },
                               Sound { "fin de mot en t", wordEnd },
                               Sound { "bruit de fond seul", background (1.0, sampleRate) },
                               Sound { "silence", juce::AudioBuffer<float> (1, at (0.5)) } })
    {
        for (const float sensitivity : { 0.5f, 1.0f })
        {
            INFO (sound.name << ", Sensibilité " << sensitivity);
            juce::AudioBuffer<float> in;
            in.makeCopyOf (sound.sound);

            if (std::string (sound.name) == "silence")
                in.clear();

            const auto cleaned = clean (in, sensitivity);
            CHECK (identical (in, 0, cleaned.out, 0));
            CHECK_FALSE (cleaned.everErasing);
        }
    }
}

TEST_CASE ("une voix qui craque n'est pas une suite de clics", "[mouth]")
{
    // Slow, uneven pulses: the creak at the start or the end of a phrase.
    for (const double hz : { 30.0, 45.0, 60.0 })
    {
        for (const float sensitivity : { 0.5f, 1.0f })
        {
            INFO ("impulsions à " << hz << " Hz, Sensibilité " << sensitivity);
            const auto in = synthPulses (sampleRate, at (1.5), hz, 0.1, 4);
            const auto cleaned = clean (in, sensitivity);

            // The very first and the very last pulse have no neighbour on one side.
            CHECK (maxDifferenceDb (cleaned.out, in, at (0.15), at (1.35)) <= -200.0);
        }
    }
}

TEST_CASE ("un clic plus long s'efface aussi, un bruit qui dure reste", "[mouth]")
{
    SECTION ("clic de 8 ms autour de 4 kHz")
    {
        Scene scene;
        scene.clean = background (1.0, sampleRate);
        scene.clicked.makeCopyOf (scene.clean);
        addClick (scene, 0.40, 4000.0, sampleRate, 0.008);

        const auto out = clean (scene.clicked, 0.5f).out;
        const int start = at (0.398), length = at (0.012);
        CHECK (levelDb (scene.clicked.getReadPointer (0, start), length) - levelDb (out.getReadPointer (0, start), length) >= 12.0);
        CHECK (sameAwayFrom (scene.clicked, out, scene.centres, 0.008));

        // With Sensibilité almost at the bottom, only the shortest go.
        const auto careful = clean (scene.clicked, 0.02f);
        CHECK (identical (scene.clicked, 0, careful.out, 0));
        CHECK_FALSE (careful.everErasing);
    }

    SECTION ("bruit de 40 ms")
    {
        juce::AudioBuffer<float> in = background (1.0, sampleRate);
        mixIn (in, synthClick (sampleRate, 0.040, 4000.0, 0.2f), 0.40, sampleRate);

        for (const float sensitivity : { 0.5f, 1.0f })
        {
            const auto cleaned = clean (in, sensitivity);
            CHECK (identical (in, 0, cleaned.out, 0));
            CHECK_FALSE (cleaned.everErasing);
        }
    }
}

TEST_CASE ("Sensibilité : un petit clic sur une voyelle passe à 50 %, s'efface à 100 %", "[mouth]")
{
    Scene scene;
    scene.clean = background (1.4, sampleRate);
    mixIn (scene.clean, softEdges (heldNote (57.0, 1.0)), 0.2, sampleRate);
    scene.clicked.makeCopyOf (scene.clean);
    mixIn (scene.clicked, synthClick (sampleRate, clickSeconds, 3000.0, 0.12f), 0.50, sampleRate);
    scene.centres.push_back (0.50 + 0.5 * clickSeconds);

    const auto gentle = clean (scene.clicked, 0.5f);
    CHECK (identical (scene.clicked, 0, gentle.out, 0));
    CHECK_FALSE (gentle.everErasing);

    const auto keen = clean (scene.clicked, 1.0f);
    CHECK (keen.everErasing);
    CHECK (clickReductionDb (scene, keen.out, scene.centres[0]) >= 6.0);
    CHECK (sameAwayFrom (scene.clicked, keen.out, scene.centres));
}

TEST_CASE ("les clics s'effacent pareil fort ou faible", "[mouth]")
{
    const float quiet = juce::Decibels::decibelsToGain (-30.0f);

    SECTION ("dans un silence")
    {
        const auto loud = silenceScene(), soft = silenceScene (sampleRate, quiet);
        const auto loudOut = clean (loud.clicked, 0.5f).out, softOut = clean (soft.clicked, 0.5f).out;

        for (const double centre : loud.centres)
            CHECK (levelAround (soft.clicked, centre) - levelAround (softOut, centre)
                   == Approx (levelAround (loud.clicked, centre) - levelAround (loudOut, centre)).margin (1.0));
    }

    SECTION ("sur une voyelle")
    {
        const auto loud = vowelScene(), soft = vowelScene (sampleRate, quiet);
        const auto loudOut = clean (loud.clicked, 0.5f).out, softOut = clean (soft.clicked, 0.5f).out;

        for (const double centre : loud.centres)
            CHECK (clickReductionDb (soft, softOut, centre) == Approx (clickReductionDb (loud, loudOut, centre)).margin (1.0));
    }
}

TEST_CASE ("les clics s'effacent à toutes les fréquences d'échantillonnage", "[mouth]")
{
    const auto reference = silenceScene();
    const auto referenceOut = clean (reference.clicked, 0.5f).out;

    for (const double rate : { 44100.0, 96000.0, 192000.0 })
    {
        INFO ("fréquence " << rate);
        const auto scene = silenceScene (rate);
        const auto out = clean (scene.clicked, 0.5f, rate).out;

        for (const double centre : scene.centres)
            CHECK (levelAround (scene.clicked, centre, rate) - levelAround (out, centre, rate)
                   == Approx (levelAround (reference.clicked, centre) - levelAround (referenceOut, centre)).margin (3.0));

        CHECK (sameAwayFrom (scene.clicked, out, scene.centres, 0.005, rate));

        const auto overVowel = vowelScene (rate);
        const auto vowelOut = clean (overVowel.clicked, 0.5f, rate).out;

        // Not compared with 48 kHz here: a click is a draw of noise, another
        // one at each rate, and what it has under the vowel's low part
        // (which stays) is not the same from one draw to the next.
        for (const double centre : overVowel.centres)
            CHECK (clickReductionDb (overVowel, vowelOut, centre, rate) >= 12.0);

        CHECK (sameAwayFrom (overVowel.clicked, vowelOut, overVowel.centres, 0.005, rate));
    }
}

TEST_CASE ("Écoute des bruits de bouche : on entend exactement ce qui est retiré", "[mouth]")
{
    for (const auto& scene : { silenceScene(), vowelScene() })
    {
        MouthCleaner::Settings listening;
        listening.listen = true;

        const auto normal = clean (scene.clicked, 0.5f).out;
        const auto removed = clean (scene.clicked, 0.5f, sampleRate, listening).out;

        juce::AudioBuffer<float> sum;
        sum.makeCopyOf (normal);
        sum.addFrom (0, 0, removed, 0, 0, removed.getNumSamples());
        CHECK (maxDifferenceDb (sum, scene.clicked, 0, sum.getNumSamples()) <= -80.0);

        // The clicks are there, and nothing else.
        for (const double centre : scene.centres)
            CHECK (levelAround (removed, centre) >= levelAround (difference (scene.clicked, scene.clean), centre) - 3.0);

        juce::AudioBuffer<float> nothing (1, removed.getNumSamples());
        nothing.clear();
        CHECK (sameAwayFrom (nothing, removed, scene.centres));
    }
}

TEST_CASE ("bruits de bouche éteints : le son ressort tel quel", "[mouth]")
{
    const auto scene = vowelScene();
    MouthCleaner::Settings off;
    off.on = false;

    auto cleaned = clean (scene.clicked, 1.0f, sampleRate, off);
    CHECK (identical (scene.clicked, 0, cleaned.out, 0));
    CHECK_FALSE (cleaned.everErasing);

    off.listen = true;
    cleaned = clean (scene.clicked, 1.0f, sampleRate, off);
    CHECK (identical (scene.clicked, 0, cleaned.out, 0));
}

TEST_CASE ("bruits de bouche en stéréo : le même effacement des deux côtés", "[mouth]")
{
    const auto scene = vowelScene();
    juce::AudioBuffer<float> in (2, scene.clicked.getNumSamples());
    in.copyFrom (0, 0, scene.clicked, 0, 0, in.getNumSamples());
    in.copyFrom (1, 0, scene.clicked, 0, 0, in.getNumSamples());
    in.applyGain (1, 0, in.getNumSamples(), 0.5f);

    const auto out = clean (in, 0.5f).out;
    REQUIRE (out.getNumChannels() == 2);

    juce::AudioBuffer<float> left (1, out.getNumSamples()), right (1, out.getNumSamples());
    left.copyFrom (0, 0, out, 0, 0, out.getNumSamples());
    right.copyFrom (0, 0, out, 1, 0, out.getNumSamples());

    for (const double centre : scene.centres)
        CHECK (clickReductionDb (scene, left, centre) >= 12.0);

    left.applyGain (0.5f);
    CHECK (maxDifferenceDb (left, right, 0, out.getNumSamples()) <= -80.0);
}

TEST_CASE ("isErasing dit quand un clic est en train d'être effacé, et seulement là", "[mouth]")
{
    for (const auto& scene : { silenceScene(), vowelScene() })
    {
        const auto cleaned = clean (scene.clicked, 0.5f);

        for (const double centre : scene.centres)
        {
            bool during = false;

            for (int i = at (centre - 0.001); i < at (centre + 0.001); ++i)
                during = during || cleaned.erasing[(size_t) i] != 0;

            CHECK (during);
        }

        bool elsewhere = false;

        for (int i = 0; i < (int) cleaned.erasing.size(); ++i)
        {
            bool near = false;

            for (const double centre : scene.centres)
                near = near || std::abs ((double) i / sampleRate - centre) <= 0.005;

            elsewhere = elsewhere || (! near && cleaned.erasing[(size_t) i] != 0);
        }

        CHECK_FALSE (elsewhere);
    }
}

TEST_CASE ("reset des bruits de bouche en plein clic : plus aucune trace du son précédent", "[mouth]")
{
    const int foresight = foresightFor (sampleRate);
    const auto first = silenceScene();
    const auto next = vowelScene();

    MouthCleaner used, fresh;

    for (auto* cleaner : { &used, &fresh })
    {
        cleaner->prepare (sampleRate, 1, foresight);
        cleaner->setSensitivity (0.5f);
    }

    // Stop while the first click is being given back, then start on something else.
    juce::AudioBuffer<float> cut (1, at (0.401));
    cut.copyFrom (0, 0, first.clicked, 0, 0, cut.getNumSamples());
    runCleaner (used, cut, sampleRate);
    used.reset();

    CHECK_FALSE (used.isErasing());
    CHECK (identical (runCleaner (used, next.clicked, sampleRate), 0, runCleaner (fresh, next.clicked, sampleRate), 0));
}

TEST_CASE ("changer les réglages des bruits de bouche en plein clic ne fait pas de bruit", "[mouth]")
{
    const auto scene = vowelScene();
    const int foresight = foresightFor (sampleRate);
    const float inputStep = largestStep (scene.clicked);
    const auto played = [foresight] (std::int64_t time) { return (int) (time - foresight); };

    const auto settingsWith = [] (bool on, bool listen)
    {
        MouthCleaner::Settings settings;
        settings.on = on;
        settings.listen = listen;
        return settings;
    };

    SECTION ("éteint au milieu d'un clic, rallumé au milieu de l'autre")
    {
        const auto out = clean (scene.clicked, 0.5f, sampleRate, {}, [&] (std::int64_t time, MouthCleaner& cleaner)
        {
            if (played (time) == at (0.501))
                cleaner.setSettings (settingsWith (false, false));

            if (played (time) == at (0.901))
                cleaner.setSettings (settingsWith (true, false));
        }).out;

        CHECK (largestStep (out) <= 1.5f * inputStep);
        CHECK (sameAwayFrom (scene.clicked, out, scene.centres, 0.02));
    }

    SECTION ("Écoute au milieu d'un clic")
    {
        const auto out = clean (scene.clicked, 0.5f, sampleRate, {}, [&] (std::int64_t time, MouthCleaner& cleaner)
        {
            if (played (time) == at (0.501))
                cleaner.setSettings (settingsWith (true, true));
        }).out;

        CHECK (largestStep (out) <= 1.5f * inputStep);
    }

    SECTION ("Sensibilité qui saute sans arrêt")
    {
        const auto cleaned = clean (scene.clicked, 0.5f, sampleRate, {}, [&] (std::int64_t time, MouthCleaner& cleaner)
        {
            if (time % 64 == 0)
                cleaner.setSensitivity ((time / 64) % 2 == 0 ? 1.0f : 0.0f);
        });

        bool finite = true;

        for (int i = 0; i < cleaned.out.getNumSamples(); ++i)
            finite = finite && std::isfinite (cleaned.out.getSample (0, i));

        CHECK (finite);
        CHECK (largestStep (cleaned.out) <= 1.5f * inputStep);
        CHECK (sameAwayFrom (scene.clicked, cleaned.out, scene.centres));
    }
}

TEST_CASE ("les bruits de bouche gardent le son deux millisecondes, pas plus, à toutes les fréquences", "[mouth]")
{
    for (const double rate : { 8000.0, 22050.0, 32000.0, 44100.0, 48000.0, 88200.0, 96000.0, 192000.0 })
    {
        INFO ("fréquence " << rate);
        MouthCleaner cleaner;
        cleaner.prepare (rate, 2, foresightFor (rate));
        CHECK (cleaner.getDelaySamples() == Approx (0.002 * rate).margin (1.0));

        if (rate < 20000.0) // the test clicks sit too high for it
            continue;

        // Out of range or invalid: taken for the nearest sensible value, never a crash.
        for (const float sensitivity : { -1.0f, 0.5f, 7.0f, std::numeric_limits<float>::quiet_NaN() })
        {
            const auto scene = silenceScene (rate);
            const auto out = clean (scene.clicked, sensitivity, rate).out;
            bool finite = true;

            for (int i = 0; i < out.getNumSamples(); ++i)
                finite = finite && std::isfinite (out.getSample (0, i));

            CHECK (finite);
            CHECK (out.getMagnitude (0, out.getNumSamples()) <= 1.5f * scene.clicked.getMagnitude (0, out.getNumSamples()));
        }
    }
}

TEST_CASE ("un échantillon invalide ne dérègle pas les bruits de bouche pour la suite", "[mouth]")
{
    auto scene = silenceScene();
    scene.clicked.setSample (0, at (0.05), std::numeric_limits<float>::quiet_NaN());
    const auto out = clean (scene.clicked, 0.5f).out;

    bool finite = true;

    for (int i = at (0.06); i < out.getNumSamples(); ++i)
        finite = finite && std::isfinite (out.getSample (0, i));

    CHECK (finite);

    for (const double centre : scene.centres)
        CHECK (levelAround (scene.clicked, centre) - levelAround (out, centre) >= 12.0);
}

//==============================================================================
// Orders: what a scan knows of the sound, told while it is still waiting.
namespace
{
// An order comes about a tenth of a second after its sound came in.
constexpr double ordersLag = 0.110;

/** Keeps the spikes the module tells of. */
struct ToldSpikes final : CleanerFindings
{
    struct Spike
    {
        std::int64_t first, last;
        float amount, leastSensitivity;
        bool underVoice;
    };

    ToldSpikes() { spikes.reserve (1000); }

    void breathStep (std::int64_t, float, float, bool) noexcept override {}
    void popStrength (std::int64_t, float) noexcept override {}

    void mouthSpike (std::int64_t first, std::int64_t last, float amount, float least, bool underVoice) noexcept override
    {
        spikes.push_back ({ first, last, amount, least, underVoice });
    }

    std::vector<Spike> spikes;
};

/** Through the mouth cleaner, with `orders (sample, module)` called for
    each sample a tenth of a second after it came in. */
Cleaned cleanTold (const juce::AudioBuffer<float>& in, float sensitivity,
                   const std::function<void (std::int64_t, MouthCleaner&)>& orders)
{
    return clean (in, sensitivity, sampleRate, {}, [&] (std::int64_t time, MouthCleaner& cleaner)
    {
        const std::int64_t sample = time - 1 - at (ordersLag);

        if (sample >= 0)
            orders (sample, cleaner);
    });
}

/** What the module finds in `in` and takes for a click at this Sensibilité, and what it makes of it. */
Cleaned cleanAndKeep (const juce::AudioBuffer<float>& in, float sensitivity, ToldSpikes& found)
{
    auto cleaned = clean (in, sensitivity, sampleRate, {}, [&] (std::int64_t time, MouthCleaner& cleaner)
    {
        if (time == 0)
            cleaner.setFindings (&found);
    });

    found.spikes.erase (std::remove_if (found.spikes.begin(), found.spikes.end(),
                                        [sensitivity] (const ToldSpikes::Spike& spike) { return spike.leastSensitivity > sensitivity; }),
                        found.spikes.end());
    return cleaned;
}

float largestDifference (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
{
    float largest = 0.0f;

    for (int i = 0; i < a.getNumSamples(); ++i)
        largest = juce::jmax (largest, std::abs (a.getSample (0, i) - b.getSample (0, i)));

    return largest;
}
} // namespace

TEST_CASE ("un clic ordonné est effacé comme s'il avait été trouvé", "[mouth]")
{
    for (const bool sung : { false, true })
    {
        INFO ((sung ? "sur une voyelle" : "dans un silence"));
        const auto scene = sung ? vowelScene() : silenceScene();

        // Left to the module, which says what it finds.
        ToldSpikes found;
        const auto alone = cleanAndKeep (scene.clicked, 0.5f, found);
        REQUIRE (found.spikes.size() == 2);
        REQUIRE (alone.everErasing);
        CHECK (found.spikes[0].underVoice == sung);

        // Sensibilité at 0: the module takes nothing. Whatever goes was ordered.
        REQUIRE (identical (scene.clicked, 0, clean (scene.clicked, 0.0f).out, 0));

        const auto told = cleanTold (scene.clicked, 0.0f, [&] (std::int64_t sample, MouthCleaner& cleaner)
        {
            if (sample < at (0.3) || sample > at (1.1))
                return;

            cleaner.claim (sample, sample);

            for (const auto& spike : found.spikes)
                if (spike.first == sample)
                    cleaner.orderClick (spike.first, spike.last, spike.amount, spike.underVoice);
        });

        CHECK (told.everErasing);
        CHECK (largestDifference (told.out, alone.out) <= 1.0e-6f);

        for (const double centre : scene.centres)
            CHECK (clickReductionDb (scene, told.out, centre) >= 12.0);
    }
}

TEST_CASE ("dans une étendue prise sans ordre, le clic trouvé par le module reste", "[mouth]")
{
    const auto scene = silenceScene();
    REQUIRE (clean (scene.clicked, 1.0f).everErasing);

    const auto told = cleanTold (scene.clicked, 1.0f, [] (std::int64_t sample, MouthCleaner& cleaner)
    {
        if (sample >= at (0.3) && sample <= at (0.8))
            cleaner.claim (sample, sample);
    });

    CHECK_FALSE (told.everErasing);
    CHECK (identical (scene.clicked, 0, told.out, 0));
}

TEST_CASE ("un clic ordonné sous une note : seul le haut part", "[mouth]")
{
    const auto scene = vowelScene();

    const auto tell = [&] (bool underVoice)
    {
        return cleanTold (scene.clicked, 0.0f, [&scene, underVoice] (std::int64_t sample, MouthCleaner& cleaner)
        {
            if (sample < at (0.4) || sample > at (1.0))
                return;

            cleaner.claim (sample, sample);

            for (const double centre : scene.centres)
                if (sample == at (centre - 0.0015))
                    cleaner.orderClick (sample, at (centre + 0.002), 0.95f, underVoice);
        });
    };

    const auto high = tell (true), all = tell (false);

    for (const double centre : scene.centres)
    {
        INFO ("clic à " << centre << " s");
        CHECK (clickReductionDb (scene, high.out, centre) >= 12.0);

        // The body of the vowel, at the click itself: kept when only the
        // high part goes, gone with the rest otherwise.
        const int start = at (centre - 0.0015), length = at (0.003);
        const double before = levelDb (scene.clean.getReadPointer (0, start), length);
        CHECK (levelDb (high.out.getReadPointer (0, start), length) == Approx (before).margin (0.5));
        CHECK (levelDb (all.out.getReadPointer (0, start), length) <= before - 15.0);
    }

    CHECK (sameAwayFrom (scene.clicked, high.out, scene.centres));
}

TEST_CASE ("bouche : un clic ordonné qui déborde de l'étendue prise finit sans à-coup", "[mouth]")
{
    // A steady hiss, where a hole would be heard; the order runs past the
    // end of what is claimed.
    const auto in = hiss (1.0, 0.1f);
    const int first = at (0.5), last = at (0.52), end = at (0.51);

    const auto told = cleanTold (in, 0.0f, [&] (std::int64_t sample, MouthCleaner& cleaner)
    {
        if (sample < at (0.3) || sample > end)
            return;

        cleaner.claim (sample, sample);

        if (sample == first)
            cleaner.orderClick (first, last, 0.9f, false);
    });

    // Erased where it was claimed, and back within a millisecond or so after.
    CHECK (levelDb (in.getReadPointer (0, first + 48), end - first - 96)
               - levelDb (told.out.getReadPointer (0, first + 48), end - first - 96) >= 15.0);

    for (int i = end + at (0.0015); i < in.getNumSamples(); ++i)
        REQUIRE (juce::exactlyEqual (told.out.getSample (0, i), in.getSample (0, i)));

    // No step larger than the hiss makes by itself.
    CHECK (largestStep (told.out) <= 1.05f * largestStep (in));
}

TEST_CASE ("bouche : des ordres hors de portée ne font rien", "[mouth]")
{
    const auto scene = silenceScene();
    const auto alone = clean (scene.clicked, 0.5f);

    const auto told = clean (scene.clicked, 0.5f, sampleRate, {}, [] (std::int64_t time, MouthCleaner& cleaner)
    {
        // Not heard yet; long gone; the wrong way round; no number at all.
        cleaner.claim (time + 1, time + 100000);
        cleaner.orderClick (time + 1, time + 200, 0.9f, false);
        cleaner.claim (time - 200000, time - 100000);
        cleaner.orderClick (time - 100000, time - 99000, 0.9f, true);
        cleaner.claim (time - 10, time - 20);
        cleaner.orderClick (time - 10, time - 20, 0.9f, false);
        cleaner.claim (std::numeric_limits<std::int64_t>::min(), -1);
        cleaner.orderClick (time - 100, time - 50, std::numeric_limits<float>::quiet_NaN(), false);
    });

    CHECK (identical (alone.out, 0, told.out, 0));
}
