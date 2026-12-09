#include "TestHelpers.h"
#include "scan/Recognizer.h"
#include "scan/Scan.h"
#include "support/AllocationGuard.h"
#include "support/ScanBench.h"
#include "support/Take.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <vector>

using namespace testing;

// Is what the host plays the take that was scanned, at the place where it
// was scanned? Cell by cell, a tenth of a second after the fact.

namespace
{
constexpr double sampleRate = 48000.0;
constexpr int cellLength = 480;

std::int64_t at (double seconds, double rate = sampleRate)
{
    return (std::int64_t) std::llround (seconds * rate);
}

/** The whole song, heard once from its start. */
std::vector<Play> whole (const juce::AudioBuffer<float>& song)
{
    return { { 0, song.getNumSamples() } };
}

juce::AudioBuffer<float> louder (const juce::AudioBuffer<float>& song, float decibels)
{
    juce::AudioBuffer<float> result;
    result.makeCopyOf (song);
    result.applyGain (juce::Decibels::decibelsToGain (decibels));
    return result;
}

/** How many of the verdicts on cells [from, to[ are this one. */
int count (const Heard& heard, scan::Verdict verdict, std::int64_t from, std::int64_t to)
{
    int found = 0;

    for (const auto& cell : heard.cells)
        found += cell.second == verdict && cell.first >= from && cell.first < to ? 1 : 0;

    return found;
}
} // namespace

TEST_CASE ("la même prise au même endroit est reconnue", "[recognizer]")
{
    const auto take = makeTake();
    const auto scanned = fingerprintOnly (take.sound, 0, take.sound.getNumSamples());
    REQUIRE (scanned.getPassages().size() == 1);
    CHECK (scanned.getPassages()[0].firstCell == 1);
    CHECK (scanned.getPassages()[0].cells.size() == 949);

    const auto heard = recognise (scanned, take.sound, whole (take.sound));
    INFO (heard.recognised << " reconnues, " << heard.changed << " modifiées, " << heard.outside << " hors scan");
    CHECK (heard.share() >= 0.99);
    CHECK (heard.changed == 0);
    CHECK (heard.outside == 0);
    CHECK (heard.recognised >= 930);
    CHECK_FALSE (heard.shiftKnown);

    // Each cell has its verdict a tenth of a second later, once, in order.
    REQUIRE (heard.cells.size() >= 930);

    for (size_t i = 0; i < heard.cells.size(); ++i)
        if (heard.cells[i].first != 1 + (std::int64_t) i)
            FAIL ("verdict " << i << " sur la cellule " << heard.cells[i].first);

    // Whatever the blocks.
    const auto uneven = recognise (scanned, take.sound, whole (take.sound), sampleRate, { 1, 64, 4096, 0, 333 });
    CHECK (uneven.cells == heard.cells);
}

TEST_CASE ("partie du milieu, la prise est reconnue dès sa première cellule entière", "[recognizer]")
{
    const auto take = makeTake();
    const auto scanned = fingerprintOnly (take.sound, 0, take.sound.getNumSamples());

    // 3.21 s is where cell 321 begins: its first sample has none before it.
    const auto heard = recognise (scanned, take.sound, { { at (3.21), at (6.0) } });
    REQUIRE (heard.cells.size() > 200);
    CHECK (heard.cells[0].first == 322);
    CHECK (heard.cells[0].second == scan::Verdict::recognised);
    CHECK (heard.changed == 0);

    // From the middle of a cell: the next one.
    const auto later = recognise (scanned, take.sound, { { at (3.21) + 100, at (6.0) } });
    REQUIRE (later.cells.size() > 200);
    CHECK (later.cells[0].first == 322);
    CHECK (later.cells[0].second == scan::Verdict::recognised);
}

TEST_CASE ("6 dB de plus, 6 dB de moins : reconnue", "[recognizer]")
{
    const auto take = makeTake();
    const auto scanned = fingerprintOnly (take.sound, 0, take.sound.getNumSamples());

    for (const float gain : { 6.0f, -6.0f, 11.0f, -11.0f, 0.5f })
    {
        const auto heard = recognise (scanned, louder (take.sound, gain), whole (take.sound));
        INFO (gain << " dB : " << heard.recognised << " reconnues, " << heard.changed << " modifiées");
        CHECK (heard.share() >= 0.99);
    }
}

