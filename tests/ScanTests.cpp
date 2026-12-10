#include "scan/Scan.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <vector>

// The scan: what the plugin keeps of a take it has listened to - where it
// was heard, and what the cleaners found in it.

namespace
{
constexpr double sampleRate = 48000.0;
constexpr int cellLength = 480, stepLength = 96, popInterval = 48;

std::int64_t at (double seconds)
{
    return (std::int64_t) std::llround (seconds * sampleRate);
}

/** A passage made by hand: cells that tell where they are, a breath of
    0.3 s in its middle, a click across the first second and a pop half a
    second before its end. `tag` tells two passages of the same place apart. */
scan::Passage passage (double startSeconds, double lengthSeconds, std::uint8_t tag = 100)
{
    scan::Passage made;
    made.firstCell = (std::int64_t) std::llround (startSeconds * 100.0);
    const int cells = (int) std::lround (lengthSeconds * 100.0);

    for (int i = 0; i < cells; ++i)
        made.cells.push_back ({ (std::uint8_t) (1 + (made.firstCell + i) % 250), tag });

    made.stepSamples = stepLength;
    made.firstStepMiddle = stepLength / 2;
    made.popInterval = popInterval;
    made.voiceDb = -20.0f;
    made.roomDb = -70.0f;
    made.sibilantHz = 6500.0f + (float) tag;
    made.voiceKnown = true;

    // The breath: 150 steps. One of them stands a little higher above the room.
    scan::Breath breath;
    breath.firstStep = (std::int32_t) std::lround ((lengthSeconds * 0.5 - 0.15) * sampleRate / stepLength);

    for (int i = 0; i < 150; ++i)
    {
        breath.underVoice.push_back (i == 70 ? 50 : 60); // 25 dB under the singing there, 30 elsewhere
        breath.aboveRoom.push_back (i == 70 ? 50 : 40);  // 25 dB above the room there, 20 elsewhere

        for (int s = 0; s < scan::numSensitivities; ++s)
            breath.weight[(size_t) s].push_back (s >= 3 ? (std::uint8_t) (i < 10 ? 100 : 255) : (std::uint8_t) 0);
    }

    made.breaths.push_back (breath);

    scan::Click click;
    click.first = 48000 - 96;
    click.last = 48000 + 95;
    click.amount = 240;
    click.leastSensitivity = 100;
    click.underVoice = tag != 100;
    made.clicks.push_back (click);

    scan::Pop pop;
    pop.start = (std::int32_t) std::lround ((lengthSeconds - 0.5) * sampleRate);

    for (int i = 0; i < 50; ++i)
        pop.strengths.push_back ((std::uint8_t) (i < 25 ? 10 * i : 10 * (49 - i)));

    made.pops.push_back (pop);
    return made;
}

const scan::Mark* find (const scan::Scan& scanned, scan::Kind kind, double fromSeconds, double toSeconds)
{
    for (const auto& mark : scanned.getMarks())
        if (mark.kind == kind && mark.start >= at (fromSeconds) && mark.start < at (toSeconds))
            return &mark;

    return nullptr;
}

int count (const scan::Scan& scanned, scan::Kind kind)
{
    int found = 0;

    for (const auto& mark : scanned.getMarks())
        found += mark.kind == kind ? 1 : 0;

    return found;
}

juce::MemoryBlock bytesOf (const juce::String& text)
{
    juce::MemoryOutputStream stream;
    REQUIRE (juce::Base64::convertFromBase64 (stream, text));
    return stream.getMemoryBlock();
}

juce::String textOf (const juce::MemoryBlock& bytes)
{
    return juce::Base64::toBase64 (bytes.getData(), bytes.getSize());
}

/** Whether a text gives no scan, and leaves what was there alone. */
bool refused (const juce::String& text)
{
    scan::Scan kept (sampleRate, { passage (1.0, 2.0) });
    const auto before = kept.getPassages();
    const bool read = scan::Scan::fromText (text, kept);
    return ! read && kept.getPassages() == before;
}
} // namespace

TEST_CASE ("la cellule d'un endroit scanné se retrouve, ailleurs il n'y a rien", "[scan]")
{
    const scan::Scan scanned (sampleRate, { passage (2.0, 3.0), passage (10.0, 2.0, 7) });

    CHECK (juce::exactlyEqual (scanned.getSampleRate(), sampleRate));
    CHECK (scanned.getCellSamples() == cellLength);
    CHECK_FALSE (scanned.isEmpty());
    CHECK (scanned.getPassages().size() == 2);
    CHECK (std::abs (scanned.getScannedSeconds() - 5.0) < 1.0e-9);
    CHECK (scanned.getStart() == at (2.0));
    CHECK (scanned.getEnd() == at (12.0));

    scan::Cell cell;

    for (const std::int64_t inside : { 200, 201, 350, 499 })
    {
        INFO ("cellule " << inside);
        REQUIRE (scanned.cellAt (inside, cell));
        CHECK (cell.level == 1 + inside % 250);
        CHECK (cell.tilt == 100);
    }

    for (const std::int64_t inside : { 1000, 1100, 1199 })
    {
        INFO ("cellule " << inside);
        REQUIRE (scanned.cellAt (inside, cell));
        CHECK (cell.level == 1 + inside % 250);
        CHECK (cell.tilt == 7);
    }

    const scan::Cell untouched { 9, 9 };
    cell = untouched;

    for (const std::int64_t outside : { -5, 0, 199, 500, 700, 999, 1200, 100000 })
    {
        INFO ("cellule " << outside);
        CHECK_FALSE (scanned.cellAt (outside, cell));
        CHECK (cell == untouched);
    }

    // Nothing scanned: nothing anywhere.
    const scan::Scan nothing;
    CHECK (nothing.isEmpty());
    CHECK (nothing.getPassages().empty());
    CHECK (nothing.getMarks().empty());
    CHECK (juce::exactlyEqual (nothing.getScannedSeconds(), 0.0));
    CHECK (nothing.getStart() == 0);
    CHECK (nothing.getEnd() == 0);
    CHECK_FALSE (nothing.cellAt (0, cell));
    CHECK (nothing.toText().isEmpty());
}

TEST_CASE ("un nouveau morceau s'ajoute aux autres", "[scan]")
{
    const scan::Scan nothing;
    const auto first = nothing.with (sampleRate, passage (5.0, 3.0));
    const auto second = first.with (sampleRate, passage (20.0, 2.0, 7));
    const auto third = second.with (sampleRate, passage (0.0, 4.0, 8));

    // A scan never changes: each addition is another scan.
    CHECK (nothing.isEmpty());
    REQUIRE (first.getPassages().size() == 1);
    REQUIRE (second.getPassages().size() == 2);
    REQUIRE (third.getPassages().size() == 3);
    CHECK (juce::exactlyEqual (first.getSampleRate(), sampleRate));

    // In the order of the song, whatever the order they came in.
    CHECK (third.getPassages()[0] == passage (0.0, 4.0, 8));
    CHECK (third.getPassages()[1] == passage (5.0, 3.0));
    CHECK (third.getPassages()[2] == passage (20.0, 2.0, 7));
    CHECK (std::abs (third.getScannedSeconds() - 9.0) < 1.0e-9);

    // Two passages that touch stay two.
    const auto touching = first.with (sampleRate, passage (8.0, 1.0, 7));
    REQUIRE (touching.getPassages().size() == 2);
    CHECK (touching.getPassages()[0] == passage (5.0, 3.0));
    CHECK (touching.getPassages()[1] == passage (8.0, 1.0, 7));
}

TEST_CASE ("re-scanner un passage remplace ce qui était connu là, et seulement là", "[scan]")
{
    const scan::Scan whole (sampleRate, { passage (0.0, 10.0) });
    const auto again = whole.with (sampleRate, passage (4.0, 2.0, 7));

    const auto& pieces = again.getPassages();
    REQUIRE (pieces.size() == 3);
    CHECK (pieces[0].firstCell == 0);
    CHECK (pieces[0].cells.size() == 400);
    CHECK (pieces[1] == passage (4.0, 2.0, 7));
    CHECK (pieces[2].firstCell == 600);
    CHECK (pieces[2].cells.size() == 400);
    CHECK (std::abs (again.getScannedSeconds() - 10.0) < 1.0e-9);

    // The cells: the new ones between 4 and 6 s, the old ones around.
    scan::Cell cell;

    for (std::int64_t rank = 0; rank < 1000; ++rank)
    {
        REQUIRE (again.cellAt (rank, cell));

        if (cell.level != 1 + rank % 250 || cell.tilt != (rank >= 400 && rank < 600 ? 7 : 100))
            FAIL ("cellule " << rank << " : niveau " << (int) cell.level << ", pente " << (int) cell.tilt);
    }

    // What the old passage knew outside of it has not moved by a sample.
    const auto* clickBefore = find (whole, scan::Kind::click, 0.9, 1.1);
    const auto* clickAfter = find (again, scan::Kind::click, 0.9, 1.1);
    REQUIRE (clickBefore != nullptr);
    REQUIRE (clickAfter != nullptr);
    CHECK (clickAfter->start == clickBefore->start);
    CHECK (clickAfter->length == clickBefore->length);
    CHECK (clickAfter->leastSensitivity == clickBefore->leastSensitivity);

    const auto* popBefore = find (whole, scan::Kind::pop, 9.4, 9.6);
    const auto* popAfter = find (again, scan::Kind::pop, 9.4, 9.6);
    REQUIRE (popBefore != nullptr);
    REQUIRE (popAfter != nullptr);
    CHECK (popAfter->start == popBefore->start);
    CHECK (popAfter->length == popBefore->length);
    CHECK (popAfter->strength == popBefore->strength);

    // Inside: the old breath is gone, the new passage's marks are there.
    CHECK (count (again, scan::Kind::breath) == 1);
    CHECK (count (again, scan::Kind::click) == 2);
    CHECK (count (again, scan::Kind::pop) == 2);
    CHECK (find (again, scan::Kind::click, 4.9, 5.1) != nullptr);
    CHECK (find (again, scan::Kind::pop, 5.4, 5.6) != nullptr);

    // The piece after: its own numbers, counted from its new start.
    CHECK (pieces[2].stepSamples == stepLength);
    CHECK (pieces[2].firstStepMiddle == stepLength / 2); // 6 s is a whole number of steps
    CHECK (pieces[2].popInterval == popInterval);
    CHECK (juce::exactlyEqual (pieces[2].voiceDb, -20.0f));
    CHECK (juce::exactlyEqual (pieces[2].roomDb, -70.0f));
    CHECK (pieces[2].voiceKnown);
    REQUIRE (pieces[2].pops.size() == 1);
    CHECK (pieces[2].pops[0].start == at (3.5));
    CHECK (pieces[2].clicks.empty());
    CHECK (pieces[2].breaths.empty());

    // The marks come in the order of the song.
    for (size_t i = 1; i < again.getMarks().size(); ++i)
        CHECK (again.getMarks()[i].start >= again.getMarks()[i - 1].start);

    // The scan it was made from is what it was.
    REQUIRE (whole.getPassages().size() == 1);
    CHECK (whole.getPassages()[0] == passage (0.0, 10.0));
}

