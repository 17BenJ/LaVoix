#include "TestHelpers.h"
#include "dsp/BreathControl.h"
#include "scan/Capture.h"
#include "scan/Scan.h"
#include "support/AllocationGuard.h"
#include "support/CleanBench.h"
#include "support/ScanBench.h"
#include "support/Take.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <type_traits>
#include <vector>

using namespace testing;

// From the sound the host plays to passages of a scan: what the audio
// thread says into a queue, and what is made of it away from the sound.

namespace
{
constexpr double sampleRate = 48000.0;
constexpr int cellLength = 480;

std::int64_t at (double seconds, double rate = sampleRate)
{
    return (std::int64_t) std::llround (seconds * rate);
}

double seconds (std::int64_t samples, double rate = sampleRate)
{
    return (double) samples / rate;
}

std::int64_t startOf (const scan::Passage& passage)
{
    return passage.firstCell * cellLength;
}

std::int64_t endOf (const scan::Passage& passage)
{
    return (passage.firstCell + (std::int64_t) passage.cells.size()) * cellLength;
}

/** The marks of a kind that the default Sensibilité (50 %) takes. */
std::vector<scan::Mark> taken (const scan::Scan& scanned, scan::Kind kind)
{
    std::vector<scan::Mark> found;

    for (const auto& mark : scanned.getMarks())
        if (mark.kind == kind
            && (kind == scan::Kind::breath ? mark.strength[5] > 0
                : kind == scan::Kind::click ? mark.leastSensitivity <= 125
                : true))
            found.push_back (mark);

    return found;
}

bool sameMark (const scan::Mark& a, const scan::Mark& b)
{
    return a.kind == b.kind && a.start == b.start && a.length == b.length && a.strength == b.strength
        && juce::exactlyEqual (a.underVoiceDb, b.underVoiceDb) && juce::exactlyEqual (a.aboveRoomDb, b.aboveRoomDb)
        && a.leastSensitivity == b.leastSensitivity;
}

bool sameMarks (const scan::Scan& a, const scan::Scan& b)
{
    if (a.getMarks().size() != b.getMarks().size())
        return false;

    for (size_t i = 0; i < a.getMarks().size(); ++i)
        if (! sameMark (a.getMarks()[i], b.getMarks()[i]))
            return false;

    return true;
}

scan::Event event (scan::Event::Type type, std::int64_t time)
{
    scan::Event made {};
    made.type = type;
    made.time = time;
    return made;
}

/** Everything the audio thread says of a reading of the demonstration
    take, from its first block to the one that closes the queue. */
struct Said
{
    scan::CaptureFormat format;
    std::vector<scan::Event> events;
};

Said sayTheTake()
{
    const auto take = makeTake();
    ScanRig rig;
    Said said;
    said.format = rig.format;
    scan::Event events[256];

    const auto keep = [&]
    {
        for (int count = rig.queue.pop (events, 256); count > 0; count = rig.queue.pop (events, 256))
            said.events.insert (said.events.end(), events, events + count);
    };

    for (std::int64_t position = 0; position < take.sound.getNumSamples(); position += 512)
    {
        rig.feed (take.sound, position, (int) juce::jmin ((std::int64_t) 512, take.sound.getNumSamples() - position), true, false);
        keep();
    }

    for (int i = 0; i < 30; ++i)
    {
        rig.feed (take.sound, 0, 512, false, false);
        keep();
    }

    return said;
}

/** A song: a room at -80 dB for `length` seconds. */
juce::AudioBuffer<float> room (double length, float levelDb = -80.0f)
{
    auto song = quiet (length);
    addRoom (song, levelDb);
    return song;
}
} // namespace

TEST_CASE ("la file rend les événements dans l'ordre, et refuse quand elle est pleine", "[capture]")
{
    CHECK (sizeof (scan::Event) == 32);
    CHECK (std::is_trivially_copyable<scan::Event>::value);

    scan::EventQueue queue (4);
    CHECK (queue.getNumWaiting() == 0);

    for (int i = 0; i < 4; ++i)
        CHECK (queue.push (event (scan::Event::Type::cell, i)));

    CHECK_FALSE (queue.push (event (scan::Event::Type::cell, 99)));
    CHECK (queue.getNumWaiting() == 4);

    scan::Event out[8];
    REQUIRE (queue.pop (out, 2) == 2);
    CHECK (out[0].time == 0);
    CHECK (out[1].time == 1);
    CHECK (queue.getNumWaiting() == 2);

    // Around the end of its memory, still in order.
    CHECK (queue.push (event (scan::Event::Type::popStrength, 4)));
    CHECK (queue.push (event (scan::Event::Type::popStrength, 5)));
    CHECK_FALSE (queue.push (event (scan::Event::Type::popStrength, 6)));

    REQUIRE (queue.pop (out, 8) == 4);

    for (int i = 0; i < 4; ++i)
        CHECK (out[i].time == 2 + i);

    CHECK (out[1].type == scan::Event::Type::cell);
    CHECK (out[2].type == scan::Event::Type::popStrength);
    CHECK (queue.pop (out, 8) == 0);
    CHECK (queue.getNumWaiting() == 0);
}