TEST_CASE ("plus de 12 dB d'écart : dans le doute, non", "[recognizer]")
{
    const auto take = makeTake();
    const auto scanned = fingerprintOnly (take.sound, 0, take.sound.getNumSamples());

    for (const float gain : { 15.0f, -15.0f })
    {
        const auto heard = recognise (scanned, louder (take.sound, gain), whole (take.sound));
        INFO (gain << " dB");
        CHECK (heard.recognised == 0);
        CHECK (heard.changed > 900);
    }
}

TEST_CASE ("le gain qui change en cours de lecture n'est pas la même prise", "[recognizer]")
{
    const auto take = makeTake();
    const auto scanned = fingerprintOnly (take.sound, 0, take.sound.getNumSamples());

    // 6 dB more from 4 s on: each side alone would pass.
    auto song = take.sound;
    song.applyGain (0, (int) at (4.0), song.getNumSamples() - (int) at (4.0), 2.0f);

    const auto heard = recognise (scanned, song, whole (song));
    CHECK (count (heard, scan::Verdict::recognised, 0, 390) >= 380);
    CHECK (count (heard, scan::Verdict::recognised, 400, 500) == 0);
    CHECK (count (heard, scan::Verdict::changed, 400, 500) == 100);
}

TEST_CASE ("une autre prise au même endroit n'est pas reconnue", "[recognizer]")
{
    const auto take = makeTake();
    const auto scanned = fingerprintOnly (take.sound, 0, take.sound.getNumSamples());

    // Three other notes where the take sings.
    auto other = quiet (9.5);
    addRoom (other, -80.0f, 5);
    mixIn (other, heldNote (64.0, 2.5), 0.4, sampleRate);
    mixIn (other, heldNote (55.0, 2.5), 3.2, sampleRate);
    mixIn (other, heldNote (67.0, 2.5), 6.0, sampleRate);

    const auto heard = recognise (scanned, other, whole (other));
    INFO (heard.recognised << " reconnues, " << heard.changed << " modifiées");
    CHECK (heard.share() <= 0.05);
    CHECK (heard.changed > 850);
    CHECK_FALSE (heard.shiftKnown);
}

TEST_CASE ("la même prise décalée de 50 ms n'est pas reconnue, et le décalage est trouvé", "[recognizer]")
{
    const auto take = makeTake();
    const auto scanned = fingerprintOnly (take.sound, 0, take.sound.getNumSamples());

    struct Case { int samples, expected; };

    // Round numbers of milliseconds and others: a clip is moved by any number of samples.
    for (const auto& shifted : { Case { 2400, 2400 }, Case { -2400, -2400 }, Case { 512, 512 },
                                 Case { 21600, 21600 }, Case { -14400, -14400 }, Case { 1000, 1000 },
                                 Case { 3333, 3333 }, Case { -7777, -7777 }, Case { 12345, 12345 } })
    {
        const auto song = moved (take.sound, shifted.samples);
        const auto heard = recognise (scanned, song, whole (song));
        INFO ("décalage de " << shifted.samples << " échantillons : " << heard.recognised << " reconnues, "
              << heard.changed << " modifiées ; trouvé : " << (heard.shiftKnown ? heard.shiftSamples : 0)
              << (heard.shiftKnown ? "" : " (inconnu)"));
        CHECK (heard.share() < 0.4);
        CHECK (heard.shiftKnown);
        CHECK (std::abs (heard.shiftSamples - shifted.expected) <= 48);
    }
}

TEST_CASE ("en boucle courte, le décalage finit par être trouvé", "[recognizer]")
{
    const auto take = makeTake();
    const auto scanned = fingerprintOnly (take.sound, 0, take.sound.getNumSamples());
    const auto late = moved (take.sound, 2400);

    // Two seconds alone say too little.
    CHECK_FALSE (recognise (scanned, late, { { 0, at (2.0) } }).shiftKnown);

    // The same two seconds, eight times over: a jump does not move the take.
    const std::vector<Play> loop (8, Play { 0, at (2.0) });
    const auto heard = recognise (scanned, late, loop);
    CHECK (heard.shiftKnown);
    CHECK (std::abs (heard.shiftSamples - 2400) <= 48);
}