TEST_CASE ("re-scanner à cheval sur deux passages les raccourcit tous les deux", "[scan]")
{
    const scan::Scan two (sampleRate, { passage (0.0, 4.0), passage (6.0, 4.0, 7) });
    const auto again = two.with (sampleRate, passage (3.0, 4.0, 8));

    const auto& pieces = again.getPassages();
    REQUIRE (pieces.size() == 3);
    CHECK (pieces[0].firstCell == 0);
    CHECK (pieces[0].cells.size() == 300);
    CHECK (pieces[1] == passage (3.0, 4.0, 8));
    CHECK (pieces[2].firstCell == 700);
    CHECK (pieces[2].cells.size() == 300);
    CHECK (pieces[2].cells.front().tilt == 7);

    // A passage that covers everything replaces everything.
    const auto over = again.with (sampleRate, passage (0.0, 12.0, 9));
    REQUIRE (over.getPassages().size() == 1);
    CHECK (over.getPassages()[0] == passage (0.0, 12.0, 9));
}

TEST_CASE ("un reste de moins d'une demi-seconde est abandonné", "[scan]")
{
    const scan::Scan whole (sampleRate, { passage (0.0, 10.0) });

    const auto short1 = whole.with (sampleRate, passage (0.3, 9.7, 7));
    REQUIRE (short1.getPassages().size() == 1);
    CHECK (short1.getPassages()[0] == passage (0.3, 9.7, 7));

    // Half a second is enough.
    const auto enough = whole.with (sampleRate, passage (0.5, 9.5, 7));
    REQUIRE (enough.getPassages().size() == 2);
    CHECK (enough.getPassages()[0].cells.size() == 50);

    const auto bothEnds = whole.with (sampleRate, passage (0.49, 9.02, 7));
    REQUIRE (bothEnds.getPassages().size() == 1);
    CHECK (bothEnds.getPassages()[0].firstCell == 49);
}

TEST_CASE ("une respiration coupée est raccourcie, un clic coupé est abandonné", "[scan]")
{
    const scan::Scan whole (sampleRate, { passage (0.0, 10.0) });
    const auto* breath = find (whole, scan::Kind::breath, 4.8, 4.9);
    REQUIRE (breath != nullptr);
    CHECK (breath->start == at (4.85));
    CHECK (breath->length == 150 * stepLength);

    SECTION ("la fin de la respiration est re-scannée")
    {
        const auto again = whole.with (sampleRate, passage (5.0, 0.6, 7));
        REQUIRE (again.getPassages().size() == 3);
        const auto& before = again.getPassages()[0];
        REQUIRE (before.breaths.size() == 1);
        CHECK (before.breaths[0].underVoice.size() == 75);
        CHECK (before.breaths[0].aboveRoom.size() == 75);
        CHECK (before.breaths[0].underVoice[70] == 50);

        for (const auto& weights : before.breaths[0].weight)
            CHECK (weights.size() == 75);

        const auto* kept = find (again, scan::Kind::breath, 4.8, 4.9);
        REQUIRE (kept != nullptr);
        CHECK (kept->start == at (4.85));
        CHECK (kept->length == 75 * stepLength);
        CHECK (again.getPassages()[2].breaths.empty());
    }

    SECTION ("le début de la respiration est re-scanné")
    {
        const auto again = whole.with (sampleRate, passage (4.0, 1.0, 7));
        REQUIRE (again.getPassages().size() == 3);
        const auto& after = again.getPassages()[2];
        REQUIRE (after.breaths.size() == 1);
        CHECK (after.breaths[0].firstStep == 0);
        CHECK (after.breaths[0].underVoice.size() == 75);
        CHECK (after.breaths[0].weight[5][0] == 255);

        const auto* kept = find (again, scan::Kind::breath, 4.99, 5.01);
        REQUIRE (kept != nullptr);
        CHECK (kept->start == at (5.0));
        CHECK (kept->length == 75 * stepLength);
        CHECK (again.getPassages()[0].breaths.empty());
    }

    SECTION ("le milieu de la respiration est re-scanné : un bout de chaque côté")
    {
        // (the new passage is too short to be one by itself, but that is not with()'s business)
        const auto again = whole.with (sampleRate, passage (4.9, 0.2, 7));
        REQUIRE (again.getPassages().size() == 3);
        REQUIRE (again.getPassages()[0].breaths.size() == 1);
        REQUIRE (again.getPassages()[2].breaths.size() == 1);
        CHECK (again.getPassages()[0].breaths[0].underVoice.size() == 25);
        CHECK (again.getPassages()[2].breaths[0].underVoice.size() == 25);
        CHECK (again.getPassages()[2].breaths[0].firstStep == 0);
    }

    SECTION ("le clic est à cheval sur la coupe")
    {
        // The click goes from 2 ms before the first second to 2 ms after it.
        REQUIRE (find (whole, scan::Kind::click, 0.99, 1.0) != nullptr);
        const auto again = whole.with (sampleRate, passage (1.0, 2.0, 7));
        REQUIRE (again.getPassages().size() == 3);
        CHECK (again.getPassages()[0].clicks.empty());
        CHECK (find (again, scan::Kind::click, 0.9, 1.1) == nullptr);

        // Cut on the other side, it goes just the same.
        const auto other = whole.with (sampleRate, passage (0.0, 1.0, 7));
        REQUIRE (other.getPassages().size() == 2);
        CHECK (other.getPassages()[1].clicks.empty());
    }

    SECTION ("le pop est à cheval sur la coupe")
    {
        // The pop goes from 9.5 to 9.55 s.
        REQUIRE (find (whole, scan::Kind::pop, 9.4, 9.6) != nullptr);
        const auto again = whole.with (sampleRate, passage (9.52, 0.48, 7));
        REQUIRE (again.getPassages().size() == 2);
        CHECK (again.getPassages()[0].pops.empty());

        // Cut on the other side, it goes just the same; one that is whole stays, counted from the new start.
        auto early = passage (0.0, 10.0);
        early.pops[0].start = (std::int32_t) at (2.0);
        const scan::Scan other (sampleRate, { early });

        const auto through = other.with (sampleRate, passage (0.0, 2.02, 7));
        REQUIRE (through.getPassages().size() == 2);
        CHECK (through.getPassages()[1].pops.empty());

        const auto clear = other.with (sampleRate, passage (0.0, 1.5, 7));
        REQUIRE (clear.getPassages().size() == 2);
        REQUIRE (clear.getPassages()[1].pops.size() == 1);
        CHECK (clear.getPassages()[1].pops[0].start == at (0.5));
        CHECK (clear.getPassages()[1].pops[0].strengths == early.pops[0].strengths);
    }
}

TEST_CASE ("un scan d'une autre fréquence est remplacé par le nouveau passage", "[scan]")
{
    const scan::Scan old (sampleRate, { passage (0.0, 3.0), passage (5.0, 3.0) });

    scan::Passage fresh;
    fresh.firstCell = 100;
    fresh.cells.assign (300, scan::Cell { 80, 90 });
    fresh.stepSamples = 88;
    fresh.firstStepMiddle = 44;
    fresh.popInterval = 44;

    const auto replaced = old.with (44100.0, fresh);
    CHECK (juce::exactlyEqual (replaced.getSampleRate(), 44100.0));
    CHECK (replaced.getCellSamples() == 440);
    REQUIRE (replaced.getPassages().size() == 1);
    CHECK (replaced.getPassages()[0] == fresh);
    CHECK (replaced.getStart() == 100 * 440);
    CHECK (std::abs (replaced.getScannedSeconds() - 300 * 440 / 44100.0) < 1.0e-9);
}

TEST_CASE ("les marques : une plage pour la respiration, un point pour le clic et le pop", "[scan]")
{
    const scan::Scan scanned (sampleRate, { passage (2.0, 4.0) });
    REQUIRE (scanned.getMarks().size() == 3);

    const auto& click = scanned.getMarks()[0];
    CHECK (click.kind == scan::Kind::click);
    CHECK (click.start == at (2.0) + 48000 - 96);
    CHECK (click.length == 192);
    CHECK (click.leastSensitivity == 100);

    // The breath: from the start of its first step to the end of its last.
    const auto& breath = scanned.getMarks()[1];
    CHECK (breath.kind == scan::Kind::breath);
    CHECK (breath.start == at (2.0) + at (1.85));
    CHECK (breath.length == 150 * stepLength);

    for (int s = 0; s < scan::numSensitivities; ++s)
    {
        INFO ("Sensibilité " << s * 10 << " %");
        CHECK (breath.strength[(size_t) s] == (s >= 3 ? 255 : 0));
    }

    // Its levels: those of the step that stands highest above the room.
    CHECK (std::abs (breath.underVoiceDb - 25.0f) < 1.0e-4f);
    CHECK (std::abs (breath.aboveRoomDb - 25.0f) < 1.0e-4f);

    const auto& pop = scanned.getMarks()[2];
    CHECK (pop.kind == scan::Kind::pop);
    CHECK (pop.start == at (2.0) + at (3.5));
    CHECK (pop.length == 50 * popInterval);
    CHECK (pop.strength[0] == 240);
}

