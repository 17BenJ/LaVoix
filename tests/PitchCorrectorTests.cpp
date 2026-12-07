#include "dsp/PitchCorrector.h"
#include "music/Scales.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <vector>

using Catch::Approx;

namespace
{
constexpr double twoPi = juce::MathConstants<double>::twoPi;

struct Sung
{
    std::vector<float> correction; // what process() returned, cycle by cycle
    std::vector<float> corrected;  // the note sung plus that correction
    std::vector<float> target;     // getTargetNote() after each cycle

    float last() const { return correction.back(); }
};

/** Sings `noteAt (seconds)` for a while, one cycle of the voice at a time. */
template <typename Contour>
Sung sing (PitchCorrector& corrector, Contour&& noteAt, double seconds, double cycleSeconds = 0.005)
{
    Sung sung;
    const int cycles = (int) std::lround (seconds / cycleSeconds);

    for (int i = 0; i < cycles; ++i)
    {
        const float note = (float) noteAt (i * cycleSeconds);
        const float correction = corrector.process (true, note, (float) cycleSeconds);
        sung.correction.push_back (correction);
        sung.corrected.push_back (note + correction);
        sung.target.push_back (corrector.getTargetNote());
    }

    return sung;
}

Sung hold (PitchCorrector& corrector, double note, double seconds, double cycleSeconds = 0.005)
{
    return sing (corrector, [note] (double) { return note; }, seconds, cycleSeconds);
}

void rest (PitchCorrector& corrector, double seconds, double cycleSeconds = 0.005)
{
    const int cycles = (int) std::lround (seconds / cycleSeconds);

    for (int i = 0; i < cycles; ++i)
        REQUIRE (juce::exactlyEqual (corrector.process (false, 0.0f, (float) cycleSeconds), 0.0f));
}

PitchCorrector::Settings settingsWith (float speed, float humanize, float amount = 1.0f,
                                       scales::Mask mask = scales::allNotes)
{
    PitchCorrector::Settings settings;
    settings.speed = speed;
    settings.humanize = humanize;
    settings.amount = amount;
    settings.mask = mask;
    return settings;
}

PitchCorrector correctorWith (float speed, float humanize, float amount = 1.0f, scales::Mask mask = scales::allNotes)
{
    PitchCorrector corrector;
    corrector.setSettings (settingsWith (speed, humanize, amount, mask));
    return corrector;
}

const scales::Mask doMajeur = scales::maskFor (0, scales::Type::major, 0);
} // namespace

TEST_CASE ("hard-tune : la correction est immédiate, vers le demi-ton le plus proche", "[corrector]")
{
    auto corrector = correctorWith (1.0f, 0.0f);
    CHECK (juce::exactlyEqual (corrector.getTargetNote(), -1.0f));
    CHECK (juce::exactlyEqual (corrector.getSungNote(), -1.0f));
    CHECK (juce::exactlyEqual (corrector.getCorrectedNote(), -1.0f));

    const float first = corrector.process (true, 68.65f, 0.005f);
    CHECK (first == Approx (0.35f).margin (0.001));
    CHECK (corrector.getTargetNote() == Approx (69.0f));
    CHECK (corrector.getSungNote() == Approx (68.65f).margin (0.001));
    CHECK (corrector.getCorrectedNote() == Approx (69.0f).margin (0.001));

    const float second = corrector.process (true, 69.2f, 0.005f);
    CHECK (second == Approx (-0.2f).margin (0.001));
}

TEST_CASE ("Vitesse : de l'instantané au très lent", "[corrector]")
{
    // 50 %: a time constant of about 71 ms.
    auto medium = correctorWith (0.5f, 0.0f);
    CHECK (hold (medium, 68.65, 0.07).last() >= 0.55f * 0.35f);
    CHECK (medium.process (true, 68.65f, 0.005f) <= 0.70f * 0.35f);
    CHECK (hold (medium, 68.65, 0.33).last() >= 0.99f * 0.35f);

    // 0 %: 400 ms.
    auto slow = correctorWith (0.0f, 0.0f);
    const float after = hold (slow, 68.65, 0.4).last();
    CHECK (after >= 0.55f * 0.35f);
    CHECK (after <= 0.70f * 0.35f);

    // Faster settings correct sooner, all the way up.
    float previous = 0.0f;

    for (float speed : { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f })
    {
        auto corrector = correctorWith (speed, 0.0f);
        const float reached = hold (corrector, 68.65, 0.05).last();
        INFO ("vitesse " << speed);
        CHECK (reached > previous);
        previous = reached;
    }
}