TEST_CASE ("le décalage trouvé tient pendant un saut, s'oublie sur demande, s'efface quand la prise revient", "[recognizer]")
{
    const auto take = makeTake();
    const auto scanned = fingerprintOnly (take.sound, 0, take.sound.getNumSamples());
    const auto late = moved (take.sound, 2400);

    scan::Fingerprinter fingerprinter;
    fingerprinter.prepare (sampleRate);
    scan::Recognizer recognizer;
    recognizer.prepare (sampleRate);

    const auto hear = [&] (const juce::AudioBuffer<float>& song)
    {
        for (int position = 0; position + 512 <= song.getNumSamples(); position += 512)
        {
            const float* channel[1] = { song.getReadPointer (0, position) };

            fingerprinter.push (channel, 1, 512, position, [&] (std::int64_t subCell)
            {
                recognizer.push (fingerprinter, subCell, scanned);
            });
        }
    };

    hear (late);
    REQUIRE (recognizer.isShiftKnown());

    // A jump: the take has not moved for that.
    recognizer.reset();
    CHECK (recognizer.isShiftKnown());
    CHECK (std::abs (recognizer.getShiftSamples() - 2400) <= 48);

    // The host stopped, or the scan is another one: everything starts again.
    recognizer.forget();
    CHECK_FALSE (recognizer.isShiftKnown());
    CHECK (recognizer.getShiftSamples() == 0);

    // Found again; then the take is put back where it was scanned.
    hear (late);
    REQUIRE (recognizer.isShiftKnown());
    recognizer.reset();
    hear (take.sound);
    CHECK_FALSE (recognizer.isShiftKnown());
}

TEST_CASE ("un décalage plus petit qu'un demi-millième de seconde n'est pas annoncé", "[recognizer]")
{
    const auto take = makeTake();
    const auto scanned = fingerprintOnly (take.sound, 0, take.sound.getNumSamples());
    const auto barely = moved (take.sound, 7);
    CHECK_FALSE (recognise (scanned, barely, whole (barely)).shiftKnown);
}

TEST_CASE ("un son tenu, décalé : pas de faux décalage", "[recognizer]")
{
    // A note of three seconds, perfectly steady: moved by 50 ms it looks the same nearly everywhere.
    auto song = quiet (4.0);
    addRoom (song, -80.0f);
    mixIn (song, heldNote (57.0, 3.0), 0.5, sampleRate);
    const auto scanned = fingerprintOnly (song, 0, song.getNumSamples());

    const auto late = moved (song, 2400);
    const auto heard = recognise (scanned, late, whole (late));
    INFO (heard.recognised << " reconnues, " << heard.changed << " modifiées ; décalage "
          << (heard.shiftKnown ? heard.shiftSamples : 0));
    CHECK_FALSE (heard.shiftKnown);

    // And nothing at all to go by: a room alone.
    auto room = quiet (6.0);
    addRoom (room, -60.0f);
    const auto roomScan = fingerprintOnly (room, 0, room.getNumSamples());
    auto otherRoom = quiet (6.0);
    addRoom (otherRoom, -60.0f, 7);
    CHECK_FALSE (recognise (roomScan, otherRoom, whole (otherRoom)).shiftKnown);
}

TEST_CASE ("un silence à la place du son : non", "[recognizer]")
{
    const auto take = makeTake();
    const auto scanned = fingerprintOnly (take.sound, 0, take.sound.getNumSamples());

    // The room at -80 dB is not silence: nothing in this scan is.
    for (const auto& cell : scanned.getPassages()[0].cells)
        if (cell.level == 0)
            FAIL ("une cellule silencieuse dans le scan de la prise");

    const auto nothing = quiet (9.5);
    const auto heard = recognise (scanned, nothing, whole (nothing));
    CHECK (heard.recognised == 0);
    CHECK (heard.changed > 900);

    // And the other way round: a scan of silence, the take played over it.
    const auto silentScan = fingerprintOnly (nothing, 0, nothing.getNumSamples());
    REQUIRE (silentScan.getPassages().size() == 1);
    const auto sung = recognise (silentScan, take.sound, whole (take.sound));
    CHECK (sung.recognised == 0);

    // Silence on silence is the same take; so is next to nothing.
    CHECK (recognise (silentScan, nothing, whole (nothing)).share() >= 0.99);
    auto faint = quiet (9.5);
    addRoom (faint, -90.0f);
    CHECK (recognise (silentScan, faint, whole (faint)).share() >= 0.99);
    auto audible = quiet (9.5);
    addRoom (audible, -70.0f);
    CHECK (recognise (silentScan, audible, whole (audible)).recognised == 0);
}