TEST_CASE ("ce que le module enlève à une marque", "[scan]")
{
    const auto about = [] (float value, float expected) { return std::abs (value - expected) < 0.05f; };

    scan::CleanerSettings settings;
    settings.breathAmount = 1.0f;
    settings.breathSensitivity = 0.5f;
    settings.popAmount = 0.5f;
    settings.mouthSensitivity = 0.5f;

    SECTION ("une respiration")
    {
        // 30 dB under the singing, 20 dB above the room, taken in full at every Sensibilité.
        scan::Mark breath;
        breath.kind = scan::Kind::breath;
        breath.strength.fill (255);
        breath.underVoiceDb = 30.0f;
        breath.aboveRoomDb = 20.0f;

        CHECK (about (scan::reductionDb (breath, settings), 20.0f)); // down to the room, no lower

        settings.breathAmount = 0.5f; // the ceiling 35 dB under the singing: 5 dB to go
        CHECK (about (scan::reductionDb (breath, settings), 100.0f * 0.5f * std::sqrt (0.5f) - 30.0f));

        settings.breathAmount = 0.3f; // the ceiling is above it: left alone
        CHECK (juce::exactlyEqual (scan::reductionDb (breath, settings), 0.0f));

        settings.breathAmount = 1.0f;
        settings.breathOn = false;
        CHECK (juce::exactlyEqual (scan::reductionDb (breath, settings), 0.0f));
        settings.breathOn = true;

        // Between two of the eleven: in proportion.
        breath.strength.fill (0);

        for (size_t s = 5; s < breath.strength.size(); ++s)
            breath.strength[s] = 255;

        settings.breathSensitivity = 0.4f;
        CHECK (juce::exactlyEqual (scan::reductionDb (breath, settings), 0.0f));
        settings.breathSensitivity = 0.45f;
        CHECK (about (scan::reductionDb (breath, settings), 10.0f));
        settings.breathSensitivity = 0.5f;
        CHECK (about (scan::reductionDb (breath, settings), 20.0f));
        settings.breathSensitivity = 1.0f;
        CHECK (about (scan::reductionDb (breath, settings), 20.0f));
        settings.breathSensitivity = 0.0f;
        CHECK (juce::exactlyEqual (scan::reductionDb (breath, settings), 0.0f));

        // Never more than the module can take.
        breath.strength.fill (255);
        breath.underVoiceDb = 5.0f;
        breath.aboveRoomDb = 120.0f;
        settings.breathAmount = 1.0f;
        CHECK (about (scan::reductionDb (breath, settings), 80.0f));
    }

    SECTION ("un bruit de bouche")
    {
        scan::Mark click;
        click.kind = scan::Kind::click;
        click.leastSensitivity = 100; // taken from Sensibilité 40 % on

        settings.mouthSensitivity = 0.39f;
        CHECK (juce::exactlyEqual (scan::reductionDb (click, settings), 0.0f));
        settings.mouthSensitivity = 0.40f;
        CHECK (about (scan::reductionDb (click, settings), 30.0f));
        settings.mouthSensitivity = 1.0f;
        CHECK (about (scan::reductionDb (click, settings), 30.0f));
        settings.mouthSensitivity = 0.0f;
        CHECK (juce::exactlyEqual (scan::reductionDb (click, settings), 0.0f));

        settings.mouthSensitivity = 1.0f;
        settings.mouthOn = false;
        CHECK (juce::exactlyEqual (scan::reductionDb (click, settings), 0.0f));

        // Sensibilité at 0 takes nothing, not even the most obvious click.
        settings.mouthOn = true;
        settings.mouthSensitivity = 0.0f;
        click.leastSensitivity = 1;
        CHECK (juce::exactlyEqual (scan::reductionDb (click, settings), 0.0f));
        settings.mouthSensitivity = 0.004f;
        CHECK (about (scan::reductionDb (click, settings), 30.0f));
    }

    SECTION ("un pop")
    {
        scan::Mark pop;
        pop.kind = scan::Kind::pop;
        pop.strength[0] = 255;

        CHECK (about (scan::reductionDb (pop, settings), 12.0f));
        settings.popAmount = 1.0f;
        CHECK (about (scan::reductionDb (pop, settings), 24.0f));
        pop.strength[0] = 128;
        CHECK (about (scan::reductionDb (pop, settings), 12.05f));
        settings.popAmount = 0.0f;
        CHECK (juce::exactlyEqual (scan::reductionDb (pop, settings), 0.0f));
        settings.popAmount = 1.0f;
        settings.popOn = false;
        CHECK (juce::exactlyEqual (scan::reductionDb (pop, settings), 0.0f));
    }
}

TEST_CASE ("le texte du scan se relit à l'identique", "[scan]")
{
    auto odd = passage (20.0, 2.5, 9);
    odd.firstStepMiddle = 17;
    odd.voiceKnown = false;
    odd.voiceDb = -31.25f;
    odd.roomDb = -64.5f;
    odd.breaths.clear();
    odd.pops.clear();

    const scan::Scan scanned (sampleRate, { passage (0.0, 10.0), passage (12.0, 3.0, 7), odd });
    const auto text = scanned.toText();
    REQUIRE (text.isNotEmpty());
    CHECK (text.containsOnly ("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/="));

    scan::Scan read;
    REQUIRE (scan::Scan::fromText (text, read));
    CHECK (juce::exactlyEqual (read.getSampleRate(), sampleRate));
    REQUIRE (read.getPassages().size() == 3);
    CHECK (read.getPassages() == scanned.getPassages());
    CHECK (read.getMarks().size() == scanned.getMarks().size());
    CHECK (read.toText() == text);

    // Another rate, with what does not fall on round numbers.
    scan::Passage fresh;
    fresh.firstCell = 123456;
    fresh.cells.assign (77, scan::Cell { 80, 90 });
    fresh.stepSamples = 384;
    fresh.firstStepMiddle = 383;
    fresh.popInterval = 192;
    const scan::Scan fast (192000.0, { fresh });
    REQUIRE (scan::Scan::fromText (fast.toText(), read));
    CHECK (juce::exactlyEqual (read.getSampleRate(), 192000.0));
    CHECK (read.getPassages() == fast.getPassages());

    // The text is made once, with the scan.
    CHECK (scanned.toText().toRawUTF8() == scanned.toText().toRawUTF8());
}

TEST_CASE ("trente minutes à 192 kHz : les positions tiennent", "[scan]")
{
    scan::Passage longOne;
    longOne.firstCell = 0;
    longOne.cells.assign (180000, scan::Cell { 80, 90 });
    longOne.stepSamples = 384;
    longOne.firstStepMiddle = 192;
    longOne.popInterval = 192;

    scan::Click click;
    click.first = 345599000;
    click.last = 345599700;
    click.amount = 200;
    click.leastSensitivity = 50;
    longOne.clicks.push_back (click);

    const scan::Scan scanned (192000.0, { longOne });
    CHECK (std::abs (scanned.getScannedSeconds() - 1800.0) < 1.0e-6);
    CHECK (scanned.getEnd() == 345600000);
    REQUIRE (scanned.getMarks().size() == 1);
    CHECK (scanned.getMarks()[0].start == 345599000);

    scan::Scan read;
    REQUIRE (scan::Scan::fromText (scanned.toText(), read));
    CHECK (read.getPassages() == scanned.getPassages());
}

TEST_CASE ("un texte abîmé ne donne aucun scan et ne plante pas", "[scan]")
{
    const scan::Scan scanned (sampleRate, { passage (0.0, 10.0), passage (12.0, 3.0, 7) });
    const auto text = scanned.toText();

    // The right text is read.
    {
        scan::Scan read;
        REQUIRE (scan::Scan::fromText (text, read));
    }

    CHECK (refused (""));
    CHECK (refused ("n'importe quoi"));
    CHECK (refused (juce::String::fromUTF8 ("é à ç — \xE2\x82\xAC")));
    CHECK (refused ("AAAA"));
    CHECK (refused ("===="));

    // Valid Base64 of random bytes.
    juce::Random random (20261209);

    for (const int size : { 1, 5, 16, 17, 100, 4096 })
    {
        juce::MemoryBlock noise ((size_t) size);

        for (int i = 0; i < size; ++i)
            noise[i] = (char) random.nextInt (256);

        INFO (size << " octets au hasard");
        CHECK (refused (textOf (noise)));
    }

    // The right text, cut short.
    int cuts = 0;

    for (int length = 0; length < text.length(); length += juce::jmax (1, text.length() / 200))
    {
        INFO ("texte coupé à " << length << " caractères sur " << text.length());
        CHECK (refused (text.substring (0, length)));
        ++cuts;
    }

    CHECK (cuts > 20);
    CHECK (refused (text.dropLastCharacters (1)));
    CHECK (refused (text.dropLastCharacters (4)));
    CHECK (refused (text + "AAAA"));

    // The right bytes with something changed.
    const auto bytes = bytesOf (text);
    REQUIRE (bytes.getSize() > 64);

    {
        auto future = bytes;
        future[4] = 2; // the format number: one this version does not know
        CHECK (refused (textOf (future)));
    }

    {
        auto renamed = bytes;
        renamed[0] = 'X';
        CHECK (refused (textOf (renamed)));
    }

    // Damage is seen - or changes nothing: the packing has bits that do not
    // count, and what comes out of it is checked byte for byte.
    int flips = 0, harmless = 0;

    for (size_t i = 6; i < bytes.getSize(); i += 1 + bytes.getSize() / 300)
    {
        auto damaged = bytes;
        damaged[i] = (char) (damaged[i] ^ 0x55);
        ++flips;

        scan::Scan read;

        if (scan::Scan::fromText (textOf (damaged), read))
        {
            INFO ("octet " << i << " sur " << bytes.getSize());
            CHECK (read.getPassages() == scanned.getPassages());
            CHECK (juce::exactlyEqual (read.getSampleRate(), scanned.getSampleRate()));
            ++harmless;
        }
    }

    CAPTURE (flips, harmless);
    CHECK (flips > 100);
    CHECK (harmless * 20 <= flips);

    // The sizes and the check in the header: each of their bytes counts.
    for (size_t i = 6; i < 18; ++i)
    {
        auto damaged = bytes;
        damaged[i] = (char) (damaged[i] ^ 0x01);
        INFO ("octet " << i << " de l'en-tête");
        CHECK (refused (textOf (damaged)));
    }
}