TEST_CASE ("la prise de démonstration : un pop, une respiration, deux bruits de bouche, chacun à sa place", "[capture]")
{
    const auto take = makeTake();
    const auto scanned = scanSong (take.sound, { { 0, take.sound.getNumSamples() } });

    REQUIRE (scanned.passages.size() == 1);
    const auto& passage = scanned.scan.getPassages()[0];

    // The very first cell has no sample before it: the passage starts on the second.
    CHECK (passage.firstCell == 1);
    CHECK (endOf (passage) == take.sound.getNumSamples());
    CHECK (passage.stepSamples == 96);
    CHECK (passage.popInterval == 48);
    CHECK (passage.firstStepMiddle >= 0);
    CHECK (passage.firstStepMiddle < 96);
    CHECK (passage.voiceKnown);
    CHECK (passage.voiceDb > passage.roomDb + 20.0f);
    CHECK (passage.sibilantHz > 2000.0f);

    const auto pops = taken (scanned.scan, scan::Kind::pop);
    REQUIRE (pops.size() == 1);
    INFO ("pop de " << seconds (pops[0].start) << " à " << seconds (pops[0].start + pops[0].length) << " s");
    CHECK (pops[0].start >= at (0.33));
    CHECK (pops[0].start <= at (0.42));
    CHECK (pops[0].length >= at (0.02));
    CHECK (pops[0].length <= at (0.10));
    CHECK (pops[0].strength[0] > 128);

    const auto breaths = taken (scanned.scan, scan::Kind::breath);
    REQUIRE (breaths.size() == 1);
    INFO ("respiration de " << seconds (breaths[0].start) << " à " << seconds (breaths[0].start + breaths[0].length) << " s");
    CHECK (std::abs (seconds (breaths[0].start) - Take::breathAt) <= 0.04);
    CHECK (std::abs (seconds (breaths[0].start + breaths[0].length) - (Take::breathAt + Take::breathLength)) <= 0.06);
    CHECK (breaths[0].strength[5] > 200);
    CHECK (breaths[0].underVoiceDb > 10.0f);
    CHECK (breaths[0].aboveRoomDb > 20.0f);

    const auto clicks = taken (scanned.scan, scan::Kind::click);
    REQUIRE (clicks.size() == 2);
    CHECK (std::abs (seconds (clicks[0].start) - Take::clickOnNoteAt) <= 0.003);
    CHECK (std::abs (seconds (clicks[1].start) - Take::clickAloneAt) <= 0.003);
    CHECK (passage.clicks.size() >= 2);

    // What the modules would do to them, at the settings a new plugin has.
    scan::CleanerSettings settings;
    settings.popAmount = 0.5f;
    settings.breathAmount = 0.4f;
    settings.breathSensitivity = 0.5f;
    settings.mouthSensitivity = 0.5f;
    CHECK (scan::reductionDb (pops[0], settings) > 6.0f);
    CHECK (scan::reductionDb (breaths[0], settings) > 3.0f);
    CHECK (scan::reductionDb (clicks[0], settings) > 20.0f);
    CHECK (scan::reductionDb (clicks[1], settings) > 20.0f);
}

TEST_CASE ("dès le premier instant : une respiration avant le premier mot est trouvée", "[capture]")
{
    auto song = room (7.6);
    mixIn (song, breathUnderTheVoice (0.4), 0.5, sampleRate);
    mixIn (song, demoPhrase(), 1.2, sampleRate);

    // Live, the breath control has not heard the voice yet: it leaves that breath alone.
    BreathControl live;
    live.prepare (sampleRate, 1, foresightFor (sampleRate));
    BreathControl::Settings all;
    all.amount = 1.0f;
    live.setSettings (all);
    live.reset();
    const auto liveOut = runCleaner (live, song, sampleRate);
    int touched = 0;

    for (int i = 0; i < (int) at (1.2); ++i)
        touched += juce::exactlyEqual (liveOut.getSample (0, i), song.getSample (0, i)) ? 0 : 1;

    CHECK (touched == 0);

    // The scan has heard the whole passage before it judges its first step.
    const auto scanned = scanSong (song, { { 0, song.getNumSamples() } });
    REQUIRE (scanned.passages.size() == 1);

    const auto* breath = markNear (scanned.scan, scan::Kind::breath, 0.5, 0.05);
    REQUIRE (breath != nullptr);
    INFO ("respiration de " << seconds (breath->start) << " à " << seconds (breath->start + breath->length) << " s");
    CHECK (breath->strength[5] >= 200);
    CHECK (seconds (breath->start + breath->length) > 0.8);

    scan::CleanerSettings settings;
    settings.breathAmount = 1.0f;
    settings.breathSensitivity = 0.5f;
    CHECK (scan::reductionDb (*breath, settings) >= 20.0f);
}