TEST_CASE ("là où rien n'a été scanné : hors scan", "[recognizer]")
{
    const auto take = makeTake();
    const auto scanned = fingerprintOnly (take.sound, at (2.0), at (5.0));
    REQUIRE (scanned.getPassages().size() == 1);
    CHECK (scanned.getPassages()[0].firstCell == 201);

    const auto heard = recognise (scanned, take.sound, whole (take.sound));
    CHECK (heard.changed == 0);
    CHECK (count (heard, scan::Verdict::outside, 0, 201) == 200);
    CHECK (count (heard, scan::Verdict::recognised, 201, 500) == 299);
    CHECK (count (heard, scan::Verdict::outside, 500, 2000) >= 430);

    // What lies beyond the end of the passage does not count against its last cells.
    CHECK (count (heard, scan::Verdict::recognised, 490, 500) == 10);

    // Nothing scanned at all: no verdict.
    const auto none = recognise (scan::Scan(), take.sound, whole (take.sound));
    CHECK (none.cells.empty());
}

TEST_CASE ("une boucle : reconnue des deux côtés du saut", "[recognizer]")
{
    const auto take = makeTake();
    const auto scanned = fingerprintOnly (take.sound, 0, take.sound.getNumSamples());
    const Play loop { at (6.0), at (8.0) };

    const auto heard = recognise (scanned, take.sound, { loop, loop, loop });
    CHECK (heard.changed == 0);
    CHECK (heard.outside == 0);

    // Each pass: every whole cell has its verdict, from the first to the
    // one that ends at the loop point.
    CHECK (heard.recognised == 3 * 199);
    REQUIRE (heard.cells.size() == 3 * 199);
    CHECK (heard.cells[0].first == 601);
    CHECK (heard.cells[198].first == 799);
    CHECK (heard.cells[199].first == 601);
}

TEST_CASE ("à la fin d'une lecture, les dernières cellules sont jugées avec ce qu'elles ont eu", "[recognizer]")
{
    const auto take = makeTake();
    const auto scanned = fingerprintOnly (take.sound, 0, take.sound.getNumSamples());

    scan::Fingerprinter fingerprinter;
    fingerprinter.prepare (sampleRate);
    scan::Recognizer recognizer;
    recognizer.prepare (sampleRate);

    // Nothing heard: nothing waits.
    scan::Recognizer::Judged last[scan::Recognizer::lookAheadCells];
    CHECK (recognizer.finish (last) == 0);

    std::vector<std::pair<std::int64_t, scan::Verdict>> cells;
    const float* channel[1] = { take.sound.getReadPointer (0, (int) at (6.0)) };

    fingerprinter.push (channel, 1, (int) at (2.0), at (6.0), [&] (std::int64_t subCell)
    {
        const auto judged = recognizer.push (fingerprinter, subCell, scanned);

        if (judged.verdict != scan::Verdict::none)
            cells.emplace_back (judged.cell, judged.verdict);
    });

    // As before: up to the cell whose ten end with the reading.
    REQUIRE (cells.size() == 190);
    CHECK (cells.back().first == 790);

    // The nine that were waiting for followers, in order, and only once.
    const int count = recognizer.finish (last);
    REQUIRE (count == 9);

    for (int i = 0; i < count; ++i)
    {
        CHECK (last[i].cell == 791 + i);
        CHECK (last[i].verdict == scan::Verdict::recognised);
    }

    CHECK (recognizer.finish (last) == 0);
}

TEST_CASE ("une fin de lecture qui ne colle plus n'est pas reconnue", "[recognizer]")
{
    const auto take = makeTake();
    const auto scanned = fingerprintOnly (take.sound, 0, take.sound.getNumSamples());

    // The held note, but for its last 50 ms before the reading ends: another one, quieter.
    juce::AudioBuffer<float> song;
    song.makeCopyOf (take.sound);
    const auto other = heldNote (71.0, 0.2);

    for (int i = 0; i < (int) at (0.05); ++i)
        song.setSample (0, (int) at (7.95) + i, 0.2f * other.getSample (0, i));

    const auto heard = recognise (scanned, song, { { at (7.0), at (8.0) } });
    REQUIRE (heard.cells.size() == 99);
    CHECK (heard.cells.back().first == 799);

    // The five that differ are not recognised - nor are the four before
    // them: what follows them disagrees.
    CHECK (count (heard, scan::Verdict::recognised, 791, 800) == 0);
    CHECK (count (heard, scan::Verdict::changed, 795, 800) == 5);
    CHECK (count (heard, scan::Verdict::recognised, 701, 786) == 85);
}

