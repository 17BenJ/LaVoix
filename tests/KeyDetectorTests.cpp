#include "music/KeyDetector.h"
#include "music/Scales.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

using Catch::Approx;
using Confidence = KeyDetector::Confidence;

namespace
{
constexpr double frameSeconds = 0.0027; // what the analysis delivers
constexpr float clearVoice = 0.95f;

/** Feeds the detector what the analysis would say of a singer, frame by frame. */
struct Singer
{
    explicit Singer (KeyDetector& detectorToFeed) : detector (detectorToFeed) {}

    void sing (double midiNote, double seconds, float clarity = clearVoice)
    {
        for (double t = 0.0; t < seconds; t += frameSeconds)
        {
            const double vibrato = vibratoCents * 0.01 * std::sin (2.0 * juce::MathConstants<double>::pi * 5.5 * clock);
            detector.push (true, (float) (midiNote + offsetCents * 0.01 + vibrato), clarity, (float) frameSeconds);
            clock += frameSeconds;
        }
    }

    void rest (double seconds)
    {
        for (double t = 0.0; t < seconds; t += frameSeconds)
        {
            detector.push (false, 0.0f, 0.0f, (float) frameSeconds);
            clock += frameSeconds;
        }
    }

    void slide (double fromNote, double toNote, double seconds)
    {
        for (double t = 0.0; t < seconds; t += frameSeconds)
        {
            detector.push (true, (float) (fromNote + (toNote - fromNote) * t / seconds), clearVoice, (float) frameSeconds);
            clock += frameSeconds;
        }
    }

    /** Notes held 0.3 s each, 10 ms of consonant between two. */
    void melody (int base, const std::vector<int>& steps, double gap = 0.01)
    {
        for (const int step : steps)
        {
            sing (base + step, 0.3);

            if (gap > 0.0)
                rest (gap);
        }
    }

    KeyDetector& detector;
    double offsetCents = 0.0;  // every note this far off
    double vibratoCents = 0.0; // and wavering by this much, 5.5 times a second
    double clock = 0.0;
};

// Up and down the scale twice, then the chord.
const std::vector<int> majorPhrase { 0, 2, 4, 5, 7, 9, 11, 12, 11, 9, 7, 5, 4, 2, 0,
                                     0, 2, 4, 5, 7, 9, 11, 12, 11, 9, 7, 5, 4, 2, 0,
                                     0, 4, 7, 12, 7, 4, 0 };

// The same for a natural minor scale, with the fifth dwelt on.
const std::vector<int> minorPhrase { 0, 2, 3, 5, 7, 8, 10, 12, 10, 8, 7, 5, 3, 2, 0,
                                     0, 2, 3, 5, 7, 8, 10, 12, 10, 8, 7, 5, 3, 2, 0,
                                     0, 3, 7, 12, 7, 3, 0, 7, 7, 0, 7, 7 };

void singInMajor (Singer& singer, int tonic)
{
    singer.melody (60 + tonic, majorPhrase);
    singer.sing (60 + tonic, 1.0);
}

void singInMinor (Singer& singer, int tonic)
{
    singer.sing (57 + tonic - 9, 1.0);
    singer.rest (0.01);
    singer.melody (57 + tonic - 9, minorPhrase);
    singer.sing (57 + tonic - 9, 1.0);
}

scales::Mask majorMask (int tonic)
{
    return scales::maskFor (tonic, scales::Type::major, 0);
}
} // namespace

TEST_CASE ("une mélodie en Do majeur donne Do majeur", "[key]")
{
    KeyDetector detector;
    Singer singer (detector);
    singInMajor (singer, 0);

    const auto estimate = detector.getEstimate();
    CHECK (estimate.confidence == Confidence::sure);
    CHECK (estimate.tonic == 0);
    CHECK_FALSE (estimate.minor);
    CHECK (estimate.mask == majorMask (0));
    CHECK (detector.getListenedSeconds() >= 6.0f);
}

TEST_CASE ("les mêmes notes centrées sur La donnent La mineur", "[key]")
{
    KeyDetector detector;
    Singer singer (detector);
    singInMinor (singer, 9);

    const auto estimate = detector.getEstimate();
    CHECK (estimate.confidence == Confidence::sure);
    CHECK (estimate.tonic == 9);
    CHECK (estimate.minor);
    CHECK (estimate.mask == majorMask (0));
}