TEST_CASE ("un scan qui ne tient pas debout n'est pas relu", "[scan]")
{
    const auto textFrom = [] (std::vector<scan::Passage> passages, double rate = sampleRate)
    {
        return scan::Scan (rate, std::move (passages)).toText();
    };

    // The same things, in order: read.
    {
        scan::Scan read;
        REQUIRE (scan::Scan::fromText (textFrom ({ passage (0.0, 3.0), passage (3.0, 3.0) }), read));
    }

    CHECK (refused (textFrom ({ passage (3.0, 3.0), passage (0.0, 3.0) })));  // not in order
    CHECK (refused (textFrom ({ passage (0.0, 3.0), passage (2.99, 3.0) }))); // one over the other
    CHECK (refused (textFrom ({ passage (0.0, 3.0) }, 0.0)));
    CHECK (refused (textFrom ({ passage (0.0, 3.0) }, -48000.0)));
    CHECK (refused (textFrom ({ passage (0.0, 3.0) }, 1.0e9)));
    CHECK (refused (textFrom ({ passage (-1.0, 3.0) }))); // before the start of the song

    const auto broken = [&] (const std::function<void (scan::Passage&)>& damage)
    {
        auto made = passage (0.0, 3.0);
        damage (made);
        return refused (textFrom ({ made }));
    };

    CHECK (broken ([] (scan::Passage& p) { p.cells.clear(); }));
    CHECK (broken ([] (scan::Passage& p) { p.stepSamples = 0; }));
    CHECK (broken ([] (scan::Passage& p) { p.stepSamples = -96; }));
    CHECK (broken ([] (scan::Passage& p) { p.popInterval = 0; }));
    CHECK (broken ([] (scan::Passage& p) { p.firstStepMiddle = -1; }));
    CHECK (broken ([] (scan::Passage& p) { p.voiceDb = std::numeric_limits<float>::quiet_NaN(); }));
    CHECK (broken ([] (scan::Passage& p) { p.clicks[0].first = -5; }));
    CHECK (broken ([] (scan::Passage& p) { p.clicks[0].last = p.clicks[0].first - 1; }));
    CHECK (broken ([] (scan::Passage& p) { p.clicks[0].last = 3 * 48000; })); // past the end
    CHECK (broken ([] (scan::Passage& p) { p.clicks[0].leastSensitivity = 0; }));
    CHECK (broken ([] (scan::Passage& p) { p.pops[0].start = -1; }));
    CHECK (broken ([] (scan::Passage& p) { p.pops[0].start = 3 * 48000 - 10; }));
    CHECK (broken ([] (scan::Passage& p) { p.pops[0].strengths.clear(); }));
    CHECK (broken ([] (scan::Passage& p) { p.breaths[0].firstStep = -1; }));
    CHECK (broken ([] (scan::Passage& p) { p.breaths[0].firstStep = 3 * 500 - 10; })); // runs past the end
    CHECK (broken ([] (scan::Passage& p) { p.breaths.push_back (p.breaths[0]); }));    // twice the same steps
}

TEST_CASE ("une minute de prise chargée pèse moins de 100 ko", "[scan]")
{
    juce::Random random (5);

    scan::Passage minute;
    minute.firstCell = 1000;
    minute.stepSamples = stepLength;
    minute.firstStepMiddle = 48;
    minute.popInterval = popInterval;
    minute.voiceDb = -18.0f;
    minute.roomDb = -72.0f;
    minute.voiceKnown = true;

    // Levels and tilts with nothing to them: the worst there is to pack.
    for (int i = 0; i < 6000; ++i)
        minute.cells.push_back ({ (std::uint8_t) random.nextInt (256), (std::uint8_t) random.nextInt (256) });

    // Thirty breaths of 0.4 s, one every two seconds.
    for (int b = 0; b < 30; ++b)
    {
        scan::Breath breath;
        breath.firstStep = 100 + b * 1000;
        int under = 60, above = 40;

        for (int i = 0; i < 200; ++i)
        {
            under = juce::jlimit (0, 255, under + random.nextInt (13) - 6); // +-3 dB from a step to the next
            above = juce::jlimit (0, 255, above + random.nextInt (13) - 6);
            breath.underVoice.push_back ((std::uint8_t) under);
            breath.aboveRoom.push_back ((std::uint8_t) above);

            // The reduction comes in and goes out over 40 ms; the higher Sensibilité is, the more is taken.
            const int ramp = juce::jmin (255, i * 13, (199 - i) * 13);

            for (int s = 0; s < scan::numSensitivities; ++s)
                breath.weight[(size_t) s].push_back ((std::uint8_t) (s < 2 ? 0 : juce::jmin (ramp, 105 + 15 * s)));
        }

        minute.breaths.push_back (breath);
    }

    for (int c = 0; c < 60; ++c)
    {
        scan::Click click;
        click.first = 20000 + c * 48000;
        click.last = click.first + 150 + random.nextInt (200);
        click.amount = (std::uint8_t) (128 + random.nextInt (120));
        click.leastSensitivity = (std::uint8_t) (1 + random.nextInt (250));
        click.underVoice = random.nextBool();
        minute.clicks.push_back (click);
    }

    for (int p = 0; p < 10; ++p)
    {
        scan::Pop pop;
        pop.start = 40000 + p * 5 * 48000;

        for (int i = 0; i < 100; ++i)
            pop.strengths.push_back ((std::uint8_t) juce::jlimit (0, 255, (i < 20 ? i * 12 : 255 - (i - 20) * 3) + random.nextInt (9) - 4));

        minute.pops.push_back (pop);
    }

    const scan::Scan scanned (sampleRate, { minute });
    const auto size = scanned.toText().getNumBytesAsUTF8();
    INFO ("une minute : " << size << " octets");
    CHECK (size < 100000);
    CHECK (size > 10000);

    scan::Scan read;
    REQUIRE (scan::Scan::fromText (scanned.toText(), read));
    CHECK (read.getPassages() == scanned.getPassages());
}

//==============================================================================
// The choices made by hand: a noise removed or kept whatever the settings say.

namespace
{
// Where the noises of passage (2.0, 4.0) and of passage (10.0, 2.0, 7) start.
constexpr std::int64_t firstClick = 143904, firstBreath = 184800, firstPop = 264000;
constexpr std::int64_t secondBreath = 520800, secondClick = 527904, secondPop = 552000;

scan::Scan twoPassages()
{
    return scan::Scan (sampleRate, { passage (2.0, 4.0), passage (10.0, 2.0, 7) });
}

/** The first click kept, the first breath and the second pop removed. */
scan::Scan withThreeChoices (const scan::Scan& scanned)
{
    return scanned.withChoice (scan::Kind::click, firstClick, scan::Choice::kept)
        .withChoice (scan::Kind::breath, firstBreath, scan::Choice::removed)
        .withChoice (scan::Kind::pop, secondPop, scan::Choice::removed);
}

/** The click, the breath and the pop of passage (2.0, 4.0), each with a choice. */
scan::Scan onePassageChosen()
{
    return scan::Scan (sampleRate, { passage (2.0, 4.0) })
        .withChoice (scan::Kind::click, firstClick, scan::Choice::kept)
        .withChoice (scan::Kind::breath, firstBreath, scan::Choice::removed)
        .withChoice (scan::Kind::pop, firstPop, scan::Choice::removed);
}

/** The choice of the only mark of this kind that starts between two times. */
scan::Choice choiceOf (const scan::Scan& scanned, scan::Kind kind, double fromSeconds, double toSeconds)
{
    const auto* mark = find (scanned, kind, fromSeconds, toSeconds);
    REQUIRE (mark != nullptr);
    return mark->choice;
}

int countChoices (const scan::Scan& scanned)
{
    int found = 0;

    for (const auto& mark : scanned.getMarks())
        found += mark.choice != scan::Choice::automatic ? 1 : 0;

    return found;
}

const void* dataOf (const juce::String& text)
{
    return static_cast<const void*> (text.toRawUTF8());
}
} // namespace