TEST_CASE ("pas de sautillement entre deux notes voisines", "[corrector]")
{
    auto corrector = correctorWith (1.0f, 0.0f);

    // Wavering around the midpoint between La and La♯: the first choice stays.
    const auto wavering = sing (corrector, [] (double t) { return ((int) (t / 0.1)) % 2 == 0 ? 69.4 : 69.6; }, 2.0);

    for (const float target : wavering.target)
        REQUIRE (target == Approx (69.0f));

    // Clearly past the midpoint: the target moves…
    CHECK (hold (corrector, 69.7, 0.3).target.back() == Approx (70.0f));

    // …and does not come back for as little.
    CHECK (hold (corrector, 69.4, 0.3).target.back() == Approx (70.0f));
    CHECK (hold (corrector, 69.3, 0.3).target.back() == Approx (69.0f));
}

TEST_CASE ("Humaniser garde le vibrato et corrige le centre de la note", "[corrector]")
{
    const auto vibrato = [] (double t) { return 69.1 + 0.4 * std::sin (twoPi * 5.5 * t); };

    auto natural = correctorWith (1.0f, 1.0f);
    const auto kept = sing (natural, vibrato, 2.0);

    float lowest = 1.0e9f, highest = -1.0e9f;
    double sum = 0.0;
    int count = 0;

    for (size_t i = 100; i < kept.corrected.size(); ++i) // from 0.5 s on
    {
        lowest = juce::jmin (lowest, kept.corrected[i]);
        highest = juce::jmax (highest, kept.corrected[i]);
        sum += kept.corrected[i];
        ++count;
    }

    CHECK (highest - lowest >= 0.9f * 0.8f);
    CHECK (highest - lowest <= 1.05f * 0.8f);
    CHECK (sum / count == Approx (69.0).margin (0.03));

    // Humaniser at 0: every wobble is flattened.
    auto robot = correctorWith (1.0f, 0.0f);
    const auto flat = sing (robot, vibrato, 2.0);

    for (const float note : flat.corrected)
        REQUIRE (note == Approx (69.0f).margin (0.001));
}

TEST_CASE ("Humaniser à mi-course garde la moitié du vibrato", "[corrector]")
{
    auto corrector = correctorWith (1.0f, 0.5f);
    const auto sung = sing (corrector, [] (double t) { return 69.1 + 0.4 * std::sin (twoPi * 5.5 * t); }, 2.0);

    float lowest = 1.0e9f, highest = -1.0e9f;

    for (size_t i = 100; i < sung.corrected.size(); ++i)
    {
        lowest = juce::jmin (lowest, sung.corrected[i]);
        highest = juce::jmax (highest, sung.corrected[i]);
    }

    CHECK (highest - lowest == Approx (0.4f).margin (0.06));
}

TEST_CASE ("un changement de note chanté juste n'est pas déformé", "[corrector]")
{
    // La then Si, both in tune. Whatever the settings, there is nothing to
    // correct once the new note is there; with Humaniser up, not even
    // during the jump.
    const auto jump = [] (double t) { return t < 0.5 ? 69.0 : 71.0; };

    for (float speed : { 0.5f, 1.0f })
    {
        auto corrector = correctorWith (speed, 1.0f);
        const auto sung = sing (corrector, jump, 1.0);
        INFO ("vitesse " << speed);

        for (const float correction : sung.correction)
            REQUIRE (std::abs (correction) <= 0.05f);
    }

    auto robot = correctorWith (1.0f, 0.0f);
    const auto stepped = sing (robot, jump, 1.0);
    CHECK (std::abs (stepped.correction[100 + 20]) <= 0.001f); // 100 ms after the jump
    CHECK (stepped.target.back() == Approx (71.0f));
}

