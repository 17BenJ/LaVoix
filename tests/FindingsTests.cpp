#include "TestHelpers.h"
#include "dsp/AntiPop.h"
#include "dsp/BreathControl.h"
#include "dsp/BreathJudge.h"
#include "dsp/Findings.h"
#include "dsp/MouthCleaner.h"
#include "dsp/SignalPath.h"
#include "support/AllocationGuard.h"
#include "support/CleanBench.h"
#include "support/Take.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <vector>

using namespace testing;

// What the cleaners say they found, for whoever wants to keep it: the Scan
// mode. Saying it changes nothing to what they do.

namespace
{
constexpr double sampleRate = 48000.0;

int at (double seconds, double rate = sampleRate)
{
    return (int) std::lround (seconds * rate);
}

/** Keeps everything it is told, and when. */
struct Kept final : CleanerFindings
{
    struct Step
    {
        std::int64_t step;
        float energy, sibilance;
        bool pitched;
        std::int64_t toldAt;
    };

    struct Spike
    {
        std::int64_t first, last;
        float amount, leastSensitivity;
        bool underVoice;
        std::int64_t toldAt;
    };

    struct Strength
    {
        std::int64_t time;
        float strength;
        std::int64_t toldAt;
    };

    Kept()
    {
        steps.reserve (100000);
        spikes.reserve (10000);
        strengths.reserve (100000);
    }

    void breathStep (std::int64_t step, float energy, float sibilance, bool pitched) noexcept override
    {
        steps.push_back ({ step, energy, sibilance, pitched, now });
    }

    void mouthSpike (std::int64_t first, std::int64_t last, float amount, float least, bool underVoice) noexcept override
    {
        spikes.push_back ({ first, last, amount, least, underVoice, now });
    }

    void popStrength (std::int64_t time, float strength) noexcept override
    {
        strengths.push_back ({ time, strength, now });
    }

    std::vector<Step> steps;
    std::vector<Spike> spikes;
    std::vector<Strength> strengths;
    std::int64_t now = 0; // the input sample being heard
};

/** Only counts: nothing here asks for memory. */
struct Counted final : CleanerFindings
{
    void breathStep (std::int64_t, float, float, bool) noexcept override { ++steps; }
    void mouthSpike (std::int64_t, std::int64_t, float, float, bool) noexcept override { ++spikes; }
    void popStrength (std::int64_t, float) noexcept override { ++strengths; }

    int steps = 0, spikes = 0, strengths = 0;
};

/** The mouth cleaner alone over a sound, telling `kept` what it finds. */
juce::AudioBuffer<float> runMouth (const juce::AudioBuffer<float>& in, float sensitivity, Kept* kept)
{
    MouthCleaner cleaner;
    cleaner.prepare (sampleRate, 1, foresightFor (sampleRate));
    cleaner.setSensitivity (sensitivity);
    cleaner.setFindings (kept);

    return runCleaner (cleaner, in, sampleRate, [kept] (std::int64_t time)
    {
        if (kept != nullptr)
            kept->now = time;
    });
}

/** Whether a spike told of is the click of the take that starts there. */
bool isClickAt (const Kept::Spike& spike, double seconds)
{
    const int first = at (seconds), last = at (seconds + Take::clickLength), slack = at (0.003);
    return spike.first >= first - slack && spike.first <= first + slack
        && spike.last >= last - slack && spike.last <= last + slack;
}

bool sameBetween (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b, double from, double to)
{
    for (int i = at (from); i < at (to); ++i)
        if (! juce::exactlyEqual (a.getSample (0, i), b.getSample (0, i)))
            return false;

    return true;
}

SignalPath::Settings cleanersOn()
{
    SignalPath::Settings settings;
    settings.popOn = settings.mouthOn = settings.breathOn = true;
    return settings;
}

/** The whole path over a sound, in blocks of 256. */
juce::AudioBuffer<float> runPath (const juce::AudioBuffer<float>& in, const SignalPath::Settings& settings,
                                  CleanerFindings* findings)
{
    SignalPath path;
    path.prepare (sampleRate, 1);
    path.setFindings (findings);

    auto out = in;

    for (int done = 0; done < out.getNumSamples(); done += 256)
    {
        float* channel[1] = { out.getWritePointer (0) + done };
        path.process (channel, 1, juce::jmin (256, out.getNumSamples() - done), settings);
    }

    return out;
}
} // namespace