TEST_CASE ("toutes les tonalités majeures et mineures sont retrouvées", "[key]")
{
    for (int tonic = 0; tonic < 12; ++tonic)
    {
        INFO ("tonique " << tonic);

        KeyDetector detector;
        Singer inMajor (detector);
        singInMajor (inMajor, tonic);

        auto estimate = detector.getEstimate();
        CHECK (estimate.confidence == Confidence::sure);
        CHECK (estimate.tonic == tonic);
        CHECK_FALSE (estimate.minor);
        CHECK (estimate.mask == majorMask (tonic));

        detector.reset();
        Singer inMinor (detector);
        singInMinor (inMinor, tonic);

        estimate = detector.getEstimate();
        CHECK (estimate.confidence == Confidence::sure);
        CHECK (estimate.tonic == tonic);
        CHECK (estimate.minor);
        CHECK (estimate.mask == majorMask ((tonic + 3) % 12));
    }
}

TEST_CASE ("chanter un peu faux, avec du vibrato, ne change pas la gamme trouvée", "[key]")
{
    KeyDetector detector;
    Singer singer (detector);
    singer.offsetCents = -20.0;
    singer.vibratoCents = 30.0;

    singInMajor (singer, 3);
    singer.rest (0.01);
    singInMajor (singer, 3);

    auto estimate = detector.getEstimate();
    CHECK (estimate.confidence == Confidence::sure);
    CHECK (estimate.tonic == 3);
    CHECK_FALSE (estimate.minor);
    CHECK (estimate.mask == majorMask (3));

    detector.reset();
    Singer other (detector);
    other.offsetCents = 20.0;
    other.vibratoCents = 30.0;

    singInMinor (other, 6);
    other.rest (0.01);
    singInMinor (other, 6);

    estimate = detector.getEstimate();
    CHECK (estimate.confidence == Confidence::sure);
    CHECK (estimate.tonic == 6);
    CHECK (estimate.minor);
    CHECK (estimate.mask == majorMask (9));
}

TEST_CASE ("des notes liées, sans silence entre elles, sont entendues aussi", "[key]")
{
    KeyDetector detector;
    Singer singer (detector);
    singer.melody (60, majorPhrase, 0.0);
    singer.sing (60, 1.0);

    const auto estimate = detector.getEstimate();
    CHECK (estimate.confidence == Confidence::sure);
    CHECK (estimate.tonic == 0);
    CHECK (estimate.mask == majorMask (0));
}

TEST_CASE ("cinq notes ne suffisent pas pour être sûr", "[key]")
{
    // Sol La Si Ré Mi belong to Sol, Ré and Do majeur alike.
    KeyDetector detector;
    Singer singer (detector);
    const std::vector<int> pentatonic { 0, 2, 4, 7, 9, 12, 9, 7, 4, 2 };

    while (singer.clock < 20.0)
    {
        singer.melody (67, pentatonic);
        REQUIRE (detector.getEstimate().confidence != Confidence::sure);
    }

    // Shown as the likeliest of the three: the one the melody rests on.
    const auto estimate = detector.getEstimate();
    CHECK (estimate.confidence == Confidence::probable);
    CHECK (estimate.mask == majorMask (7));
    CHECK (estimate.tonic == 7);
}

TEST_CASE ("sans la note qui départage deux gammes voisines, la gamme reste probable", "[key]")
{
    // Sol majeur without its Fa♯: Do majeur would hold these notes just as well.
    KeyDetector detector;
    Singer singer (detector);
    const std::vector<int> withoutSeventh { 0, 2, 4, 5, 7, 9, 7, 5, 4, 2, 0, 4, 7, 4 };

    while (singer.clock < 20.0)
        singer.melody (67, withoutSeventh);

    const auto estimate = detector.getEstimate();
    CHECK (estimate.confidence == Confidence::probable);
    CHECK (estimate.mask == majorMask (7));
}

TEST_CASE ("trop de notes hors de la gamme : elle reste probable", "[key]")
{
    // Do majeur with one note in eight a Do♯, and another a Sol♯.
    KeyDetector detector;
    Singer singer (detector);

    while (singer.clock < 30.0)
        singer.melody (60, { 0, 2, 4, 5, 7, 9, 11, 12, 1, 11, 9, 7, 5, 4, 2, 8 });

    const auto estimate = detector.getEstimate();
    CHECK (estimate.confidence == Confidence::probable);
    CHECK (estimate.mask == majorMask (0));
}