TEST_CASE ("Humaniser : un glissé entre deux notes reste un glissé", "[corrector]")
{
    // From La to Si in 200 ms, in tune at both ends.
    const auto glide = [] (double t) { return t < 0.4 ? 69.0 : t < 0.6 ? 69.0 + 2.0 * (t - 0.4) / 0.2 : 71.0; };

    auto natural = correctorWith (1.0f, 1.0f);
    const auto kept = sing (natural, glide, 1.0);

    // While the voice is only just leaving La it could as well be a sharp
    // La: the glide is held back a little, never broken into steps.
    for (const float correction : kept.correction)
        REQUIRE (std::abs (correction) <= 0.25f);

    for (size_t i = 1; i < kept.corrected.size(); ++i)
        REQUIRE (kept.corrected[i] >= kept.corrected[i - 1] - 0.001f);

    CHECK (kept.corrected.back() == Approx (71.0f).margin (0.02));

    // Hard-tune turns the same glide into steps: always on a note.
    auto robot = correctorWith (1.0f, 0.0f);
    const auto stepped = sing (robot, glide, 1.0);

    for (const float note : stepped.corrected)
        REQUIRE (std::abs (note - std::round (note)) <= 0.001f);
}

TEST_CASE ("Humaniser : une voix toujours trop basse est ramenée sur la note, et l'écart appris sert à la note suivante", "[corrector]")
{
    auto corrector = correctorWith (1.0f, 1.0f);

    const auto first = hold (corrector, 68.7, 0.6);
    CHECK (first.target.back() == Approx (69.0f));
    CHECK (first.corrected.back() == Approx (69.0f).margin (0.02));

    // Starting from nothing, the centre of a note takes a moment to be known.
    CHECK (first.correction.front() <= 0.05f);

    const auto second = hold (corrector, 70.7, 0.6);
    CHECK (second.target.back() == Approx (71.0f));
    CHECK (second.corrected[20] == Approx (71.0f).margin (0.1)); // 100 ms into the note
    CHECK (second.corrected.back() == Approx (71.0f).margin (0.02));
}

TEST_CASE ("Quantité dose la correction", "[corrector]")
{
    auto full = correctorWith (0.5f, 0.5f, 1.0f);
    auto half = correctorWith (0.5f, 0.5f, 0.5f);
    auto none = correctorWith (0.5f, 0.5f, 0.0f);

    const float atFull = hold (full, 68.65, 1.5).last();
    const float atHalf = hold (half, 68.65, 1.5).last();

    CHECK (atFull == Approx (0.35f).margin (0.005));
    CHECK (atHalf == Approx (0.5f * atFull).epsilon (0.01));

    for (const float correction : hold (none, 68.65, 0.5).correction)
        REQUIRE (juce::exactlyEqual (correction, 0.0f));

    // The target is still shown.
    CHECK (none.getTargetNote() == Approx (69.0f));
}

TEST_CASE ("consonnes, souffles et silences ne sont pas corrigés", "[corrector]")
{
    auto corrector = correctorWith (0.5f, 0.0f);
    const float before = hold (corrector, 68.65, 0.1).last();
    REQUIRE (before > 0.1f);

    // A short consonant: nothing is corrected meanwhile, nothing is forgotten.
    rest (corrector, 0.02);
    CHECK (corrector.getTargetNote() == Approx (69.0f));
    CHECK (corrector.process (true, 68.65f, 0.005f) >= before);

    // A real silence: the next note starts afresh.
    rest (corrector, 0.065);
    CHECK (juce::exactlyEqual (corrector.getTargetNote(), -1.0f));
    CHECK (juce::exactlyEqual (corrector.getSungNote(), -1.0f));
    CHECK (juce::exactlyEqual (corrector.getCorrectedNote(), -1.0f));
    CHECK (corrector.process (true, 68.65f, 0.005f) <= 0.1f * 0.35f);
}