TEST_CASE ("un bruit de fond présent dès le début n'est pas pris pour une respiration", "[capture]")
{
    auto song = room (8.5, -50.0f);
    mixIn (song, demoPhrase(), 2.0, sampleRate);

    const auto scanned = scanSong (song, { { 0, song.getNumSamples() } });
    REQUIRE (scanned.passages.size() == 1);

    for (const auto& mark : scanned.scan.getMarks())
        if (mark.kind == scan::Kind::breath && mark.start < at (2.0))
        {
            INFO ("respiration de " << seconds (mark.start) << " à " << seconds (mark.start + mark.length) << " s");

            for (size_t i = 0; i <= 5; ++i)
                CHECK (mark.strength[i] == 0);
        }
}

TEST_CASE ("plus la Sensibilité est haute, plus on trouve", "[capture]")
{
    const auto take = makeTake();
    const auto scanned = scanSong (take.sound, { { 0, take.sound.getNumSamples() } });

    const auto* breath = markNear (scanned.scan, scan::Kind::breath, Take::breathAt, 0.05);
    REQUIRE (breath != nullptr);

    for (size_t i = 1; i < breath->strength.size(); ++i)
    {
        INFO ("Sensibilité " << i * 10 << " % : " << (int) breath->strength[i] << " après " << (int) breath->strength[i - 1]);
        CHECK (breath->strength[i] >= breath->strength[i - 1]);
    }

    CHECK (breath->strength[10] > 200);

    int clicks = 0;

    for (const auto& mark : scanned.scan.getMarks())
        if (mark.kind == scan::Kind::click)
        {
            CHECK (mark.leastSensitivity > 0);
            ++clicks;
        }

    CHECK (clicks >= 2);

    // Step by step: a higher Sensibilité never takes less of a step of that breath.
    const auto& passage = scanned.scan.getPassages()[0];
    int lower = 0, steps = 0;

    for (const auto& found : passage.breaths)
        for (size_t step = 0; step < found.underVoice.size(); ++step, ++steps)
            for (size_t i = 1; i < found.weight.size(); ++i)
                lower += found.weight[i][step] + 16 < found.weight[i - 1][step] ? 1 : 0;

    CHECK (steps > 150);
    CHECK (lower == 0);
}

TEST_CASE ("par morceaux : deux lectures séparées, deux passages", "[capture]")
{
    const auto take = makeTake();
    const auto scanned = scanSong (take.sound, { { 0, at (3.0) }, { at (5.0), at (9.0) } });

    REQUIRE (scanned.passages.size() == 2);
    REQUIRE (scanned.scan.getPassages().size() == 2);
    const auto& first = scanned.scan.getPassages()[0];
    const auto& second = scanned.scan.getPassages()[1];

    CHECK (first.firstCell == 1);
    CHECK (endOf (first) == at (3.0));

    // The first sample after a jump has none before it: the cell it starts is not whole.
    CHECK (second.firstCell == 501);
    CHECK (endOf (second) == at (9.0));
    CHECK (std::abs (scanned.scan.getScannedSeconds() - 6.98) < 0.011);

    // Each with what lies in it.
    CHECK (taken (scanned.scan, scan::Kind::pop).size() == 1);
    CHECK (taken (scanned.scan, scan::Kind::breath).size() == 1);
    CHECK (taken (scanned.scan, scan::Kind::click).size() == 2);
    CHECK (second.pops.empty());

    // The breath lies in the second one: nothing of the first is taken for one.
    for (const auto& mark : scanned.scan.getMarks())
        if (mark.kind == scan::Kind::breath && mark.start < at (3.0))
        {
            INFO ("respiration à " << seconds (mark.start) << " s");
            CHECK (mark.strength[5] == 0);
        }

    scan::Cell cell;
    CHECK (scanned.scan.cellAt (150, cell));
    CHECK_FALSE (scanned.scan.cellAt (400, cell));
    CHECK (scanned.scan.cellAt (700, cell));
}