TEST_CASE ("finir une lecture ne demande aucune mémoire", "[recognizer]")
{
    const auto take = makeTake();
    const auto scanned = fingerprintOnly (take.sound, 0, take.sound.getNumSamples());

    scan::Fingerprinter fingerprinter;
    fingerprinter.prepare (sampleRate);
    scan::Recognizer recognizer;
    recognizer.prepare (sampleRate);
    scan::Recognizer::Judged last[scan::Recognizer::lookAheadCells];
    const float* channel[1] = { take.sound.getReadPointer (0, (int) at (6.0)) };

    {
        const AllocationGuard guard;
        fingerprinter.push (channel, 1, (int) at (1.0), at (6.0), [&] (std::int64_t subCell)
        {
            recognizer.push (fingerprinter, subCell, scanned);
        });

        CHECK (recognizer.finish (last) == 9);
        CHECK (guard.getCount() == 0);
    }
}

TEST_CASE ("un scan fait à une autre fréquence ne reconnaît rien", "[recognizer]")
{
    const auto take = makeTake();
    const auto scanned = fingerprintOnly (take.sound, 0, take.sound.getNumSamples(), 44100.0);
    REQUIRE (scanned.getPassages().size() == 1);

    const auto heard = recognise (scanned, take.sound, whole (take.sound), 48000.0);
    CHECK (heard.cells.empty());
    CHECK_FALSE (heard.shiftKnown);
}

TEST_CASE ("à 44,1 et à 96 kHz la prise est reconnue comme à 48", "[recognizer]")
{
    const auto take = makeTake();

    for (const double rate : { 44100.0, 96000.0, 192000.0 })
    {
        INFO (rate << " Hz");
        const auto scanned = fingerprintOnly (take.sound, 0, take.sound.getNumSamples(), rate);
        const auto heard = recognise (scanned, take.sound, whole (take.sound), rate);
        CHECK (heard.share() >= 0.99);
        CHECK (heard.recognised > 200);

        // Moved by 50 ms at that rate: found, in samples of that rate.
        const int samples = (int) std::lround (0.05 * rate);
        const auto late = moved (take.sound, samples);
        const auto shifted = recognise (scanned, late, whole (late), rate);
        INFO ("décalage trouvé : " << (shifted.shiftKnown ? shifted.shiftSamples : 0));
        CHECK (shifted.shiftKnown);
        CHECK (std::abs (shifted.shiftSamples - samples) <= (int) std::lround (rate / 1000.0));
    }
}

TEST_CASE ("reconnaître ne demande aucune mémoire", "[recognizer]")
{
    const auto take = makeTake();
    const auto scanned = fingerprintOnly (take.sound, 0, take.sound.getNumSamples());
    const auto late = moved (take.sound, 2400);

    scan::Fingerprinter fingerprinter;
    fingerprinter.prepare (sampleRate);
    scan::Recognizer recognizer;
    recognizer.prepare (sampleRate);
    long allocations = 0;
    int verdicts = 0;

    {
        const AllocationGuard guard;

        // The take as it was, then moved: the search for where it went runs too.
        for (const auto* song : { &take.sound, &late })
        {
            recognizer.reset();

            for (int position = 0; position + 512 <= song->getNumSamples(); position += 512)
            {
                const float* channel[1] = { song->getReadPointer (0, position) };

                fingerprinter.push (channel, 1, 512, position, [&] (std::int64_t subCell)
                {
                    verdicts += recognizer.push (fingerprinter, subCell, scanned).verdict != scan::Verdict::none ? 1 : 0;
                });
            }
        }

        allocations = guard.getCount();
    }

    CHECK (allocations == 0);
    CHECK (verdicts > 1800);
    CHECK (recognizer.isShiftKnown());
    CHECK (cellLength == scanned.getCellSamples());
}