TEST_CASE ("la note visée appartient à la gamme", "[corrector]")
{
    auto inScale = correctorWith (1.0f, 0.0f, 1.0f, doMajeur);
    CHECK (hold (inScale, 61.2, 0.05).target.back() == Approx (62.0f));

    inScale.reset();
    CHECK (hold (inScale, 60.8, 0.05).target.back() == Approx (60.0f));

    // Hysteresis is counted on the way from one note of the scale to the
    // next: sliding up from Do, the voice has to go 65 % of the way to Ré.
    const auto slide = [] (double from, double to)
    {
        return [from, to] (double seconds) { return from + (to - from) * juce::jmin (1.0, seconds / 0.1); };
    };

    inScale.reset();
    hold (inScale, 60.0, 0.1);
    CHECK (sing (inScale, slide (60.0, 61.2), 0.4).target.back() == Approx (60.0f));
    CHECK (sing (inScale, slide (61.2, 61.4), 0.4).target.back() == Approx (62.0f));

    // Jumping there in one go is no slide: a new note, the nearest one.
    inScale.reset();
    hold (inScale, 60.0, 0.1);
    CHECK (hold (inScale, 61.2, 0.3).target.back() == Approx (62.0f));

    // A scale of one note: every La is a target, the nearest one wins.
    auto onlyLa = correctorWith (1.0f, 0.0f, 1.0f, (scales::Mask) (1u << 9));
    const auto pulled = hold (onlyLa, 64.0, 0.05);
    CHECK (pulled.target.back() == Approx (69.0f));
    CHECK (pulled.last() == Approx (5.0f).margin (0.001));

    // An empty scale is no scale: nearest semitone.
    auto empty = correctorWith (1.0f, 0.0f, 1.0f, (scales::Mask) 0);
    CHECK (hold (empty, 64.3, 0.05).target.back() == Approx (64.0f));

    // …with the same reluctance to change note as any other scale.
    CHECK (hold (empty, 64.6, 0.3).target.back() == Approx (64.0f));
    CHECK (hold (empty, 64.7, 0.3).target.back() == Approx (65.0f));
}

TEST_CASE ("changer de gamme en pleine note rechoisit la cible", "[corrector]")
{
    auto corrector = correctorWith (1.0f, 0.0f);
    CHECK (hold (corrector, 61.1, 0.2).target.back() == Approx (61.0f));

    corrector.setSettings (settingsWith (1.0f, 0.0f, 1.0f, doMajeur));
    corrector.process (true, 61.1f, 0.005f);
    CHECK (corrector.getTargetNote() == Approx (62.0f));

    // A target that is still in the new scale stays.
    corrector.reset();
    corrector.setSettings (settingsWith (1.0f, 0.0f));
    hold (corrector, 62.4, 0.2);
    REQUIRE (corrector.getTargetNote() == Approx (62.0f));
    corrector.setSettings (settingsWith (1.0f, 0.0f, 1.0f, doMajeur));
    corrector.process (true, 62.4f, 0.005f);
    CHECK (corrector.getTargetNote() == Approx (62.0f));
}

TEST_CASE ("la correction ne dépend pas de la durée des cycles", "[corrector]")
{
    for (float humanize : { 0.0f, 1.0f })
    {
        auto fine = correctorWith (0.5f, humanize);
        auto coarse = correctorWith (0.5f, humanize);

        const auto inFine = hold (fine, 68.65, 0.2, 0.002);
        const auto inCoarse = hold (coarse, 68.65, 0.2, 0.008);

        for (int milliseconds : { 48, 96, 200 })
        {
            const float a = inFine.correction[(size_t) (milliseconds / 2 - 1)];
            const float b = inCoarse.correction[(size_t) (milliseconds / 8 - 1)];
            INFO ("humaniser " << humanize << ", à " << milliseconds << " ms : " << a << " et " << b);

            // With Humaniser the correction is two smoothings in a row; it
            // starts from nothing, so early on a few ms of difference show.
            const double tolerance = humanize > 0.0f && milliseconds < 96 ? 0.15 : 0.05;
            CHECK (a == Approx (b).epsilon (tolerance));
            CHECK (a > 0.0f);
        }
    }
}