TEST_CASE ("re-scanner le milieu ne touche pas au reste", "[capture]")
{
    const auto take = makeTake();
    const auto whole = scanSong (take.sound, { { 0, take.sound.getNumSamples() } });
    const auto again = scanSong (take.sound, { { 0, take.sound.getNumSamples() }, { at (6.0), at (8.0) } });

    REQUIRE (again.passages.size() == 2);
    REQUIRE (again.scan.getPassages().size() == 3);
    CHECK (std::abs (again.scan.getScannedSeconds() - whole.scan.getScannedSeconds()) < 0.011);

    // The pop, far from there, has not moved by a sample.
    const auto before = taken (whole.scan, scan::Kind::pop), after = taken (again.scan, scan::Kind::pop);
    REQUIRE (before.size() == 1);
    REQUIRE (after.size() == 1);
    CHECK (sameMark (before[0], after[0]));

    // One breath, the one heard the second time; the click alone, after 8 s, as it was.
    const auto breaths = taken (again.scan, scan::Kind::breath);
    REQUIRE (breaths.size() == 1);
    CHECK (breaths[0].start >= at (6.0));
    CHECK (breaths[0].start + breaths[0].length <= at (8.0));
    CHECK (std::abs (seconds (breaths[0].start) - Take::breathAt) <= 0.04);

    const auto clicksBefore = taken (whole.scan, scan::Kind::click), clicksAfter = taken (again.scan, scan::Kind::click);
    REQUIRE (clicksBefore.size() == 2);
    REQUIRE (clicksAfter.size() == 2);
    CHECK (sameMark (clicksBefore[1], clicksAfter[1]));
    CHECK (std::abs (seconds (clicksAfter[0].start) - Take::clickOnNoteAt) <= 0.003);

    // The cells: all there, from the first to the last.
    scan::Cell cell;

    for (std::int64_t rank = 1; rank < 950; ++rank)
        if (! again.scan.cellAt (rank, cell))
            FAIL ("cellule " << rank << " absente");
}

TEST_CASE ("en boucle, la dernière passe compte et le passage va jusqu'au point de bouclage", "[capture]")
{
    const auto take = makeTake();
    const Play loop { at (6.0), at (8.0) };
    const auto scanned = scanSong (take.sound, { loop, loop, loop }, false);

    CHECK (scanned.passages.size() == 3);
    REQUIRE (scanned.scan.getPassages().size() == 1);
    const auto& passage = scanned.scan.getPassages()[0];

    CHECK (passage.firstCell >= 600);
    CHECK (passage.firstCell <= 602);
    CHECK (endOf (passage) <= at (8.0));
    CHECK (endOf (passage) >= at (8.0) - 2 * cellLength);
    CHECK (passage == scanned.passages[2]);

    const auto breaths = taken (scanned.scan, scan::Kind::breath);
    REQUIRE (breaths.size() == 1);
    CHECK (std::abs (seconds (breaths[0].start) - Take::breathAt) <= 0.04);
    CHECK (taken (scanned.scan, scan::Kind::click).size() == 1);

    // Every pass went to the looping point.
    for (const auto& pass : scanned.passages)
        CHECK (endOf (pass) >= at (8.0) - 2 * cellLength);
}

TEST_CASE ("l'hôte s'arrête net : le passage finit un peu avant, rien n'est inventé", "[capture]")
{
    const auto take = makeTake();
    const std::int64_t to = at (8.0);
    const auto scanned = scanSong (take.sound, { { 0, to } }, true, false);

    REQUIRE (scanned.passages.size() == 1);
    const auto& passage = scanned.passages[0];
    const int delay = scanned.format.findingsDelay;
    INFO ("fin du passage : " << seconds (endOf (passage)) << " s ; retard des trouvailles : " << seconds (delay) << " s");
    CHECK (delay > 0);
    CHECK (endOf (passage) <= to - delay);
    CHECK (endOf (passage) >= to - delay - 2 * cellLength);

    // What it holds is what the whole take holds there.
    const auto whole = scanSong (take.sound, { { 0, take.sound.getNumSamples() } });
    const auto& reference = whole.passages[0];
    REQUIRE (reference.cells.size() > passage.cells.size());

    for (size_t i = 0; i < passage.cells.size(); ++i)
        if (passage.cells[i] != reference.cells[i])
            FAIL ("cellule " << i << " différente");

    // The click on the note, at 7.90 s, is too close to the end to be told of in full.
    for (const auto& click : passage.clicks)
        CHECK (startOf (passage) + click.last < endOf (passage));
}