TEST_CASE ("un choix se pose sur une marque et se relit", "[scan]")
{
    const auto scanned = twoPassages();
    REQUIRE (scanned.getMarks().size() == 6);
    CHECK_FALSE (scanned.hasChoices());
    CHECK (countChoices (scanned) == 0);

    const auto removed = scanned.withChoice (scan::Kind::breath, firstBreath, scan::Choice::removed);
    CHECK (removed.hasChoices());
    REQUIRE (removed.getMarks().size() == 6);

    // That mark, and no other; nothing else of the marks has moved.
    for (size_t i = 0; i < 6; ++i)
    {
        const auto& before = scanned.getMarks()[i];
        const auto& after = removed.getMarks()[i];
        const bool theOne = before.kind == scan::Kind::breath && before.start == firstBreath;

        INFO ("marque " << i);
        CHECK (after.choice == (theOne ? scan::Choice::removed : scan::Choice::automatic));
        CHECK (after.kind == before.kind);
        CHECK (after.start == before.start);
        CHECK (after.length == before.length);
        CHECK (after.strength == before.strength);
        CHECK (after.leastSensitivity == before.leastSensitivity);
    }

    // The scan it was made from is what it was.
    CHECK_FALSE (scanned.hasChoices());
    CHECK (countChoices (scanned) == 0);

    // One for each kind, in either passage.
    const auto three = withThreeChoices (scanned);
    CHECK (countChoices (three) == 3);
    CHECK (choiceOf (three, scan::Kind::click, 2.9, 3.1) == scan::Choice::kept);
    CHECK (choiceOf (three, scan::Kind::breath, 3.8, 3.9) == scan::Choice::removed);
    CHECK (choiceOf (three, scan::Kind::pop, 11.4, 11.6) == scan::Choice::removed);
    CHECK (choiceOf (three, scan::Kind::pop, 5.4, 5.6) == scan::Choice::automatic);
    CHECK (choiceOf (three, scan::Kind::click, 10.9, 11.1) == scan::Choice::automatic);
    CHECK (choiceOf (three, scan::Kind::breath, 10.8, 10.9) == scan::Choice::automatic);

    // The passages carry them, and are otherwise what was heard.
    REQUIRE (three.getPassages().size() == 2);
    CHECK (scan::choiceAt (three.getPassages()[0].clickChoices, 0) == scan::Choice::kept);
    CHECK (scan::choiceAt (three.getPassages()[0].breathChoices, 0) == scan::Choice::removed);
    CHECK (scan::choiceAt (three.getPassages()[0].popChoices, 0) == scan::Choice::automatic);
    CHECK (scan::choiceAt (three.getPassages()[1].popChoices, 0) == scan::Choice::removed);
    CHECK (scan::choiceAt (three.getPassages()[1].clickChoices, 0) == scan::Choice::automatic);
    CHECK (three.getPassages() == scanned.getPassages());

    // A choice can be changed, and taken back.
    const auto changed = three.withChoice (scan::Kind::breath, firstBreath, scan::Choice::kept);
    CHECK (choiceOf (changed, scan::Kind::breath, 3.8, 3.9) == scan::Choice::kept);
    CHECK (countChoices (changed) == 3);

    const auto back = changed.withChoice (scan::Kind::breath, firstBreath, scan::Choice::automatic);
    CHECK (choiceOf (back, scan::Kind::breath, 3.8, 3.9) == scan::Choice::automatic);
    CHECK (countChoices (back) == 2);
    CHECK (back.hasChoices());

    const auto none = back.withChoice (scan::Kind::click, firstClick, scan::Choice::automatic)
                          .withChoice (scan::Kind::pop, secondPop, scan::Choice::automatic);
    CHECK_FALSE (none.hasChoices());
}

TEST_CASE ("une liste de choix vide ou trop courte laisse l'automatique", "[scan]")
{
    CHECK (scan::choiceAt ({}, 0) == scan::Choice::automatic);
    CHECK (scan::choiceAt ({}, 7) == scan::Choice::automatic);

    const std::vector<scan::Choice> two { scan::Choice::kept, scan::Choice::removed };
    CHECK (scan::choiceAt (two, 0) == scan::Choice::kept);
    CHECK (scan::choiceAt (two, 1) == scan::Choice::removed);
    CHECK (scan::choiceAt (two, 2) == scan::Choice::automatic);

    // A scan made from passages that carry choices shows them.
    auto made = passage (2.0, 4.0);
    made.popChoices = { scan::Choice::kept };
    const scan::Scan scanned (sampleRate, { made });
    CHECK (scanned.hasChoices());
    CHECK (choiceOf (scanned, scan::Kind::pop, 5.4, 5.6) == scan::Choice::kept);
    CHECK (choiceOf (scanned, scan::Kind::click, 2.9, 3.1) == scan::Choice::automatic);
}

TEST_CASE ("un choix pour une marque qui n'existe pas ne change rien", "[scan]")
{
    const auto scanned = twoPassages();

    // The right kind is there to be found...
    REQUIRE (scanned.withChoice (scan::Kind::breath, firstBreath, scan::Choice::removed).hasChoices());

    // ...but not another kind at the same place, nor a sample further.
    CHECK_FALSE (scanned.withChoice (scan::Kind::click, firstBreath, scan::Choice::removed).hasChoices());
    CHECK_FALSE (scanned.withChoice (scan::Kind::pop, firstBreath, scan::Choice::removed).hasChoices());
    CHECK_FALSE (scanned.withChoice (scan::Kind::breath, firstBreath + 1, scan::Choice::removed).hasChoices());
    CHECK_FALSE (scanned.withChoice (scan::Kind::breath, firstBreath - 1, scan::Choice::removed).hasChoices());
    CHECK_FALSE (scanned.withChoice (scan::Kind::click, -5, scan::Choice::kept).hasChoices());
    CHECK_FALSE (scanned.withChoice (scan::Kind::pop, std::numeric_limits<std::int64_t>::max(), scan::Choice::kept).hasChoices());
    CHECK_FALSE (scanned.withChoice (scan::Kind::pop, std::numeric_limits<std::int64_t>::min(), scan::Choice::kept).hasChoices());

    // The choices that were there stay.
    const auto three = withThreeChoices (scanned);
    const auto same = three.withChoice (scan::Kind::click, firstBreath, scan::Choice::removed);
    CHECK (countChoices (same) == 3);
    CHECK (choiceOf (same, scan::Kind::breath, 3.8, 3.9) == scan::Choice::removed);

    // Nothing scanned: nothing to choose.
    const scan::Scan nothing;
    const auto still = nothing.withChoice (scan::Kind::breath, 0, scan::Choice::removed);
    CHECK (still.isEmpty());
    CHECK_FALSE (still.hasChoices());
    CHECK (still.choicesToText().isEmpty());
    CHECK_FALSE (nothing.withoutChoices().hasChoices());
    CHECK_FALSE (nothing.withChoicesFromText ("1;b:0:r").hasChoices());
}

TEST_CASE ("withoutChoices rend tout à l'automatique", "[scan]")
{
    const auto scanned = twoPassages();
    const auto three = withThreeChoices (scanned);
    REQUIRE (countChoices (three) == 3);

    const auto none = three.withoutChoices();
    CHECK_FALSE (none.hasChoices());
    CHECK (countChoices (none) == 0);
    CHECK (none.getMarks().size() == 6);
    CHECK (none.getPassages() == scanned.getPassages());
    CHECK (none.choicesToText().isEmpty());

    for (const auto& piece : none.getPassages())
    {
        CHECK (scan::choiceAt (piece.breathChoices, 0) == scan::Choice::automatic);
        CHECK (scan::choiceAt (piece.clickChoices, 0) == scan::Choice::automatic);
        CHECK (scan::choiceAt (piece.popChoices, 0) == scan::Choice::automatic);
    }

    // The one with choices is what it was.
    CHECK (countChoices (three) == 3);
}

TEST_CASE ("poser un choix ne recompresse pas le scan et ne change pas le numéro de prise", "[scan]")
{
    const auto scanned = twoPassages();
    const auto chosen = withThreeChoices (scanned);
    REQUIRE (chosen.hasChoices());
    REQUIRE (scanned.toText().isNotEmpty());

    // The same text, not a copy made again.
    CHECK (chosen.toText() == scanned.toText());
    CHECK (dataOf (chosen.toText()) == dataOf (scanned.toText()));
    CHECK (dataOf (chosen.withoutChoices().toText()) == dataOf (scanned.toText()));
    CHECK (dataOf (scanned.withChoicesFromText (chosen.choicesToText()).toText()) == dataOf (scanned.toText()));

    // The same take.
    CHECK (scanned.getTakeSerial() != 0);
    CHECK (chosen.getTakeSerial() == scanned.getTakeSerial());
    CHECK (chosen.withoutChoices().getTakeSerial() == scanned.getTakeSerial());
    CHECK (scanned.withChoicesFromText (chosen.choicesToText()).getTakeSerial() == scanned.getTakeSerial());

    // Another take: another number.
    CHECK (twoPassages().getTakeSerial() != scanned.getTakeSerial());
    CHECK (chosen.with (sampleRate, passage (20.0, 2.0)).getTakeSerial() != chosen.getTakeSerial());

    scan::Scan read;
    REQUIRE (scan::Scan::fromText (chosen.toText(), read));
    CHECK (read.getTakeSerial() != 0);
    CHECK (read.getTakeSerial() != chosen.getTakeSerial());
    CHECK_FALSE (read.hasChoices()); // the scan's own text holds no choice

    CHECK (scan::Scan().getTakeSerial() == 0);
}

TEST_CASE ("les choix s'écrivent et se relisent", "[scan]")
{
    const auto scanned = twoPassages();
    CHECK (scanned.choicesToText().isEmpty());

    const auto three = withThreeChoices (scanned);
    const auto text = three.choicesToText();
    CHECK (text == juce::String ("1;c:143904:k;b:184800:r;p:552000:r"));
    CHECK (text.getNumBytesAsUTF8() < (size_t) (40 * 3));

    const auto read = scanned.withChoicesFromText (text);
    REQUIRE (read.getMarks().size() == three.getMarks().size());
    CHECK (countChoices (read) == 3);

    for (size_t i = 0; i < read.getMarks().size(); ++i)
        CHECK (read.getMarks()[i].choice == three.getMarks()[i].choice);

    CHECK (read.choicesToText() == text);

    // Every mark, either way.
    auto all = scanned;

    for (const auto& mark : scanned.getMarks())
        all = all.withChoice (mark.kind, mark.start, mark.kind == scan::Kind::click ? scan::Choice::kept : scan::Choice::removed);

    CHECK (countChoices (all) == 6);
    CHECK (all.choicesToText() == juce::String ("1;c:143904:k;b:184800:r;p:264000:r;b:520800:r;c:527904:k;p:552000:r"));
    CHECK (countChoices (scanned.withChoicesFromText (all.choicesToText())) == 6);

    // With the scan's own text, as the saved state does.
    scan::Scan loaded;
    REQUIRE (scan::Scan::fromText (three.toText(), loaded));
    const auto whole = loaded.withChoicesFromText (three.choicesToText());
    CHECK (countChoices (whole) == 3);
    CHECK (choiceOf (whole, scan::Kind::click, 2.9, 3.1) == scan::Choice::kept);
    CHECK (choiceOf (whole, scan::Kind::breath, 3.8, 3.9) == scan::Choice::removed);
    CHECK (choiceOf (whole, scan::Kind::pop, 11.4, 11.6) == scan::Choice::removed);

    // Far in a long take at a high rate: still short.
    auto late = passage (0.0, 2.0);
    late.firstCell = 179000; // 1790 s
    const double highRate = 192000.0;
    const auto lateChosen = scan::Scan (highRate, { late })
                                .withChoice (scan::Kind::click, std::int64_t (179000) * 1920 + 48000 - 96, scan::Choice::removed);
    REQUIRE (lateChosen.hasChoices());
    CHECK (lateChosen.choicesToText().getNumBytesAsUTF8() < (size_t) 40);
    CHECK (scan::Scan (highRate, { late }).withChoicesFromText (lateChosen.choicesToText()).hasChoices());
}