TEST_CASE ("la correction reste bornée, quoi qu'il arrive", "[corrector]")
{
    juce::Random random (11);
    PitchCorrector corrector;

    for (int i = 0; i < 20000; ++i)
    {
        if (i % 50 == 0)
            corrector.setSettings (settingsWith (random.nextFloat() * 3.0f - 1.0f, random.nextFloat() * 3.0f - 1.0f,
                                                 random.nextFloat() * 3.0f - 1.0f, (scales::Mask) random.nextInt (4096)));

        const float note = 30.0f + 70.0f * random.nextFloat();
        const float correction = corrector.process (random.nextInt (10) != 0, note, 0.001f + 0.01f * random.nextFloat());

        REQUIRE (std::isfinite (correction));
        REQUIRE (std::abs (correction) <= 12.0f);
    }

    // Nonsense from upstream is treated as silence.
    corrector.reset();
    corrector.setSettings (settingsWith (1.0f, 0.0f));
    CHECK (juce::exactlyEqual (corrector.process (true, std::numeric_limits<float>::quiet_NaN(), 0.005f), 0.0f));
    CHECK (juce::exactlyEqual (corrector.process (true, std::numeric_limits<float>::infinity(), 0.005f), 0.0f));
    CHECK (juce::exactlyEqual (corrector.process (true, 68.65f, std::numeric_limits<float>::quiet_NaN()), 0.0f));
    CHECK (juce::exactlyEqual (corrector.process (true, 68.65f, -1.0f), 0.0f));
    CHECK (corrector.process (true, 68.65f, 0.005f) == Approx (0.35f).margin (0.001));
}

TEST_CASE ("ce que la fenêtre affichera : note chantée, note visée, note corrigée", "[corrector]")
{
    auto corrector = correctorWith (1.0f, 0.0f);
    hold (corrector, 68.65, 0.3);

    CHECK (corrector.getSungNote() == Approx (68.65f).margin (0.005));
    CHECK (corrector.getTargetNote() == Approx (69.0f));
    CHECK (corrector.getCorrectedNote() == Approx (69.0f).margin (0.005));

    // The sung note shown is smoothed over a few cycles, not jumpy.
    corrector.process (true, 68.95f, 0.005f);
    CHECK (corrector.getSungNote() > 68.66f);
    CHECK (corrector.getSungNote() < 68.80f);

    corrector.reset();
    CHECK (juce::exactlyEqual (corrector.getTargetNote(), -1.0f));
    CHECK (juce::exactlyEqual (corrector.getSungNote(), -1.0f));
}

namespace
{
/** A note measured cycle after cycle by the shifter, as it really comes
    out at the start of a note sung on "a": the first cycles are read
    wrong, then the reading settles on what is sung. */
struct Onset
{
    float sung;                  // what the singer really sings
    float cycleSeconds;
    std::vector<float> measured; // the first cycles, as measured
};

const Onset highDo { 83.75f, 0.00097f, { 81.24f, 83.11f, 85.59f, 83.31f, 83.04f, 84.31f, 83.51f,
                                         83.49f, 84.10f, 83.75f, 83.57f, 83.83f, 83.76f, 83.68f } };
const Onset middleLa { 68.75f, 0.0023f, { 67.70f, 68.21f, 69.13f, 68.61f, 68.75f, 68.79f, 68.72f, 68.76f } };

/** Plays the onset, then the steady note, and tells what was played: the
    note really sung plus the correction, cycle by cycle. */
Sung singOnset (PitchCorrector& corrector, const Onset& onset, double seconds)
{
    Sung sung;
    const int cycles = (int) std::lround (seconds / onset.cycleSeconds);

    for (int i = 0; i < cycles; ++i)
    {
        const float measured = i < (int) onset.measured.size() ? onset.measured[(size_t) i] : onset.sung;
        const float correction = corrector.process (true, measured, onset.cycleSeconds);
        sung.correction.push_back (correction);
        sung.corrected.push_back (onset.sung + correction);
        sung.target.push_back (corrector.getTargetNote());
    }

    return sung;
}

const scales::Mask laMineur = scales::maskFor (9, scales::Type::minor, 0);
} // namespace