TEST_CASE ("chaque pas de respiration est annoncé une fois, dans l'ordre", "[findings]")
{
    const auto take = makeTake();
    Kept kept;

    BreathControl control;
    control.prepare (sampleRate, 1, foresightFor (sampleRate));
    control.setFindings (&kept);
    runCleaner (control, take.sound, sampleRate, [&kept] (std::int64_t time) { kept.now = time; });

    const std::int64_t heard = (take.sound.getNumSamples() + foresightFor (sampleRate)) / control.getStepSamples();
    REQUIRE (control.getStepSamples() == 96);
    REQUIRE (control.getJudge().getStepCount() == heard);
    CHECK ((std::int64_t) kept.steps.size() == heard - control.getJudge().getSortDelaySteps());

    int outOfOrder = 0, late = 0;

    for (size_t i = 0; i < kept.steps.size(); ++i)
    {
        outOfOrder += kept.steps[i].step == (std::int64_t) i ? 0 : 1;

        // Told as soon as the analysis knows whether it was sung.
        const std::int64_t lastSample = (kept.steps[i].step + control.getJudge().getSortDelaySteps() + 1) * control.getStepSamples() - 1;
        late += kept.steps[i].toldAt == lastSample ? 0 : 1;
    }

    CHECK (outOfOrder == 0);
    CHECK (late == 0);

    // The take is not all of a kind: sung steps and others, loud and quiet.
    int pitched = 0;
    float loudest = 0.0f;

    for (const auto& step : kept.steps)
    {
        pitched += step.pitched ? 1 : 0;
        loudest = juce::jmax (loudest, step.energy);
    }

    CHECK (pitched > 1000);
    CHECK (pitched < (int) kept.steps.size() - 1000);
    CHECK (loudest > 1.0e-4f);

    // Nobody to tell: nothing is told, and nothing breaks.
    control.reset();
    control.setFindings (nullptr);
    const size_t before = kept.steps.size();
    runCleaner (control, take.sound, sampleRate);
    CHECK (kept.steps.size() == before);
}

TEST_CASE ("rejoué sur les pas annoncés, un juge neuf décide comme le module", "[findings]")
{
    const auto take = makeTake();

    for (const float sensitivity : { 0.5f, 0.0f, 1.0f })
    {
        INFO ("Sensibilité " << sensitivity);
        Kept kept;

        BreathControl control;
        control.prepare (sampleRate, 1, foresightFor (sampleRate));
        control.setSensitivity (sensitivity);
        control.setFindings (&kept);

        // What the module decides, step by step, as it goes.
        std::vector<BreathJudge::Decision> live;
        runCleaner (control, take.sound, sampleRate, [&] (std::int64_t)
        {
            while ((std::int64_t) live.size() <= control.getJudge().getDecidedUpTo())
                live.push_back (control.getJudge().getDecision ((std::int64_t) live.size()));
        });

        BreathJudge judge;
        judge.prepare (sampleRate, control.getStepSamples(), foresightFor (sampleRate));
        judge.setSensitivity (sensitivity);
        REQUIRE (judge.getSortDelaySteps() == control.getJudge().getSortDelaySteps());
        REQUIRE (judge.getDecisionDelaySteps() == control.getJudge().getDecisionDelaySteps());

        std::vector<BreathJudge::Decision> replayed;
        int asked = 0;

        for (const auto& step : kept.steps)
        {
            judge.push (step.energy, step.sibilance, [&] (std::int64_t index)
            {
                ++asked;
                return kept.steps[(size_t) index].pitched;
            });

            while ((std::int64_t) replayed.size() <= judge.getDecidedUpTo())
                replayed.push_back (judge.getDecision ((std::int64_t) replayed.size()));
        }

        // Once per step, as long as there are steps after it.
        CHECK (asked == (int) kept.steps.size() - judge.getSortDelaySteps());

        const size_t common = juce::jmin (live.size(), replayed.size());
        REQUIRE (common > 4000);
        int different = 0, breath = 0;

        for (size_t i = 0; i < common; ++i)
        {
            different += juce::exactlyEqual (live[i].weight, replayed[i].weight)
                         && juce::exactlyEqual (live[i].underVoice, replayed[i].underVoice)
                         && juce::exactlyEqual (live[i].aboveRoom, replayed[i].aboveRoom) ? 0 : 1;
            breath += live[i].weight > 0.0f ? 1 : 0;
        }

        CHECK (different == 0);

        // The breath of the take is 0.4 s long: 200 steps.
        if (sensitivity > 0.4f)
            CHECK (breath > 100);

        CHECK (judge.isVoiceKnown());
    }
}