TEST_CASE ("un texte de choix abîmé est ignoré", "[scan]")
{
    const auto scanned = twoPassages();

    // What is well written is read...
    REQUIRE (countChoices (scanned.withChoicesFromText ("1;c:143904:k;b:184800:r")) == 2);
    REQUIRE (countChoices (scanned.withChoicesFromText ("1;p:552000:r")) == 1);

    // ...and nothing of what is not.
    const char* const damaged[] = {
        "1;c:143904:k;b:1848",            // cut short in a number
        "1;c:143904:k;b:184800:",         // cut short before the choice
        "1;c:143904:k;b:184800",          // cut short before its colon
        "1;c:143904:k;b",                 // cut short after the kind
        "1;c:143904:k;",                  // an entry with nothing in it
        "1;;c:143904:k",
        ";c:143904:k",                    // no format number
        "c:143904:k",
        "2;c:143904:k",                   // a format that is not known
        "0;c:143904:k",
        "11;c:143904:k",
        "1;c:-143904:k",                  // a negative position
        "1;c:-0:k",
        "1;c:+143904:k",
        "1;c: 143904:k",
        "1;c:143904 :k",
        "1;c:14e3:k",
        "1;c:0x2322:k",
        "1;c::k",
        "1;c:99999999999999999999999:k",  // a position no take can hold
        "1;c:9223372036854775808:k",
        "1;x:143904:k",                   // a kind that is not known
        "1;C:143904:k",
        "1;cc:143904:k",
        "1;:143904:k",
        "1;c:143904:a",                   // a choice that is not known
        "1;c:143904:K",
        "1;c:143904:kk",
        "1;c:143904:k:r",
        "1,c:143904:k",
        "1;c;143904;k",
        "1;c:143904:k;p:552000:r\n",
        " 1;c:143904:k",
        "n'importe quoi",
        ";",
        ":",
        "\x01\x02\x03",
    };

    for (const auto* text : damaged)
    {
        INFO ("texte : " << text);
        const auto read = scanned.withChoicesFromText (juce::String::fromUTF8 (text));
        CHECK_FALSE (read.hasChoices());
        CHECK (read.getMarks().size() == 6);
    }

    // Not a text of choices at all: the scan's own text, a long run of semicolons.
    CHECK_FALSE (scanned.withChoicesFromText (scanned.toText()).hasChoices());
    CHECK_FALSE (scanned.withChoicesFromText (juce::String::repeatedString (";", 100000)).hasChoices());
    CHECK_FALSE (scanned.withChoicesFromText (juce::String::fromUTF8 ("1;c:143904:k;\xc3\xa9:1:r")).hasChoices());

    // Nothing to read: nothing chosen, and no harm.
    CHECK_FALSE (scanned.withChoicesFromText ({}).hasChoices());
    CHECK_FALSE (scanned.withChoicesFromText ("1").hasChoices());

    // A damaged text leaves the choices that were there.
    const auto three = withThreeChoices (scanned);
    CHECK (countChoices (three.withChoicesFromText ("1;c:527904:k;b:5208")) == 3);
}

TEST_CASE ("une entrée de choix sans marque est sautée, les autres sont prises", "[scan]")
{
    const auto scanned = twoPassages();

    // No breath starts at sample 5, no pop where the first click is.
    const auto read = scanned.withChoicesFromText ("1;c:143904:k;b:5:r;p:143904:k;p:552000:r;c:9223372036854775807:r");
    CHECK (countChoices (read) == 2);
    CHECK (choiceOf (read, scan::Kind::click, 2.9, 3.1) == scan::Choice::kept);
    CHECK (choiceOf (read, scan::Kind::pop, 11.4, 11.6) == scan::Choice::removed);
    CHECK (read.choicesToText() == juce::String ("1;c:143904:k;p:552000:r"));

    // The same mark twice: the last word stands.
    const auto twice = scanned.withChoicesFromText ("1;c:143904:k;c:143904:r");
    CHECK (countChoices (twice) == 1);
    CHECK (choiceOf (twice, scan::Kind::click, 2.9, 3.1) == scan::Choice::removed);
}

TEST_CASE ("ce que fait une marque selon son choix", "[scan]")
{
    const auto about = [] (float value, float expected) { return std::abs (value - expected) < 0.05f; };

    scan::CleanerSettings settings;
    settings.breathAmount = 1.0f;
    settings.breathSensitivity = 1.0f;
    settings.popAmount = 1.0f;
    settings.mouthSensitivity = 1.0f;

    SECTION ("une respiration")
    {
        // 30 dB under the singing, 90 dB above the room; half a breath from
        // Sensibilité 50 % on, a whole one at 100 % only.
        scan::Mark breath;
        breath.kind = scan::Kind::breath;
        breath.underVoiceDb = 30.0f;
        breath.aboveRoomDb = 90.0f;

        for (size_t s = 5; s < breath.strength.size(); ++s)
            breath.strength[s] = (std::uint8_t) (s == 10 ? 255 : 128);

        CHECK (about (scan::reductionDb (breath, settings), 70.0f));

        // Kept: left alone, whatever the settings.
        breath.choice = scan::Choice::kept;
        CHECK (juce::exactlyEqual (scan::reductionDb (breath, settings), 0.0f));

        // Removed: its largest weight and the ceiling of Quantité 100 %,
        // where the settings alone would leave it.
        settings.breathSensitivity = 0.0f;
        settings.breathAmount = 0.1f;
        breath.choice = scan::Choice::automatic;
        CHECK (juce::exactlyEqual (scan::reductionDb (breath, settings), 0.0f));
        breath.choice = scan::Choice::removed;
        CHECK (about (scan::reductionDb (breath, settings), 70.0f));

        // Never under the room, never more than the module can take.
        breath.aboveRoomDb = 20.0f;
        CHECK (about (scan::reductionDb (breath, settings), 20.0f));
        breath.underVoiceDb = 5.0f;
        breath.aboveRoomDb = 120.0f;
        CHECK (about (scan::reductionDb (breath, settings), 80.0f));

        // Its largest weight is all there is of it.
        breath.underVoiceDb = 30.0f;
        breath.aboveRoomDb = 90.0f;
        breath.strength[10] = 128;
        CHECK (about (scan::reductionDb (breath, settings), 70.0f * 128.0f / 255.0f));

        breath.choice = scan::Choice::kept;
        CHECK (juce::exactlyEqual (scan::reductionDb (breath, settings), 0.0f));
    }

    SECTION ("un bruit de bouche")
    {
        scan::Mark click;
        click.kind = scan::Kind::click;
        click.leastSensitivity = 100; // taken from Sensibilité 40 % on

        CHECK (about (scan::reductionDb (click, settings), 30.0f));
        click.choice = scan::Choice::kept;
        CHECK (juce::exactlyEqual (scan::reductionDb (click, settings), 0.0f));

        settings.mouthSensitivity = 0.1f;
        click.choice = scan::Choice::automatic;
        CHECK (juce::exactlyEqual (scan::reductionDb (click, settings), 0.0f));
        click.choice = scan::Choice::removed;
        CHECK (about (scan::reductionDb (click, settings), 30.0f));
        click.choice = scan::Choice::kept;
        CHECK (juce::exactlyEqual (scan::reductionDb (click, settings), 0.0f));
    }

    SECTION ("un pop")
    {
        scan::Mark pop;
        pop.kind = scan::Kind::pop;
        pop.strength[0] = 128;

        CHECK (about (scan::reductionDb (pop, settings), 24.0f * 128.0f / 255.0f));
        pop.choice = scan::Choice::kept;
        CHECK (juce::exactlyEqual (scan::reductionDb (pop, settings), 0.0f));

        settings.popAmount = 0.1f;
        pop.choice = scan::Choice::automatic;
        CHECK (about (scan::reductionDb (pop, settings), 2.4f * 128.0f / 255.0f));
        pop.choice = scan::Choice::removed;
        CHECK (about (scan::reductionDb (pop, settings), 24.0f * 128.0f / 255.0f));
        pop.strength[0] = 255;
        CHECK (about (scan::reductionDb (pop, settings), 24.0f));
        pop.choice = scan::Choice::kept;
        CHECK (juce::exactlyEqual (scan::reductionDb (pop, settings), 0.0f));
    }
}