TEST_CASE ("début de note mal mesuré : aucun cycle n'est tiré vers une fausse note", "[corrector]")
{
    for (const auto* onset : { &highDo, &middleLa })
    {
        INFO ("note chantée : " << onset->sung);
        auto corrector = correctorWith (1.0f, 0.0f);
        const auto played = singOnset (corrector, *onset, 0.2);
        const float right = std::round (onset->sung);

        for (size_t i = 0; i < played.corrected.size(); ++i)
        {
            INFO ("cycle " << i << ", à " << (float) i * onset->cycleSeconds * 1000.0f << " ms");

            // While the reading settles: never far from the right note.
            CHECK (std::abs (played.corrected[i] - right) <= 0.6f);

            // 15 ms into the note, the right one is aimed at and reached.
            if ((float) i * onset->cycleSeconds >= 0.015f)
            {
                CHECK (played.target[i] == Approx (right));
                CHECK (std::abs (played.corrected[i] - right) <= 0.1f);
            }
        }
    }
}

TEST_CASE ("après une consonne, même brève, la note est une nouvelle note", "[corrector]")
{
    SECTION ("un grand saut : la nouvelle note n'est jamais tirée vers l'ancienne")
    {
        auto corrector = correctorWith (1.0f, 0.0f, 1.0f, laMineur);
        hold (corrector, 45.0, 0.3);
        rest (corrector, 0.03);

        const auto after = hold (corrector, 64.1, 0.2, 0.003);

        for (size_t i = 0; i < after.corrected.size(); ++i)
        {
            INFO ("cycle " << i);
            CHECK (after.target[i] == Approx (64.0f));
            CHECK (after.corrected[i] == Approx (64.0f).margin (0.02));
        }
    }

    SECTION ("aux réglages d'origine non plus")
    {
        auto corrector = correctorWith (0.5f, 0.5f, 1.0f, laMineur);
        hold (corrector, 45.0, 0.3);
        rest (corrector, 0.03);

        for (const float correction : hold (corrector, 64.1, 0.2, 0.003).correction)
        {
            CHECK (correction <= 0.02f);
            CHECK (correction >= -0.12f);
        }
    }

    SECTION ("une note voisine : la plus proche, pas celle d'avant")
    {
        // Do, a 10 ms consonant, then a note nearer Ré than Do. Tied to the
        // Do without the consonant, it would count as a slide away from it.
        auto corrector = correctorWith (1.0f, 0.0f, 1.0f, doMajeur);
        hold (corrector, 60.0, 0.3);
        rest (corrector, 0.01);

        const auto after = hold (corrector, 61.2, 0.1);
        CHECK (after.target.front() == Approx (62.0f));
        CHECK (after.corrected.front() == Approx (62.0f).margin (0.02));
    }
}

TEST_CASE ("un saut de note sans reprendre son souffle n'est pas tiré vers l'ancienne note", "[corrector]")
{
    auto corrector = correctorWith (1.0f, 0.0f, 1.0f, laMineur);
    hold (corrector, 57.0, 0.3, 0.003);

    const auto after = hold (corrector, 64.1, 0.2, 0.003);

    // The first cycle could be one cycle read wrong: it is left alone.
    CHECK (std::abs (after.correction.front()) <= 0.02f);

    // The second says it is a new note.
    for (size_t i = 1; i < after.corrected.size(); ++i)
    {
        INFO ("cycle " << i);
        CHECK (after.target[i] == Approx (64.0f));
        CHECK (after.corrected[i] == Approx (64.0f).margin (0.02));
    }
}