TEST_CASE ("l'hôte continue après l'arrêt : le passage va jusqu'au bout", "[capture]")
{
    const auto take = makeTake();
    const std::int64_t to = at (8.0);
    const auto scanned = scanSong (take.sound, { { 0, to } });

    REQUIRE (scanned.passages.size() == 1);
    CHECK (endOf (scanned.passages[0]) == to);
    CHECK (taken (scanned.scan, scan::Kind::click).size() == 1);
    CHECK (taken (scanned.scan, scan::Kind::breath).size() == 1);
}

TEST_CASE ("moins d'une demi-seconde de lecture : rien n'est retenu", "[capture]")
{
    const auto take = makeTake();
    CHECK (scanSong (take.sound, { { at (1.0), at (1.4) } }).passages.empty());
    CHECK (scanSong (take.sound, { { at (1.0), at (1.4) } }, true, false).passages.empty());

    // A little more than half a second is enough.
    const auto enough = scanSong (take.sound, { { at (1.0), at (1.55) } });
    REQUIRE (enough.passages.size() == 1);
    CHECK (enough.passages[0].cells.size() >= 50);

    // Nothing played at all.
    CHECK (scanSong (take.sound, {}).passages.empty());
}

TEST_CASE ("le résultat ne dépend pas de la taille des blocs", "[capture]")
{
    const auto take = makeTake();
    const std::vector<Play> plays { { 0, at (3.0) }, { at (5.0), take.sound.getNumSamples() } };

    const auto regular = scanSong (take.sound, plays);
    const auto uneven = scanSong (take.sound, plays, true, true, sampleRate, { 1, 64, 4096, 0, 333 });

    REQUIRE (regular.scan.getPassages().size() == 2);
    REQUIRE (uneven.scan.getPassages().size() == 2);
    CHECK (regular.scan.getPassages() == uneven.scan.getPassages());
    CHECK (sameMarks (regular.scan, uneven.scan));
    CHECK (regular.scan.toText() == uneven.scan.toText());

    // Tiny blocks only, on a part of it.
    const std::vector<Play> part { { at (6.5), at (7.5) } };
    const auto small = scanSong (take.sound, part, true, true, sampleRate, { 1, 2, 3 });
    const auto large = scanSong (take.sound, part, true, true, sampleRate, { 8192 });
    REQUIRE (small.scan.getPassages().size() == 1);
    CHECK (small.scan.getPassages() == large.scan.getPassages());
}

TEST_CASE ("la file déborde : ce qui était en cours est abandonné en entier, la suite est bonne", "[capture]")
{
    const auto take = makeTake();
    ScanRig rig (sampleRate, 256);
    std::int64_t position = 0;

    // Two seconds with nobody to empty the queue.
    CHECK_FALSE (rig.recorder.takeOverflow());

    for (; position < at (2.0); position += 512)
        rig.feed (take.sound, position, 512, true, false);

    CHECK (rig.recorder.takeOverflow());
    CHECK_FALSE (rig.recorder.takeOverflow()); // said once
    CHECK (rig.queue.getNumWaiting() <= 256);

    // The reading goes on, emptied as it should be.
    const std::int64_t resumedAt = position;

    for (; position < at (6.0); position += 512)
        rig.feed (take.sound, position, 512, true);

    for (int i = 0; i < 30; ++i)
        rig.feed (take.sound, 0, 512, false);

    rig.flush();
    CHECK_FALSE (rig.recorder.takeOverflow());

    // One passage, from where the queue was emptied again, without a hole.
    REQUIRE (rig.finished.size() == 1);
    const auto& passage = rig.finished[0].passage;
    INFO ("passage de " << seconds (startOf (passage)) << " à " << seconds (endOf (passage)) << " s");
    CHECK (startOf (passage) >= resumedAt);
    CHECK (startOf (passage) <= resumedAt + 2 * cellLength);
    CHECK (endOf (passage) == position - position % cellLength);

    const auto whole = scanSong (take.sound, { { 0, take.sound.getNumSamples() } });
    const auto& reference = whole.passages[0];

    for (size_t i = 0; i < passage.cells.size(); ++i)
        if (passage.cells[i] != reference.cells[(size_t) (passage.firstCell - reference.firstCell) + i])
            FAIL ("cellule " << passage.firstCell + (std::int64_t) i << " différente");

    // Nothing of what came before the overflow is there.
    for (const auto& pop : passage.pops)
        CHECK (startOf (passage) + pop.start >= resumedAt);
}