TEST_CASE ("un juge copié garde ce qu'il a appris, remis à zéro aussi", "[findings]")
{
    const auto take = makeTake();
    Kept kept;

    BreathControl control;
    control.prepare (sampleRate, 1, foresightFor (sampleRate));
    control.setFindings (&kept);
    runCleaner (control, take.sound, sampleRate);

    const auto feed = [&kept] (BreathJudge& judge, std::vector<BreathJudge::Decision>& decisions)
    {
        for (const auto& step : kept.steps)
        {
            judge.push (step.energy, step.sibilance, [&] (std::int64_t index) { return kept.steps[(size_t) index].pitched; });

            while ((std::int64_t) decisions.size() <= judge.getDecidedUpTo())
                decisions.push_back (judge.getDecision ((std::int64_t) decisions.size()));
        }
    };

    // A first reading learns the voice and the room.
    BreathJudge learner;
    learner.prepare (sampleRate, control.getStepSamples(), foresightFor (sampleRate));
    std::vector<BreathJudge::Decision> first;
    feed (learner, first);
    REQUIRE (learner.isVoiceKnown());
    CHECK (learner.getVoiceDb() > learner.getRoomDb() + 20.0f);

    // A copy, set back to the start, knows them from its first step on.
    BreathJudge second = learner;
    second.reset();
    CHECK (second.isVoiceKnown());
    CHECK (juce::exactlyEqual (second.getVoiceDb(), learner.getVoiceDb()));
    CHECK (juce::exactlyEqual (second.getRoomDb(), learner.getRoomDb()));
    CHECK (second.getStepCount() == 0);
    CHECK (second.getDecidedUpTo() == -1);

    // Two copies handed the same steps decide the same.
    BreathJudge third = second;
    std::vector<BreathJudge::Decision> a, b;
    feed (second, a);
    feed (third, b);
    REQUIRE (a.size() == b.size());
    int different = 0;

    for (size_t i = 0; i < a.size(); ++i)
        different += juce::exactlyEqual (a[i].weight, b[i].weight) ? 0 : 1;

    CHECK (different == 0);

    // prepare() forgets what was learnt.
    second.prepare (sampleRate, control.getStepSamples(), foresightFor (sampleRate));
    CHECK_FALSE (second.isVoiceKnown());
}