TEST_CASE ("module éteint ou à 0 : rien, choix compris", "[scan]")
{
    scan::CleanerSettings all;
    all.breathAmount = 1.0f;
    all.breathSensitivity = 1.0f;
    all.popAmount = 1.0f;
    all.mouthSensitivity = 1.0f;

    scan::Mark breath;
    breath.kind = scan::Kind::breath;
    breath.strength.fill (255);
    breath.underVoiceDb = 30.0f;
    breath.aboveRoomDb = 40.0f;
    breath.choice = scan::Choice::removed;

    scan::Mark click;
    click.kind = scan::Kind::click;
    click.leastSensitivity = 1;
    click.choice = scan::Choice::removed;

    scan::Mark pop;
    pop.kind = scan::Kind::pop;
    pop.strength[0] = 255;
    pop.choice = scan::Choice::removed;

    // In play: each one goes.
    CHECK_FALSE (scan::isOutOfPlay (scan::Kind::breath, all));
    CHECK_FALSE (scan::isOutOfPlay (scan::Kind::click, all));
    CHECK_FALSE (scan::isOutOfPlay (scan::Kind::pop, all));
    CHECK (scan::reductionDb (breath, all) > 30.0f);
    CHECK (scan::reductionDb (click, all) > 29.0f);
    CHECK (scan::reductionDb (pop, all) > 23.0f);

    SECTION ("les respirations")
    {
        auto settings = all;
        settings.breathOn = false;
        CHECK (scan::isOutOfPlay (scan::Kind::breath, settings));
        CHECK (juce::exactlyEqual (scan::reductionDb (breath, settings), 0.0f));

        settings.breathOn = true;
        settings.breathAmount = 0.0f;
        CHECK (scan::isOutOfPlay (scan::Kind::breath, settings));
        CHECK (juce::exactlyEqual (scan::reductionDb (breath, settings), 0.0f));

        // Sensibilité at 0 finds no breath by itself, but the module is there for a choice.
        settings.breathAmount = 0.05f;
        settings.breathSensitivity = 0.0f;
        CHECK_FALSE (scan::isOutOfPlay (scan::Kind::breath, settings));
        CHECK (scan::reductionDb (breath, settings) > 30.0f);

        // The others are not concerned.
        settings.breathOn = false;
        CHECK_FALSE (scan::isOutOfPlay (scan::Kind::click, settings));
        CHECK_FALSE (scan::isOutOfPlay (scan::Kind::pop, settings));
        CHECK (scan::reductionDb (click, settings) > 29.0f);
        CHECK (scan::reductionDb (pop, settings) > 23.0f);
    }

    SECTION ("les bruits de bouche")
    {
        auto settings = all;
        settings.mouthOn = false;
        CHECK (scan::isOutOfPlay (scan::Kind::click, settings));
        CHECK (juce::exactlyEqual (scan::reductionDb (click, settings), 0.0f));

        settings.mouthOn = true;
        settings.mouthSensitivity = 0.0f;
        CHECK (scan::isOutOfPlay (scan::Kind::click, settings));
        CHECK (juce::exactlyEqual (scan::reductionDb (click, settings), 0.0f));

        settings.mouthSensitivity = 0.01f;
        CHECK_FALSE (scan::isOutOfPlay (scan::Kind::click, settings));
        CHECK (scan::reductionDb (click, settings) > 29.0f);

        settings.mouthOn = false;
        CHECK_FALSE (scan::isOutOfPlay (scan::Kind::breath, settings));
        CHECK_FALSE (scan::isOutOfPlay (scan::Kind::pop, settings));
    }

    SECTION ("les pops")
    {
        auto settings = all;
        settings.popOn = false;
        CHECK (scan::isOutOfPlay (scan::Kind::pop, settings));
        CHECK (juce::exactlyEqual (scan::reductionDb (pop, settings), 0.0f));

        settings.popOn = true;
        settings.popAmount = 0.0f;
        CHECK (scan::isOutOfPlay (scan::Kind::pop, settings));
        CHECK (juce::exactlyEqual (scan::reductionDb (pop, settings), 0.0f));

        settings.popAmount = 0.01f;
        CHECK_FALSE (scan::isOutOfPlay (scan::Kind::pop, settings));
        CHECK (scan::reductionDb (pop, settings) > 23.0f);

        settings.popOn = false;
        CHECK_FALSE (scan::isOutOfPlay (scan::Kind::breath, settings));
        CHECK_FALSE (scan::isOutOfPlay (scan::Kind::click, settings));
    }

    SECTION ("un réglage qui ne tient pas debout vaut 0")
    {
        auto settings = all;
        settings.popAmount = std::numeric_limits<float>::quiet_NaN();
        settings.breathAmount = -1.0f;
        settings.mouthSensitivity = std::numeric_limits<float>::quiet_NaN();
        CHECK (scan::isOutOfPlay (scan::Kind::pop, settings));
        CHECK (scan::isOutOfPlay (scan::Kind::breath, settings));
        CHECK (scan::isOutOfPlay (scan::Kind::click, settings));
        CHECK (juce::exactlyEqual (scan::reductionDb (pop, settings), 0.0f));
        CHECK (juce::exactlyEqual (scan::reductionDb (breath, settings), 0.0f));
        CHECK (juce::exactlyEqual (scan::reductionDb (click, settings), 0.0f));
    }
}

TEST_CASE ("re-scanner une prise inchangée garde les choix", "[scan]")
{
    const auto chosen = onePassageChosen();
    REQUIRE (countChoices (chosen) == 3);

    const auto again = chosen.with (sampleRate, passage (2.0, 4.0));
    REQUIRE (again.getPassages().size() == 1);
    REQUIRE (again.getMarks().size() == 3);
    CHECK (countChoices (again) == 3);
    CHECK (choiceOf (again, scan::Kind::click, 2.9, 3.1) == scan::Choice::kept);
    CHECK (choiceOf (again, scan::Kind::breath, 3.8, 3.9) == scan::Choice::removed);
    CHECK (choiceOf (again, scan::Kind::pop, 5.4, 5.6) == scan::Choice::removed);
    CHECK (again.choicesToText() == chosen.choicesToText());

    // It is another take all the same, and what was heard is the new passage.
    CHECK (again.getTakeSerial() != chosen.getTakeSerial());
    CHECK (again.getPassages()[0] == passage (2.0, 4.0));

    // The one before is what it was.
    CHECK (countChoices (chosen) == 3);

    // A longer passage over the same place: the noises are where they were in the song.
    auto longer = passage (1.0, 6.0);
    longer.clicks[0].first += 48000; // the click of passage (2.0, 4.0), counted from 1 s
    longer.clicks[0].last += 48000;
    longer.breaths[0].firstStep = (std::int32_t) ((firstBreath - at (1.0)) / stepLength);
    longer.pops[0].start = (std::int32_t) (firstPop - at (1.0));
    const auto wider = chosen.with (sampleRate, longer);
    REQUIRE (wider.getPassages().size() == 1);
    CHECK (countChoices (wider) == 3);
    CHECK (choiceOf (wider, scan::Kind::click, 2.9, 3.1) == scan::Choice::kept);
    CHECK (choiceOf (wider, scan::Kind::breath, 3.8, 3.9) == scan::Choice::removed);
    CHECK (choiceOf (wider, scan::Kind::pop, 5.4, 5.6) == scan::Choice::removed);
}

TEST_CASE ("un bruit qui n'est plus là perd son choix", "[scan]")
{
    const auto chosen = onePassageChosen();
    REQUIRE (countChoices (chosen) == 3);

    // Sung again: no click any more, the breath 0.4 s later, the pop 0.2 s earlier.
    auto fresh = passage (2.0, 4.0);
    fresh.clicks.clear();
    fresh.breaths[0].firstStep += 200;
    fresh.pops[0].start -= 9600;

    const auto again = chosen.with (sampleRate, fresh);
    REQUIRE (again.getMarks().size() == 2);
    CHECK_FALSE (again.hasChoices());
    CHECK (countChoices (again) == 0);
    CHECK (again.choicesToText().isEmpty());

    // A choice is for a noise of its kind: a pop where the click was takes nothing.
    auto swapped = passage (2.0, 4.0);
    swapped.clicks.clear();
    swapped.breaths.clear();
    swapped.pops[0].start = 48000 - 96;
    const auto other = chosen.with (sampleRate, swapped);
    REQUIRE (other.getMarks().size() == 1);
    CHECK_FALSE (other.hasChoices());

    // A scan made at another rate gives way, choices and all.
    const auto elsewhere = chosen.with (44100.0, passage (2.0, 4.0));
    CHECK_FALSE (elsewhere.hasChoices());
}