TEST_CASE ("le chemin remis à zéro en pleine lecture : deux passages, aucun à trous", "[capture]")
{
    const auto take = makeTake();
    ScanRig rig;
    std::int64_t position = 0;

    for (; position < at (3.0); position += 512)
        rig.feed (take.sound, position, 512, true);

    const std::int64_t resetAt = position;
    rig.path.reset();
    rig.recorder.pathWasReset();
    CHECK (rig.path.getInputTime() == 0);

    for (; position < at (7.0); position += 512)
        rig.feed (take.sound, position, 512, true);

    for (int i = 0; i < 30; ++i)
        rig.feed (take.sound, 0, 512, false);

    rig.flush();

    // The first one closes as it stands: its last findings never came.
    REQUIRE (rig.finished.size() == 2);
    const auto& first = rig.finished[0].passage;
    const auto& second = rig.finished[1].passage;
    CHECK (first.firstCell == 1);
    CHECK (endOf (first) <= resetAt - rig.format.findingsDelay);
    CHECK (endOf (first) >= resetAt - rig.format.findingsDelay - 2 * cellLength);
    CHECK (startOf (second) >= resetAt);
    CHECK (startOf (second) <= resetAt + 2 * cellLength);
    CHECK (endOf (second) == position - position % cellLength);
}

TEST_CASE ("à 44,1 et à 96 kHz : un passage, des cellules partout", "[capture]")
{
    const auto take = makeTake();

    for (const double rate : { 44100.0, 96000.0 })
    {
        INFO (rate << " Hz");
        const auto scanned = scanSong (take.sound, { { 0, take.sound.getNumSamples() } }, true, true, rate);

        REQUIRE (scanned.passages.size() == 1);
        const auto& passage = scanned.passages[0];
        const int length = scan::cellSamples (rate);
        CHECK (scanned.scan.getCellSamples() == length);
        CHECK (passage.firstCell == 1);
        CHECK (std::abs ((int) passage.cells.size() - take.sound.getNumSamples() / length) <= 2);
        CHECK (passage.stepSamples == (int) std::lround (0.002 * rate));
        CHECK (passage.popInterval == (int) std::lround (0.001 * rate));
        CHECK (juce::exactlyEqual (scanned.scan.getSampleRate(), rate));

        int silent = 0;

        for (const auto& cell : passage.cells)
            silent += cell.level == 0 ? 1 : 0;

        CHECK (silent == 0);

        // It is saved and read back like any other.
        scan::Scan read;
        REQUIRE (scan::Scan::fromText (scanned.scan.toText(), read));
        CHECK (read.getPassages() == scanned.scan.getPassages());
    }
}

TEST_CASE ("une génération plus ancienne ressort avec son numéro", "[capture]")
{
    const auto take = makeTake();
    ScanRig rig;
    rig.generation = 7;
    std::int64_t position = 0;

    for (; position < at (2.0); position += 512)
        rig.feed (take.sound, position, 512, true);

    // The generation changes in the middle of a reading: what came before is a passage of its own.
    rig.generation = 8;
    const std::int64_t changedAt = position;

    for (; position < at (4.0); position += 512)
        rig.feed (take.sound, position, 512, true);

    for (int i = 0; i < 30; ++i)
        rig.feed (take.sound, 0, 512, false);

    rig.flush();

    REQUIRE (rig.finished.size() == 2);
    CHECK (rig.finished[0].generation == 7);
    CHECK (rig.finished[1].generation == 8);
    CHECK (endOf (rig.finished[0].passage) <= changedAt);
    CHECK (endOf (rig.finished[0].passage) >= changedAt - 2 * cellLength);
    CHECK (startOf (rig.finished[1].passage) >= changedAt);

    // Only the sixteen low bits travel.
    ScanRig other;
    other.generation = 0x12345;

    for (position = 0; position < at (1.0); position += 512)
        other.feed (take.sound, position, 512, true);

    other.flush();
    REQUIRE (other.finished.size() == 1);
    CHECK (other.finished[0].generation == 0x2345);
}