TEST_CASE ("ce que le juge enlève à un pas : jusqu'au plafond, jamais sous la pièce", "[findings]")
{
    CHECK (juce::exactlyEqual (BreathJudge::dropFor (0.0f), 0.0f));
    CHECK (std::abs (BreathJudge::dropFor (1.0f) - 100.0f) < 1.0e-4f);
    CHECK (std::abs (BreathJudge::dropFor (0.25f) - 12.5f) < 1.0e-4f);

    // 30 dB under the singing, 20 dB above the room.
    const BreathJudge::Decision breath { 1.0f, -30.0f, 20.0f };
    CHECK (std::abs (BreathJudge::reductionDb (breath, 100.0f) - 20.0f) < 1.0e-4f); // the room is the floor
    CHECK (std::abs (BreathJudge::reductionDb (breath, 40.0f) - 10.0f) < 1.0e-4f);  // down to the ceiling
    CHECK (juce::exactlyEqual (BreathJudge::reductionDb (breath, 25.0f), 0.0f));    // already under it
    CHECK (std::abs (BreathJudge::reductionDb ({ 0.5f, -30.0f, 20.0f }, 100.0f) - 10.0f) < 1.0e-4f);
    CHECK (juce::exactlyEqual (BreathJudge::reductionDb ({ 0.0f, -30.0f, 20.0f }, 100.0f), 0.0f));
    CHECK (BreathJudge::reductionDb ({ 1.0f, -150.0f, 200.0f }, 300.0f) <= BreathJudge::maxReductionDb);
}

TEST_CASE ("bouche : les deux clics de la prise sont annoncés, et rien d'autre", "[findings]")
{
    const auto take = makeTake();
    Kept kept;
    runMouth (take.sound, 0.5f, &kept);

    int onNote = 0, alone = 0, others = 0;

    for (const auto& spike : kept.spikes)
    {
        INFO ("pointe de " << spike.first / sampleRate << " à " << spike.last / sampleRate << " s, Sensibilité "
              << spike.leastSensitivity << ", quantité " << spike.amount);
        CHECK (spike.leastSensitivity > 0.0f);
        CHECK (spike.leastSensitivity <= 1.0f);
        CHECK (spike.amount > 0.5f);
        CHECK (spike.amount <= 0.97f);
        CHECK (spike.last >= spike.first);

        if (isClickAt (spike, Take::clickOnNoteAt))
        {
            ++onNote;
            CHECK (spike.underVoice);
            CHECK (spike.leastSensitivity <= 0.5f);
        }
        else if (isClickAt (spike, Take::clickAloneAt))
        {
            ++alone;
            CHECK_FALSE (spike.underVoice);
            CHECK (spike.leastSensitivity <= 0.5f);
        }
        else
        {
            // What only a higher Sensibilité would take for a click.
            ++others;
            CHECK (spike.leastSensitivity > 0.5f);
        }
    }

    CHECK (onNote == 1);
    CHECK (alone == 1);
    INFO (others << " autre(s) pointe(s), pour une Sensibilité plus haute");
    CHECK (others <= 3);
}

TEST_CASE ("bouche : la Sensibilité annoncée est bien celle à partir de laquelle le module efface", "[findings]")
{
    const auto take = makeTake();
    Kept kept;
    runMouth (take.sound, 0.5f, &kept);

    for (const double clickAt : { Take::clickAloneAt, Take::clickOnNoteAt })
    {
        INFO ("clic à " << clickAt << " s");
        float least = -1.0f;

        for (const auto& spike : kept.spikes)
            if (isClickAt (spike, clickAt))
                least = spike.leastSensitivity;

        REQUIRE (least > 0.0f);
        REQUIRE (least <= 1.0f);
        INFO ("Sensibilité la plus basse : " << least);

        // A little above: erased. A little under: left alone.
        const auto above = runMouth (take.sound, juce::jmin (1.0f, least + 0.02f), nullptr);
        CHECK_FALSE (sameBetween (above, take.sound, clickAt - 0.005, clickAt + 0.010));
        CHECK (sameBetween (above, take.sound, clickAt - 0.3, clickAt - 0.01));

        if (least > 0.02f)
        {
            const auto under = runMouth (take.sound, least - 0.02f, nullptr);
            CHECK (sameBetween (under, take.sound, clickAt - 0.005, clickAt + 0.010));
        }

        // The very value told of takes it, a thousandth under does not.
        CHECK_FALSE (sameBetween (runMouth (take.sound, least, nullptr), take.sound, clickAt - 0.005, clickAt + 0.010));

        if (least > 0.002f)
            CHECK (sameBetween (runMouth (take.sound, least - 0.002f, nullptr), take.sound, clickAt - 0.005, clickAt + 0.010));
    }
}