TEST_CASE ("un bruit trouvé un peu plus loin garde son choix, trop loin non", "[scan]")
{
    const auto chosen = onePassageChosen();
    REQUIRE (countChoices (chosen) == 3);

    const auto rescanned = [&chosen] (const std::function<void (scan::Passage&)>& change)
    {
        auto fresh = passage (2.0, 4.0);
        change (fresh);
        return chosen.with (sampleRate, fresh);
    };

    SECTION ("un clic : à moins de 2 ms")
    {
        const auto moved = [&rescanned] (int samples)
        {
            const auto again = rescanned ([samples] (scan::Passage& fresh)
            {
                fresh.clicks[0].first += samples;
                fresh.clicks[0].last += samples;
            });

            return choiceOf (again, scan::Kind::click, 2.9, 3.1);
        };

        CHECK (moved (48) == scan::Choice::kept);   // 1 ms later
        CHECK (moved (-48) == scan::Choice::kept);  // 1 ms earlier
        CHECK (moved (95) == scan::Choice::kept);
        CHECK (moved (-95) == scan::Choice::kept);
        CHECK (moved (96) == scan::Choice::automatic);  // 2 ms: too far
        CHECK (moved (-96) == scan::Choice::automatic);
        CHECK (moved (960) == scan::Choice::automatic); // 20 ms
        CHECK (moved (-960) == scan::Choice::automatic);
    }

    SECTION ("un clic plus long ou plus court au même début garde le sien")
    {
        const auto again = rescanned ([] (scan::Passage& fresh) { fresh.clicks[0].last += 60; });
        CHECK (choiceOf (again, scan::Kind::click, 2.9, 3.1) == scan::Choice::kept);
    }

    SECTION ("deux clics voisins : chacun le choix du plus proche")
    {
        // The old one kept; 1.5 ms before it another one, removed.
        const auto both = scan::Scan (sampleRate, { [] { auto made = passage (2.0, 4.0);
                                                         auto early = made.clicks[0];
                                                         early.first -= 72;
                                                         early.last = early.first + 20;
                                                         made.clicks.insert (made.clicks.begin(), early);
                                                         return made; }() })
                              .withChoice (scan::Kind::click, firstClick, scan::Choice::kept)
                              .withChoice (scan::Kind::click, firstClick - 72, scan::Choice::removed);
        REQUIRE (countChoices (both) == 2);

        // Found again 10 samples later, both of them.
        auto fresh = passage (2.0, 4.0);
        auto early = fresh.clicks[0];
        early.first -= 62;
        early.last = early.first + 20;
        fresh.clicks[0].first += 10;
        fresh.clicks[0].last += 10;
        fresh.clicks.push_back (early); // not in the order of the song

        const auto again = both.with (sampleRate, fresh);
        REQUIRE (count (again, scan::Kind::click) == 2);

        for (const auto& mark : again.getMarks())
            if (mark.kind == scan::Kind::click)
                CHECK (mark.choice == (mark.start == firstClick + 10 ? scan::Choice::kept : scan::Choice::removed));
    }

    SECTION ("un pop : à moins de 10 ms")
    {
        const auto moved = [&rescanned] (int samples)
        {
            const auto again = rescanned ([samples] (scan::Passage& fresh) { fresh.pops[0].start += samples; });
            return choiceOf (again, scan::Kind::pop, 5.3, 5.7);
        };

        CHECK (moved (240) == scan::Choice::removed);  // 5 ms later
        CHECK (moved (-240) == scan::Choice::removed);
        CHECK (moved (479) == scan::Choice::removed);
        CHECK (moved (-479) == scan::Choice::removed);
        CHECK (moved (480) == scan::Choice::automatic); // 10 ms: too far
        CHECK (moved (-480) == scan::Choice::automatic);
        CHECK (moved (960) == scan::Choice::automatic); // 20 ms
        CHECK (moved (-960) == scan::Choice::automatic);
    }

    SECTION ("une respiration : plus de la moitié de la plus courte en commun")
    {
        const auto moved = [&rescanned] (int steps)
        {
            const auto again = rescanned ([steps] (scan::Passage& fresh) { fresh.breaths[0].firstStep += steps; });
            return choiceOf (again, scan::Kind::breath, 3.4, 4.3);
        };

        CHECK (moved (50) == scan::Choice::removed);  // 0.1 s later: 0.2 s of 0.3 s in common
        CHECK (moved (-50) == scan::Choice::removed);
        CHECK (moved (74) == scan::Choice::removed);
        CHECK (moved (-74) == scan::Choice::removed);
        CHECK (moved (75) == scan::Choice::automatic); // half of it, no more
        CHECK (moved (-75) == scan::Choice::automatic);
        CHECK (moved (100) == scan::Choice::automatic); // 0.2 s later: 0.1 s in common
        CHECK (moved (-100) == scan::Choice::automatic);
        CHECK (moved (160) == scan::Choice::automatic); // nothing in common
    }

    SECTION ("une respiration plus courte au même endroit garde le choix")
    {
        const auto shorter = [&rescanned] (int firstKept, int steps)
        {
            const auto again = rescanned ([firstKept, steps] (scan::Passage& fresh)
            {
                auto& breath = fresh.breaths[0];
                const auto slice = [firstKept, steps] (std::vector<std::uint8_t>& bytes)
                {
                    bytes = std::vector<std::uint8_t> (bytes.begin() + firstKept, bytes.begin() + firstKept + steps);
                };

                slice (breath.underVoice);
                slice (breath.aboveRoom);

                for (auto& weights : breath.weight)
                    slice (weights);

                breath.firstStep += firstKept;
            });

            return choiceOf (again, scan::Kind::breath, 3.4, 4.3);
        };

        CHECK (shorter (60, 20) == scan::Choice::removed);  // 40 ms of it, wholly inside the old one
        CHECK (shorter (0, 10) == scan::Choice::removed);
        CHECK (shorter (140, 10) == scan::Choice::removed);
    }

    SECTION ("une respiration plus longue autour de l'ancienne garde le choix")
    {
        const auto again = rescanned ([] (scan::Passage& fresh)
        {
            auto& breath = fresh.breaths[0];
            breath.firstStep -= 100;
            breath.underVoice.insert (breath.underVoice.begin(), 300, (std::uint8_t) 60);
            breath.aboveRoom.insert (breath.aboveRoom.begin(), 300, (std::uint8_t) 40);

            for (auto& weights : breath.weight)
                weights.insert (weights.begin(), 300, (std::uint8_t) 255);
        });

        CHECK (choiceOf (again, scan::Kind::breath, 3.4, 4.3) == scan::Choice::removed);
    }
}

TEST_CASE ("re-scanner un passage ne touche pas aux choix des autres", "[scan]")
{
    // Every noise of two passages chosen.
    const auto scanned = twoPassages();
    auto all = scanned;

    for (const auto& mark : scanned.getMarks())
        all = all.withChoice (mark.kind, mark.start, mark.kind == scan::Kind::click ? scan::Choice::kept : scan::Choice::removed);

    REQUIRE (countChoices (all) == 6);

    // The second one sung again, with nothing where its noises were.
    auto fresh = passage (10.0, 2.0, 8);
    fresh.clicks.clear();
    fresh.breaths.clear();
    fresh.pops.clear();

    const auto again = all.with (sampleRate, fresh);
    REQUIRE (again.getPassages().size() == 2);
    REQUIRE (again.getMarks().size() == 3);
    CHECK (countChoices (again) == 3);
    CHECK (choiceOf (again, scan::Kind::click, 2.9, 3.1) == scan::Choice::kept);
    CHECK (choiceOf (again, scan::Kind::breath, 3.8, 3.9) == scan::Choice::removed);
    CHECK (choiceOf (again, scan::Kind::pop, 5.4, 5.6) == scan::Choice::removed);
    CHECK (again.choicesToText() == juce::String ("1;c:143904:k;b:184800:r;p:264000:r"));

    // A passage added elsewhere: nothing moves.
    const auto more = all.with (sampleRate, passage (20.0, 2.0, 9));
    REQUIRE (more.getMarks().size() == 9);
    CHECK (countChoices (more) == 6);
    CHECK (choiceOf (more, scan::Kind::click, 20.9, 21.1) == scan::Choice::automatic);
    CHECK (choiceOf (more, scan::Kind::breath, 20.8, 20.9) == scan::Choice::automatic);
    CHECK (choiceOf (more, scan::Kind::pop, 21.4, 21.6) == scan::Choice::automatic);
    CHECK (more.choicesToText() == all.choicesToText());
}

TEST_CASE ("un passage coupé en deux garde ses choix de chaque côté", "[scan]")
{
    // Ten seconds: clicks at 1 s and 8 s, pops at 2 s and 9.5 s, a breath from 4.85 to 5.15 s.
    auto made = passage (0.0, 10.0);

    auto lateClick = made.clicks[0];
    lateClick.first = 8 * 48000;
    lateClick.last = lateClick.first + 95;
    made.clicks.push_back (lateClick);

    auto earlyPop = made.pops[0];
    earlyPop.start = 2 * 48000;
    made.pops.insert (made.pops.begin(), earlyPop);

    const auto whole = scan::Scan (sampleRate, { made })
                           .withChoice (scan::Kind::click, at (8.0), scan::Choice::kept)
                           .withChoice (scan::Kind::pop, at (9.5), scan::Choice::removed)
                           .withChoice (scan::Kind::click, at (1.0) - 96, scan::Choice::removed)
                           .withChoice (scan::Kind::breath, at (4.85), scan::Choice::removed);
    REQUIRE (countChoices (whole) == 4);

    SECTION ("le milieu est re-scanné, sans bruit")
    {
        auto fresh = passage (4.0, 2.0, 7);
        fresh.clicks.clear();
        fresh.breaths.clear();
        fresh.pops.clear();

        const auto again = whole.with (sampleRate, fresh);
        REQUIRE (again.getPassages().size() == 3);
        REQUIRE (again.getMarks().size() == 4);

        // Before: the first click, removed; the first pop, never chosen.
        CHECK (choiceOf (again, scan::Kind::click, 0.9, 1.1) == scan::Choice::removed);
        CHECK (choiceOf (again, scan::Kind::pop, 1.9, 2.1) == scan::Choice::automatic);

        // After: the noises have another rank in their piece, and their choice still.
        CHECK (choiceOf (again, scan::Kind::click, 7.9, 8.1) == scan::Choice::kept);
        CHECK (choiceOf (again, scan::Kind::pop, 9.4, 9.6) == scan::Choice::removed);
        CHECK (countChoices (again) == 3);

        REQUIRE (again.getPassages()[2].clicks.size() == 1);
        REQUIRE (again.getPassages()[2].pops.size() == 1);
        CHECK (scan::choiceAt (again.getPassages()[2].clickChoices, 0) == scan::Choice::kept);
        CHECK (scan::choiceAt (again.getPassages()[2].popChoices, 0) == scan::Choice::removed);
        CHECK (scan::choiceAt (again.getPassages()[0].clickChoices, 0) == scan::Choice::removed);
        CHECK (scan::choiceAt (again.getPassages()[0].popChoices, 0) == scan::Choice::automatic);
    }

    SECTION ("une respiration raccourcie garde le sien")
    {
        auto fresh = passage (5.0, 2.0, 7);
        fresh.clicks.clear();
        fresh.breaths.clear();
        fresh.pops.clear();

        const auto again = whole.with (sampleRate, fresh);
        REQUIRE (again.getPassages().size() == 3);

        const auto* cutShort = find (again, scan::Kind::breath, 4.8, 4.9);
        REQUIRE (cutShort != nullptr);
        CHECK (cutShort->length == 75 * stepLength);
        CHECK (cutShort->choice == scan::Choice::removed);
        CHECK (countChoices (again) == 4);
    }

    SECTION ("le début est re-scanné : ce qui suit garde les siens")
    {
        auto fresh = passage (0.0, 3.0, 7);
        fresh.clicks.clear();
        fresh.breaths.clear();
        fresh.pops.clear();

        const auto again = whole.with (sampleRate, fresh);
        REQUIRE (again.getPassages().size() == 2);
        REQUIRE (again.getMarks().size() == 3);
        CHECK (choiceOf (again, scan::Kind::breath, 4.8, 4.9) == scan::Choice::removed);
        CHECK (choiceOf (again, scan::Kind::click, 7.9, 8.1) == scan::Choice::kept);
        CHECK (choiceOf (again, scan::Kind::pop, 9.4, 9.6) == scan::Choice::removed);
        CHECK (again.choicesToText() == juce::String ("1;b:232800:r;c:384000:k;p:456000:r"));
    }
}