TEST_CASE ("trop peu de chant : aucune gamme", "[key]")
{
    KeyDetector detector;
    Singer singer (detector);
    singer.melody (60, { 0, 4, 7, 5 });

    CHECK (detector.getListenedSeconds() < 1.5f);

    const auto estimate = detector.getEstimate();
    CHECK (estimate.confidence == Confidence::none);
    CHECK (estimate.mask == scales::allNotes);
}

TEST_CASE ("six secondes au moins pour être sûr", "[key]")
{
    KeyDetector detector;
    Singer singer (detector);
    singer.melody (60, { 0, 2, 4, 5, 7, 9, 11, 12, 11, 9, 7, 5, 4, 2, 0 });

    REQUIRE (detector.getListenedSeconds() >= 1.5f);
    REQUIRE (detector.getListenedSeconds() < 6.0f);

    const auto estimate = detector.getEstimate();
    CHECK (estimate.confidence == Confidence::probable);
    CHECK (estimate.mask == majorMask (0));
}

TEST_CASE ("les glissés ne comptent pas", "[key]")
{
    KeyDetector detector;
    Singer singer (detector);

    for (int i = 0; i < 3; ++i)
    {
        singer.slide (55.0, 67.0, 0.5);
        singer.slide (67.0, 55.0, 0.5);
    }

    CHECK (detector.getListenedSeconds() < 0.2f);
}

TEST_CASE ("un glissé lent compte peu", "[key]")
{
    // 8 semitones a second: slow enough to dwell near each note it crosses.
    KeyDetector detector;
    Singer singer (detector);

    for (int i = 0; i < 3; ++i)
    {
        singer.slide (55.0, 63.0, 1.0);
        singer.slide (63.0, 55.0, 1.0);
    }

    CHECK (detector.getListenedSeconds() < 1.5f); // of six seconds
}

TEST_CASE ("trois notes ne suffisent pas, même si une seule gamme les contient", "[key]")
{
    // Do, Fa and Si together belong to Do majeur alone.
    KeyDetector detector;
    Singer singer (detector);

    while (singer.clock < 20.0)
        singer.melody (60, { 0, 5, 11, 5 });

    const auto estimate = detector.getEstimate();
    CHECK (estimate.confidence == Confidence::probable);
    CHECK (estimate.mask == majorMask (0));
}

TEST_CASE ("ce qui n'est pas une note claire est ignoré", "[key]")
{
    KeyDetector detector;
    Singer singer (detector);

    singer.rest (3.0);
    CHECK (juce::exactlyEqual (detector.getListenedSeconds(), 0.0f));

    singer.sing (60.0, 3.0, 0.5f);
    CHECK (juce::exactlyEqual (detector.getListenedSeconds(), 0.0f));

    // A note right between two semitones says nothing about the scale.
    singer.sing (60.5, 3.0);
    CHECK (detector.getListenedSeconds() < 0.05f);

    // Nonsense from upstream does no harm.
    detector.push (true, std::numeric_limits<float>::quiet_NaN(), clearVoice, (float) frameSeconds);
    detector.push (true, 1.0e9f, clearVoice, (float) frameSeconds);
    detector.push (true, 60.0f, clearVoice, -1.0f);
    CHECK (std::isfinite (detector.getListenedSeconds()));
    CHECK (detector.getListenedSeconds() < 0.05f);
}

TEST_CASE ("reset de la détection de gamme", "[key]")
{
    KeyDetector detector;
    Singer singer (detector);
    singInMajor (singer, 0);
    REQUIRE (detector.getEstimate().confidence == Confidence::sure);

    detector.reset();
    CHECK (juce::exactlyEqual (detector.getListenedSeconds(), 0.0f));
    CHECK (detector.getEstimate().confidence == Confidence::none);
    CHECK (detector.getEstimate().mask == scales::allNotes);

    // And it listens afresh: another key, no memory of the first.
    Singer again (detector);
    singInMajor (again, 6);
    CHECK (detector.getEstimate().tonic == 6);
    CHECK (detector.getEstimate().confidence == Confidence::sure);
}

TEST_CASE ("le temps écouté est le temps passé sur des notes tenues", "[key]")
{
    KeyDetector detector;
    Singer singer (detector);
    singer.sing (69.0, 2.0);

    // Two seconds, less the moment it takes to call the note steady.
    CHECK (detector.getListenedSeconds() == Approx (1.95f).margin (0.03));
}