TEST_CASE ("bouche : Sensibilité à 0, les clics sont annoncés et rien n'est effacé", "[findings]")
{
    const auto take = makeTake();
    Kept kept, reference;
    const auto out = runMouth (take.sound, 0.0f, &kept);
    runMouth (take.sound, 0.5f, &reference);

    CHECK (identical (out, 0, take.sound, 0));

    // The same spikes, whatever Sensibilité is.
    REQUIRE (kept.spikes.size() == reference.spikes.size());
    REQUIRE (kept.spikes.size() >= 2);

    for (size_t i = 0; i < kept.spikes.size(); ++i)
    {
        CHECK (kept.spikes[i].first == reference.spikes[i].first);
        CHECK (kept.spikes[i].last == reference.spikes[i].last);
        CHECK (juce::exactlyEqual (kept.spikes[i].leastSensitivity, reference.spikes[i].leastSensitivity));
        CHECK (juce::exactlyEqual (kept.spikes[i].amount, reference.spikes[i].amount));
    }

    // With nobody to tell and Sensibilité at 0, nothing is looked at.
    CHECK (identical (runMouth (take.sound, 0.0f, nullptr), 0, take.sound, 0));
}

TEST_CASE ("bouche : dire ce qu'on trouve ne change pas ce qu'on efface", "[findings]")
{
    const auto take = makeTake();

    for (const float sensitivity : { 0.2f, 0.5f, 1.0f })
    {
        INFO ("Sensibilité " << sensitivity);
        Kept kept;
        const auto told = runMouth (take.sound, sensitivity, &kept);
        const auto silent = runMouth (take.sound, sensitivity, nullptr);
        CHECK (identical (told, 0, silent, 0));

        // Each spike is told once what follows it is known, a little over a tenth of a second later.
        for (const auto& spike : kept.spikes)
            CHECK (spike.toldAt - spike.first <= at (0.160));
    }
}

TEST_CASE ("anti-pop : la force du pop est annoncée pendant qu'il passe", "[findings]")
{
    const auto take = makeTake();
    Kept kept;

    AntiPop antiPop;
    antiPop.prepare (sampleRate, 1, foresightFor (sampleRate));
    antiPop.setFindings (&kept);
    const int interval = antiPop.getPopInterval();
    CHECK (interval == 48);

    const auto told = runCleaner (antiPop, take.sound, sampleRate, [&kept] (std::int64_t time) { kept.now = time; });

    REQUIRE (kept.strengths.size() > 20);
    float strongest = 0.0f;

    for (size_t i = 0; i < kept.strengths.size(); ++i)
    {
        const auto& found = kept.strengths[i];
        INFO ("force " << found.strength << " à " << found.time / sampleRate << " s");
        CHECK (found.time >= at (0.33));
        CHECK (found.time <= at (0.50));
        CHECK (found.time % interval == 0);
        CHECK (found.strength > 0.0f);
        CHECK (found.strength <= 1.0f);
        CHECK (found.toldAt - found.time <= antiPop.getFindingsDelaySamples());

        if (i > 0)
            CHECK (found.time > kept.strengths[i - 1].time);

        strongest = juce::jmax (strongest, found.strength);
    }

    CHECK (strongest > 0.5f);

    // Saying it changes nothing to the sound.
    AntiPop silent;
    silent.prepare (sampleRate, 1, foresightFor (sampleRate));
    CHECK (identical (told, 0, runCleaner (silent, take.sound, sampleRate), 0));
}