TEST_CASE ("tant qu'un passage n'est pas sorti, le constructeur de prise est occupé", "[capture]")
{
    const auto take = makeTake();
    ScanRig rig;
    CHECK_FALSE (rig.builder.isBusy());
    CHECK_FALSE (rig.recorder.isOpen());

    // The host runs without playing: nothing is said, nothing is open.
    for (int i = 0; i < 10; ++i)
        rig.feed (take.sound, 0, 512, false);

    CHECK (rig.queue.getNumWaiting() == 0);
    CHECK_FALSE (rig.recorder.isOpen());
    CHECK_FALSE (rig.builder.isBusy());

    for (std::int64_t position = 0; position < at (1.0); position += 512)
        rig.feed (take.sound, position, 512, true);

    CHECK (rig.recorder.isOpen());
    CHECK (rig.builder.isBusy());
    CHECK (rig.finished.empty());

    // The queue stays open for the findings that come late, then closes.
    int blocks = 0;

    while (rig.recorder.isOpen() && blocks < 1000)
    {
        rig.feed (take.sound, 0, 512, false);
        ++blocks;
    }

    INFO (blocks << " blocs après la fin de la lecture");
    CHECK (blocks * 512 >= rig.format.findingsDelay);
    CHECK (blocks * 512 <= rig.format.findingsDelay + 2 * 512);
    CHECK_FALSE (rig.builder.isBusy());
    CHECK (rig.finished.size() == 1);

    // Closed: the host may run for hours, nothing more goes into the queue.
    for (int i = 0; i < 10; ++i)
        rig.feed (take.sound, 0, 512, false, false);

    CHECK (rig.queue.getNumWaiting() == 0);
}

TEST_CASE ("aucune allocation côté audio pendant la capture", "[capture]")
{
    const auto take = makeTake();
    ScanRig rig, small (sampleRate, 256);
    rig.block.assign (512, 0.0f);
    small.block.assign (512, 0.0f);
    scan::Event events[256];
    long allocations = 0;
    int said = 0, lost = 0;

    {
        const AllocationGuard guard;

        // A whole reading, and the time for the queue to close.
        for (std::int64_t position = 0; position + 512 <= take.sound.getNumSamples(); position += 512)
        {
            for (int i = 0; i < 512; ++i)
                rig.block[(size_t) i] = take.sound.getSample (0, (int) position + i);

            rig.work (position, 512, true);
        }

        for (int i = 0; i < 30; ++i)
        {
            std::fill (rig.block.begin(), rig.block.end(), 0.0f);
            rig.work (0, 512, false);
        }

        said = rig.queue.getNumWaiting();

        // The path reset in the middle of a reading.
        for (int i = 0; i < 100; ++i)
            rig.work (i * 512, 512, true);

        rig.path.reset();
        rig.recorder.pathWasReset();

        for (int i = 0; i < 100; ++i)
            rig.work (i * 512, 512, true);

        // A queue that overflows, is emptied, and overflows again.
        for (int round = 0; round < 3; ++round)
        {
            for (int i = 0; i < 200; ++i)
                small.work ((round * 200 + i) * 512, 512, true);

            for (int count = small.queue.pop (events, 256); count > 0; count = small.queue.pop (events, 256))
                for (int i = 0; i < count; ++i)
                    lost += events[i].type == scan::Event::Type::lost ? 1 : 0;
        }

        allocations = guard.getCount();
    }

    CHECK (allocations == 0);
    CHECK (said > 5000);
    CHECK_FALSE (rig.recorder.takeOverflow());
    CHECK (small.recorder.takeOverflow());
    CHECK (lost == 2);
}

#ifdef NDEBUG
TEST_CASE ("cinq minutes de prise se digèrent en moins de cinq secondes", "[capture]")
{
    const auto take = makeTake();
    ScanRig rig;
    scan::Event events[256];
    std::chrono::steady_clock::duration spent {};
    std::int64_t position = 0;

    const auto digest = [&]
    {
        for (;;)
        {
            const int count = rig.queue.pop (events, 256);

            if (count == 0)
                break;

            const auto start = std::chrono::steady_clock::now();

            for (int i = 0; i < count; ++i)
                rig.builder.push (events[i]);

            spent += std::chrono::steady_clock::now() - start;
        }
    };

    // The take, 32 times over: 304 s read in one go.
    for (int pass = 0; pass < 32; ++pass)
        for (int done = 0; done < take.sound.getNumSamples(); done += 512)
        {
            const int length = juce::jmin (512, take.sound.getNumSamples() - done);
            rig.block.assign ((size_t) length, 0.0f);

            for (int i = 0; i < length; ++i)
                rig.block[(size_t) i] = take.sound.getSample (0, done + i);

            rig.work (position, length, true);
            position += length;
            digest();
        }

    for (int i = 0; i < 30; ++i)
    {
        rig.block.assign (512, 0.0f);
        rig.work (0, 512, false);
        digest();
    }

    const auto start = std::chrono::steady_clock::now();
    rig.builder.flush();
    rig.collect();
    spent += std::chrono::steady_clock::now() - start;

    REQUIRE (rig.finished.size() == 1);
    const auto& passage = rig.finished[0].passage;
    const double length = seconds (endOf (passage) - startOf (passage));
    const double took = std::chrono::duration<double> (spent).count();
    WARN ("digestion de " << length << " s de prise : " << took << " s ; " << passage.breaths.size() << " respirations, "
          << passage.clicks.size() << " bruits de bouche, " << passage.pops.size() << " pops");

    CHECK (length > 300.0);
    CHECK (took < 5.0);
    CHECK (passage.breaths.size() >= 32);
    CHECK (passage.clicks.size() >= 64);
    CHECK (passage.pops.size() >= 32);
}
#endif