TEST_CASE ("une mesure aberrante au milieu d'une note ne déplace rien", "[corrector]")
{
    auto corrector = correctorWith (1.0f, 0.0f);
    hold (corrector, 68.75, 0.3, 0.0023);

    // One cycle read two semitones off: the note sung has not moved, and
    // that cycle must not be dragged two semitones to make up for it. It
    // gets what its neighbours get.
    const float stray = corrector.process (true, 70.8f, 0.0023f);
    CHECK (stray == Approx (0.25f).margin (0.02));
    CHECK (corrector.getTargetNote() == Approx (69.0f));

    const auto after = hold (corrector, 68.75, 0.1, 0.0023);

    for (size_t i = 0; i < after.corrected.size(); ++i)
    {
        CHECK (after.target[i] == Approx (69.0f));
        CHECK (after.corrected[i] == Approx (69.0f).margin (0.02));
    }
}

TEST_CASE ("un cycle perdu au milieu d'une note ne fait rien oublier", "[corrector]")
{
    auto corrector = correctorWith (0.5f, 0.5f);
    const float before = hold (corrector, 60.3, 0.6).last();
    REQUIRE (before < -0.2f);

    REQUIRE (juce::exactlyEqual (corrector.process (false, 0.0f, 0.005f), 0.0f));
    CHECK (corrector.getTargetNote() == Approx (60.0f));

    const auto after = hold (corrector, 60.3, 0.1);

    for (size_t i = 0; i < after.correction.size(); ++i)
    {
        CHECK (after.target[i] == Approx (60.0f));
        CHECK (after.correction[i] == Approx (before).margin (0.01));
    }
}

TEST_CASE ("une voix qui ne se pose pas : la cible ne papillonne pas longtemps", "[corrector]")
{
    // A rough voice: two readings 0.7 semitone apart, in turn, around the
    // middle between two notes. They never agree; after 30 ms the smoothed
    // note decides, and stays decided.
    auto corrector = correctorWith (1.0f, 0.0f);
    const auto sung = sing (corrector, [] (double seconds) { return std::lround (seconds / 0.005) % 2 == 0 ? 60.2 : 60.9; },
                            0.5);

    int changes = 0;

    for (size_t i = 10; i + 1 < sung.target.size(); ++i)
        changes += juce::exactlyEqual (sung.target[i], sung.target[i + 1]) ? 0 : 1;

    CHECK (changes == 0);
}

TEST_CASE ("une note qui met 20 ms à se poser : la cible attend qu'elle y soit", "[corrector]")
{
    // The reading climbs for 20 ms before it shows what is sung: the note
    // first looks nearer the one below. Watched for 30 ms, it is not held
    // to that first impression.
    const auto climbing = [] (double from, double to)
    {
        return [from, to] (double seconds) { return from + (to - from) * juce::jmin (1.0, seconds / 0.02); };
    };

    SECTION ("après une consonne")
    {
        auto corrector = correctorWith (1.0f, 0.0f);
        hold (corrector, 60.0, 0.3, 0.0026);
        rest (corrector, 0.03, 0.0026);

        const auto note = sing (corrector, climbing (66.2, 66.75), 0.2, 0.0026);

        for (size_t i = 10; i < note.target.size(); ++i) // from 26 ms on
        {
            CHECK (note.target[i] == Approx (67.0f));
            CHECK (note.corrected[i] == Approx (67.0f).margin (0.02));
        }
    }

    SECTION ("après un saut sans consonne")
    {
        auto corrector = correctorWith (1.0f, 0.0f, 1.0f, laMineur);
        hold (corrector, 57.0, 0.3, 0.0026);

        const auto note = sing (corrector, climbing (62.7, 63.4), 0.2, 0.0026);

        for (size_t i = 10; i < note.target.size(); ++i)
        {
            CHECK (note.target[i] == Approx (64.0f));
            CHECK (note.corrected[i] == Approx (64.0f).margin (0.02));
        }
    }
}

TEST_CASE ("après reset, la première note ne doit rien à celle d'avant", "[corrector]")
{
    auto corrector = correctorWith (1.0f, 0.0f);
    hold (corrector, 60.0, 0.3);
    corrector.reset();

    CHECK (corrector.process (true, 64.3f, 0.005f) == Approx (-0.3f).margin (0.001));
    CHECK (corrector.getTargetNote() == Approx (64.0f));
}