TEST_CASE ("sans personne à qui le dire, et avec : le son est le même", "[findings]")
{
    const auto take = makeTake();

    auto quiet = cleanersOn();
    quiet.mouthSensitivity = 0.0f;
    auto strong = cleanersOn();
    strong.popAmount = strong.breathAmount = strong.mouthSensitivity = strong.breathSensitivity = 1.0f;

    int number = 0;

    for (const auto& settings : { cleanersOn(), quiet, strong, SignalPath::Settings() })
    {
        INFO ("réglages n° " << number++);
        Counted counted;
        const auto told = runPath (take.sound, settings, &counted);
        const auto silent = runPath (take.sound, settings, nullptr);
        CHECK (identical (told, 0, silent, 0));

        // Whatever the switches say, the three of them tell what they find.
        CHECK (counted.steps > 4000);
        CHECK (counted.spikes >= 2);
        CHECK (counted.strengths > 20);
    }
}

TEST_CASE ("le chemin donne ce qu'il faut pour ranger les trouvailles", "[findings]")
{
    SignalPath path;
    path.prepare (sampleRate, 1);

    CHECK (path.getBreathStepSamples() == 96);
    CHECK (path.getPopInterval() == 48);
    CHECK (path.getInputTime() == 0);
    CHECK (path.getSibilantFrequencyHz() > 2000.0f);

    std::vector<float> sound (1000, 0.0f);
    float* channel[1] = { sound.data() };
    path.process (channel, 1, 1000, SignalPath::Settings());
    CHECK (path.getInputTime() == 1000);

    path.reset();
    CHECK (path.getInputTime() == 0);
}

TEST_CASE ("aucune allocation pendant que les trouvailles sont annoncées", "[findings]")
{
    const auto take = makeTake();
    Counted counted;

    SignalPath path;
    path.prepare (sampleRate, 1);
    path.setFindings (&counted);

    auto sound = take.sound;
    const auto settings = cleanersOn();
    long allocations = 0;

    {
        const AllocationGuard guard;

        for (int done = 0; done < sound.getNumSamples(); done += 256)
        {
            float* channel[1] = { sound.getWritePointer (0) + done };
            path.process (channel, 1, juce::jmin (256, sound.getNumSamples() - done), settings);
        }

        allocations = guard.getCount();
    }

    CHECK (allocations == 0);
    CHECK (counted.steps > 4000);
    CHECK (counted.spikes >= 2);
    CHECK (counted.strengths > 20);
}

TEST_CASE ("le retard des trouvailles tient dans 200 ms à toutes les fréquences", "[findings]")
{
    for (const double rate : { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 })
    {
        INFO (rate << " Hz");
        SignalPath path;
        path.prepare (rate, 1);

        const int delay = path.getFindingsDelaySamples();
        INFO ("retard des trouvailles : " << delay * 1000.0 / rate << " ms");
        CHECK (delay > 0);
        CHECK (delay < (int) (0.2 * rate));

        // Long enough for each of the three.
        const int foresight = path.getForesightSamples();

        BreathControl breaths;
        breaths.prepare (rate, 1, foresight);
        const auto& judge = breaths.getJudge();
        CHECK (breaths.getFindingsDelaySamples()
               >= (judge.getDecisionDelaySteps() + judge.getSortDelaySteps() + 2) * breaths.getStepSamples());
        CHECK (delay >= breaths.getFindingsDelaySamples());

        MouthCleaner mouth;
        mouth.prepare (rate, 1, foresight);
        CHECK (mouth.getFindingsDelaySamples() >= (int) (0.110 * rate));
        CHECK (delay >= mouth.getFindingsDelaySamples());

        AntiPop antiPop;
        antiPop.prepare (rate, 1, foresight);
        CHECK (antiPop.getFindingsDelaySamples() >= (int) (0.036 * rate));
        CHECK (delay >= antiPop.getFindingsDelaySamples());
        CHECK (antiPop.getPopInterval() == (int) std::lround (rate / 1000.0));
    }
}