TEST_CASE ("le fil d'arrière-plan publie tout seul", "[capture]")
{
    const auto told = sayTheTake();
    const auto& said = told.events;
    REQUIRE (said.size() > 5000);

    // What the builder alone makes of it.
    scan::TakeBuilder alone (told.format);

    for (const auto& one : said)
        alone.push (one);

    alone.flush();
    const auto expected = alone.takeFinished();
    REQUIRE (expected.size() == 1);

    // The same through the thread.
    scan::EventQueue queue;
    std::vector<scan::Finished> published;
    juce::CriticalSection lock;

    {
        scan::Digester digester (queue, [&] (scan::Finished done)
        {
            const juce::ScopedLock locked (lock);
            published.push_back (std::move (done));
        });

        digester.setFormat (told.format);
        CHECK_FALSE (digester.isBusy());
        CHECK (digester.waitUntilIdle (1000));

        for (const auto& one : said)
            REQUIRE (queue.push (one));

        CHECK (digester.isBusy());
        digester.wake();
        CHECK (digester.waitUntilIdle (5000));
        CHECK_FALSE (digester.isBusy());

        {
            const juce::ScopedLock locked (lock);
            REQUIRE (published.size() == 1);
            CHECK (published[0].passage == expected[0].passage);
            CHECK (published[0].generation == expected[0].generation);
        }

        // A reading cut short, and nothing after it: the thread finishes it by itself, a quarter of a second later.
        for (size_t i = 0; i < said.size() / 2; ++i)
            REQUIRE (queue.push (said[i]));

        digester.wake();
        bool done = false;

        for (int waited = 0; waited < 5000 && ! done; waited += 20)
        {
            juce::Thread::sleep (20);
            const juce::ScopedLock locked (lock);
            done = published.size() == 2;
        }

        CHECK (done);
    }

    // The thread is gone with the digester; nothing is published twice.
    REQUIRE (published.size() == 2);
    CHECK (published[1].passage.cells.size() < published[0].passage.cells.size());
}

TEST_CASE ("un fil d'arrière-plan réveillé pour rien ne se dit pas occupé", "[capture]")
{
    scan::EventQueue queue;
    scan::Digester digester (queue, [] (scan::Finished) {});
    digester.setFormat (captureFormatFor (48000.0));

    // Woken again and again with nothing to read: whoever asks in the
    // middle of it must not be told that something is being digested.
    int saidBusy = 0;

    for (int i = 0; i < 20000; ++i)
    {
        digester.wake();
        saidBusy += digester.isBusy() ? 1 : 0;
    }

    // And once it has answered that it is done, it is.
    for (int i = 0; i < 2000; ++i)
    {
        REQUIRE (digester.waitUntilIdle (1000));
        saidBusy += digester.isBusy() ? 1 : 0;
    }

    CHECK (saidBusy == 0);
}

TEST_CASE ("la file a débordé et plus rien n'arrive : le fil abandonne ce qui était en cours", "[capture]")
{
    const auto told = sayTheTake();
    const auto& said = told.events;
    REQUIRE (said.size() > 5000);

    const auto publishedBy = [&] (int capacity, size_t most)
    {
        scan::EventQueue queue (capacity);
        std::atomic<int> published { 0 };

        {
            scan::Digester digester (queue, [&] (scan::Finished) { ++published; });
            digester.setFormat (told.format);

            // Nobody empties the queue yet: the thread sleeps until it is woken.
            size_t pushed = 0;

            while (pushed < most && queue.push (said[pushed]))
                ++pushed;

            digester.wake();
            CHECK (digester.waitUntilIdle (5000));
        }

        return published.load();
    };

    // 4096 events of a reading, then nothing: a passage, cut where it stood.
    CHECK (publishedBy (8192, 4096) == 1);

    // The same, but the next event did not fit: how that reading went on is
    // not known, so nothing is made of it.
    CHECK (publishedBy (4096, 4097) == 0);
}
