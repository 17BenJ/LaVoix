#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestHelpers.h"
#include "params/ParamIDs.h"
#include "scan/Engine.h"
#include "scan/Scan.h"
#include "support/FakeHost.h"
#include "support/ScanBench.h"
#include "support/Take.h"
#include "support/WindowBench.h"
#include "ui/TakeStrip.h"
#include "ui/Theme.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

using Catch::Approx;
using namespace testing;

// The strip of the Scan mode, in the window: what it shows of the take, and
// what its four buttons do.

namespace
{
using Mode = LaVoixProcessor::Mode;
using Cleaner = LaVoixProcessor::Cleaner;

constexpr double sampleRate = 48000.0;

juce::String utf8 (const char* text)
{
    return juce::String::fromUTF8 (text);
}

std::int64_t at (double seconds)
{
    return (std::int64_t) std::llround (seconds * sampleRate);
}

Play whole (const juce::AudioBuffer<float>& song)
{
    return { 0, song.getNumSamples() };
}

/** The plugin in Scan mode, in a host that says where it is. */
struct Stage
{
    Stage()
    {
        REQUIRE (prepare (processor, 2, 2, sampleRate, 512));
        processor.setPlayHead (&host);
        processor.setMode (Mode::scan);
    }

    scan::Engine& engine() { return processor.getScanEngine(); }

    /** The demonstration take, scanned from the start of the song. */
    void scanTheTake()
    {
        REQUIRE (scanWithPlugin (processor, host, take.sound, whole (take.sound)));
        REQUIRE_FALSE (engine().getScan()->isEmpty());
    }

    Take take = makeTake();
    FakeHost host;
    LaVoixProcessor processor;
};

/** A window open on the strip. */
struct Window
{
    explicit Window (LaVoixProcessor& processor)
        : editor (openEditor (processor)),
          strip (require<TakeStrip> (*editor, "takeStrip")),
          lane (require<juce::Component> (*editor, "takeLane")),
          scanButton (require<juce::TextButton> (*editor, "scanButton")),
          eraseButton (require<juce::TextButton> (*editor, "eraseButton")),
          zoomOut (require<juce::TextButton> (*editor, "zoomOut")),
          zoomIn (require<juce::TextButton> (*editor, "zoomIn")),
          status (require<juce::Label> (*editor, "scanStatus")),
          summary (require<juce::Label> (*editor, "scanSummary"))
    {
    }

    /** Where this instant of the song is drawn, in the lane. */
    float xOf (double seconds) const
    {
        return (float) ((seconds - strip.getViewStartSeconds()) / strip.getViewSeconds() * (double) lane.getWidth());
    }

    std::vector<TakeStrip::ShownMark> marks (scan::Kind kind) const
    {
        std::vector<TakeStrip::ShownMark> found;

        for (const auto& mark : strip.getShownMarks())
            if (mark.kind == kind)
                found.push_back (mark);

        return found;
    }

    void press (juce::Button& button)
    {
        click (button, button.getLocalBounds().toFloat().getCentre());
    }

    std::unique_ptr<juce::AudioProcessorEditor> editor;
    TakeStrip& strip;
    juce::Component& lane;
    juce::TextButton& scanButton;
    juce::TextButton& eraseButton;
    juce::TextButton& zoomOut;
    juce::TextButton& zoomIn;
    juce::Label& status;
    juce::Label& summary;
};

juce::Rectangle<int> boxIn (juce::Component& root, juce::Component& part)
{
    return root.getLocalArea (&part, part.getLocalBounds());
}

/** A scan of so many seconds from the start of the song, with nothing in it. */
scan::Scan emptyTakeOf (double seconds, double rate = sampleRate)
{
    scan::Passage passage;
    passage.firstCell = 0;
    passage.cells.assign ((size_t) std::llround (seconds * 100.0), scan::Cell { 120, 90 });
    passage.stepSamples = 96;
    passage.popInterval = 48;
    return scan::Scan (rate, { passage });
}

/** Three other notes where the take sings. */
juce::AudioBuffer<float> otherSong()
{
    auto other = quiet (9.5);
    addRoom (other, -80.0f, 5);
    mixIn (other, heldNote (64.0, 2.5), 0.4, sampleRate);
    mixIn (other, heldNote (55.0, 2.5), 3.2, sampleRate);
    mixIn (other, heldNote (67.0, 2.5), 6.0, sampleRate);
    return other;
}
} // namespace

//==============================================================================
TEST_CASE ("en Live la bande est cachée et la fenêtre garde ses proportions ; en Scan elle apparaît et la fenêtre grandit d'autant",
           "[strip]")
{
    LaVoixProcessor processor;
    auto editor = openEditor (processor);
    auto& strip = require<TakeStrip> (*editor, "takeStrip");
    auto& header = require<juce::Component> (*editor, "header");
    auto& cleaning = require<juce::Component> (*editor, "cleaningPanel");

    CHECK (editor->getWidth() == 960);
    CHECK (editor->getHeight() == 600);
    CHECK_FALSE (visibleWithin (*editor, strip));
    const auto cleaningInLive = boxIn (*editor, cleaning);

    processor.setMode (Mode::scan);
    pump();
    CHECK (editor->getWidth() == 960);
    CHECK (editor->getHeight() == theme::scanHeight);
    CHECK (theme::scanHeight == 720);
    CHECK (theme::stripHeight == 120);
    CHECK (visibleWithin (*editor, strip));

    // Between the top strip and the columns, which are as they were, lower.
    const auto stripBox = boxIn (*editor, strip);
    CHECK (stripBox.getY() >= boxIn (*editor, header).getBottom());
    CHECK (stripBox.getBottom() <= boxIn (*editor, cleaning).getY());
    CHECK (stripBox.getWidth() > 900);
    CHECK (stripBox.getHeight() > 90);
    CHECK (boxIn (*editor, cleaning) == cleaningInLive.translated (0, theme::stripHeight));

    processor.setMode (Mode::live);
    pump();
    CHECK (editor->getWidth() == 960);
    CHECK (editor->getHeight() == 600);
    CHECK_FALSE (visibleWithin (*editor, strip));
    CHECK (boxIn (*editor, cleaning) == cleaningInLive);
}

TEST_CASE ("la largeur choisie est gardée d'un mode à l'autre", "[strip]")
{
    LaVoixProcessor processor;

    {
        auto editor = openEditor (processor);
        editor->setSize (1200, 750);
        pump();
        CHECK (editor->getWidth() == 1200);
        CHECK (editor->getHeight() == 750);

        processor.setMode (Mode::scan);
        pump();
        CHECK (editor->getWidth() == 1200);
        CHECK (editor->getHeight() == 900);
        CHECK (processor.getEditorWidth() == 1200);

        processor.setMode (Mode::live);
        pump();
        CHECK (editor->getWidth() == 1200);
        CHECK (editor->getHeight() == 750);
        CHECK (processor.getEditorWidth() == 1200);
    }

    // A window opened on a plugin already in Scan has the size of the Scan mode at once.
    processor.setMode (Mode::scan);
    auto editor = openEditor (processor);
    CHECK (editor->getWidth() == 1200);
    CHECK (editor->getHeight() == 900);
    CHECK (visibleWithin (*editor, require<TakeStrip> (*editor, "takeStrip")));

    // And it is resized as it always was, with the proportions of its mode.
    editor->setSize (720, 540);
    pump();
    CHECK (editor->getWidth() == 720);
    CHECK (editor->getHeight() == 540);
    editor->setSize (1440, 1080);
    pump();
    CHECK (editor->getWidth() == 1440);
    CHECK (editor->getHeight() == 1080);
}

TEST_CASE ("sans scan, la bande dit quoi faire", "[strip]")
{
    Stage stage;
    Window window (stage.processor);

    CHECK (window.strip.getHintText() == utf8 ("Appuie sur Scanner, puis lance la lecture"));
    CHECK (window.strip.getStatusText() == "aucun scan");
    CHECK (window.status.getText() == "aucun scan");
    CHECK (window.strip.getSummaryText().isEmpty());
    CHECK (window.strip.getShownMarks().empty());
    CHECK (window.scanButton.getButtonText() == "Scanner");
    CHECK (window.eraseButton.getButtonText() == "Effacer");
    CHECK_FALSE (window.eraseButton.isEnabled()); // nothing to erase
}

TEST_CASE ("Scanner arme, et le dit", "[strip]")
{
    Stage stage;
    Window window (stage.processor);

    window.press (window.scanButton);
    CHECK (stage.engine().isArmed());
    CHECK (window.scanButton.getButtonText() == utf8 ("Arrêter"));
    CHECK (window.strip.getStatusText() == utf8 ("en attente de la lecture…"));
    CHECK (window.status.getText() == utf8 ("en attente de la lecture…"));

    // Pressed again: no longer armed.
    window.press (window.scanButton);
    CHECK_FALSE (stage.engine().isArmed());
    CHECK (window.scanButton.getButtonText() == "Scanner");
    CHECK (window.strip.getStatusText() == "aucun scan");
}

TEST_CASE ("pendant la lecture : scan en cours ; ensuite : la prise est là", "[strip]")
{
    Stage stage;
    Window window (stage.processor);
    window.press (window.scanButton);

    play (stage.processor, stage.host, stage.take.sound, { 0, at (4.0) });
    window.strip.refresh();
    CHECK (window.strip.getStatusText() == "scan en cours");
    CHECK (window.scanButton.getButtonText() == utf8 ("Arrêter"));
    CHECK (window.strip.getHintText().isEmpty()); // something is being scanned

    play (stage.processor, stage.host, stage.take.sound, { at (4.0), stage.take.sound.getNumSamples() });
    idle (stage.processor, stage.host, 0.3);
    REQUIRE (stage.engine().waitForDigestion (20000));
    window.strip.refresh();

    CHECK (window.strip.getHintText().isEmpty());
    CHECK (window.strip.getStatusText() == utf8 ("à l'arrêt"));
    CHECK (window.scanButton.getButtonText() == "Scanner");
    CHECK (window.eraseButton.isEnabled());
    CHECK_FALSE (window.strip.getShownMarks().empty());
}

TEST_CASE ("chaque bruit a sa marque, à sa place", "[strip]")
{
    Stage stage;
    stage.scanTheTake();
    Window window (stage.processor);

    // Closer, then wider until the whole take is on show.
    window.press (window.zoomIn);
    CHECK (window.strip.getViewSeconds() == Approx (5.0));

    for (int presses = 0; presses < 12; ++presses)
        window.press (window.zoomOut);

    REQUIRE (window.strip.getViewSeconds() == Approx (10.0));
    CHECK (window.strip.getViewStartSeconds() <= 0.0);
    CHECK (window.strip.getViewStartSeconds() + 10.0 >= 9.5);

    const auto breaths = window.marks (scan::Kind::breath);
    REQUIRE (breaths.size() == 1);
    INFO ("respiration de " << breaths[0].left << " à " << breaths[0].right << " px, attendue de "
          << window.xOf (Take::breathAt) << " à " << window.xOf (Take::breathAt + Take::breathLength));
    CHECK (std::abs (breaths[0].left - window.xOf (Take::breathAt)) <= 6.0f);
    CHECK (std::abs (breaths[0].right - window.xOf (Take::breathAt + Take::breathLength)) <= 6.0f);
    CHECK (breaths[0].full);

    const auto clicks = window.marks (scan::Kind::click);
    REQUIRE (clicks.size() == 2);
    CHECK (std::abs (clicks[0].left - window.xOf (Take::clickOnNoteAt)) <= 2.0f);
    CHECK (std::abs (clicks[1].left - window.xOf (Take::clickAloneAt)) <= 2.0f);
    CHECK (clicks[0].full);
    CHECK (clicks[1].full);

    const auto pops = window.marks (scan::Kind::pop);
    REQUIRE (pops.size() == 1);
    INFO ("pop à " << pops[0].left << " px, attendu à " << window.xOf (Take::popAt));
    CHECK (std::abs (pops[0].left - window.xOf (Take::popAt)) <= 2.0f);
    CHECK (pops[0].full);

    // Every mark lies in the lane.
    for (const auto& mark : window.strip.getShownMarks())
    {
        CHECK (mark.left >= 0.0f);
        CHECK (mark.right <= (float) window.lane.getWidth());
        CHECK (mark.left <= mark.right);
    }

    // A project reopened shows the take as it was left.
    juce::MemoryBlock project;
    stage.processor.getStateInformation (project);
    LaVoixProcessor reopened;
    REQUIRE (prepare (reopened, 2, 2, sampleRate, 512));
    reopened.setStateInformation (project.getData(), (int) project.getSize());
    Window again (reopened);
    CHECK (again.strip.getShownMarks().size() == 4);
    CHECK (again.strip.getHintText().isEmpty());
}

TEST_CASE ("la bande dessine le contour de la prise : haut où ça chante, plat dans les silences", "[strip]")
{
    Stage stage;
    Window window (stage.processor);

    // Nothing scanned, nothing to draw.
    window.strip.refresh();
    CHECK (window.strip.getContourAt (window.xOf (3.0)) == Approx (0.0f));

    stage.scanTheTake();
    window.strip.refresh();
    REQUIRE (window.strip.getViewSeconds() == Approx (10.0));

    const double inThePhrase = 3.0, inTheNote = Take::noteAt + 0.2, inTheBreath = Take::breathAt + 0.2, inAPause = 6.5;
    const float sung = window.strip.getContourAt (window.xOf (inThePhrase));
    const float held = window.strip.getContourAt (window.xOf (inTheNote));
    const float breathed = window.strip.getContourAt (window.xOf (inTheBreath));
    const float silent = window.strip.getContourAt (window.xOf (inAPause));

    CHECK (sung > 0.5f);
    CHECK (sung <= 1.0f);
    CHECK (held > 0.5f);
    CHECK (silent < 0.1f);
    CHECK (breathed > silent);
    CHECK (breathed < sung);

    // Beyond the lane and beyond the scan there is nothing.
    CHECK (window.strip.getContourAt (-5.0f) == Approx (0.0f));
    CHECK (window.strip.getContourAt ((float) window.lane.getWidth() + 5.0f) == Approx (0.0f));

    // It is on the picture: where the take sings, the lane is not what it is in a pause.
    const auto drawnRowsBetween = [&window] (double one, double other)
    {
        const auto picture = window.strip.createComponentSnapshot (window.lane.getBounds(), false, 1.0f);
        const int first = juce::roundToInt (window.xOf (one)), second = juce::roundToInt (window.xOf (other));
        int rows = 0;

        for (int y = 0; y < picture.getHeight(); ++y)
            rows += picture.getPixelAt (first, y) != picture.getPixelAt (second, y) ? 1 : 0;

        return rows;
    };

    CHECK (drawnRowsBetween (inThePhrase, inAPause) >= 12);

    // Closer: the contour is the take's, wherever the view puts it.
    window.press (window.zoomIn);
    REQUIRE (window.strip.getViewSeconds() == Approx (5.0));
    window.strip.scrollBy (inThePhrase - 1.0 - window.strip.getViewStartSeconds());
    REQUIRE (window.strip.getViewStartSeconds() == Approx (inThePhrase - 1.0));
    CHECK (window.strip.getContourAt (window.xOf (inThePhrase)) == Approx (sung).margin (0.1));
    CHECK (window.strip.getContourAt (window.xOf (inAPause)) < 0.1f);

    // Effacer: nothing left.
    stage.engine().erase();
    window.strip.refresh();
    CHECK (window.strip.getContourAt (window.xOf (inThePhrase)) == Approx (0.0f));
}

TEST_CASE ("les marques suivent les réglages", "[strip]")
{
    Stage stage;
    stage.scanTheTake();
    Window window (stage.processor);

    const auto fullOnes = [&] (scan::Kind kind)
    {
        window.strip.refresh();
        int count = 0;

        for (const auto& mark : window.marks (kind))
            count += mark.full ? 1 : 0;

        return count;
    };

    REQUIRE (fullOnes (scan::Kind::breath) == 1);
    REQUIRE (fullOnes (scan::Kind::click) == 2);
    REQUIRE (fullOnes (scan::Kind::pop) == 1);

    // Respirations switched off: its range fades, and only it.
    stage.processor.setCleanerOn (Cleaner::breaths, false);
    CHECK (fullOnes (scan::Kind::breath) == 0);
    CHECK (window.marks (scan::Kind::breath).size() == 1);
    CHECK (fullOnes (scan::Kind::click) == 2);
    CHECK (fullOnes (scan::Kind::pop) == 1);
    stage.processor.setCleanerOn (Cleaner::breaths, true);
    CHECK (fullOnes (scan::Kind::breath) == 1);

    // The mouth's Sensibilité at nothing.
    setParam (stage.processor, ParamIDs::mouthSens, 0.0f);
    CHECK (fullOnes (scan::Kind::click) == 0);
    CHECK (window.marks (scan::Kind::click).size() == 2);
    CHECK (fullOnes (scan::Kind::breath) == 1);

    // The anti-pop's Quantité at nothing.
    setParam (stage.processor, ParamIDs::popAmount, 0.0f);
    CHECK (fullOnes (scan::Kind::pop) == 0);
    CHECK (window.marks (scan::Kind::pop).size() == 1);

    // Its switch, too.
    setParam (stage.processor, ParamIDs::popAmount, 100.0f);
    CHECK (fullOnes (scan::Kind::pop) == 1);
    stage.processor.setCleanerOn (Cleaner::antiPop, false);
    CHECK (fullOnes (scan::Kind::pop) == 0);
}

TEST_CASE ("la bulle dit ce que c'est et ce qui lui arrive", "[strip]")
{
    Stage stage;
    stage.scanTheTake();
    Window window (stage.processor);

    const auto breath = window.marks (scan::Kind::breath);
    const auto clicks = window.marks (scan::Kind::click);
    const auto pops = window.marks (scan::Kind::pop);
    REQUIRE (breath.size() == 1);
    REQUIRE (clicks.size() == 2);
    REQUIRE (pops.size() == 1);
    const float middle = 0.5f * (breath[0].left + breath[0].right);

    CHECK (window.strip.describeAt (middle) == utf8 ("Respiration — retirée"));
    CHECK (window.strip.describeAt (clicks[0].left) == utf8 ("Bruit de bouche — retiré"));
    CHECK (window.strip.describeAt (clicks[1].left + 2.0f) == utf8 ("Bruit de bouche — retiré"));
    CHECK (window.strip.describeAt (pops[0].left) == utf8 ("Pop — atténué"));

    // Nothing where there is nothing.
    CHECK (window.strip.describeAt (window.xOf (3.0)).isEmpty());
    CHECK (window.strip.describeAt (-50.0f).isEmpty());
    CHECK (window.strip.describeAt ((float) window.lane.getWidth() + 50.0f).isEmpty());

    stage.processor.setCleanerOn (Cleaner::breaths, false);
    stage.processor.setCleanerOn (Cleaner::mouth, false);
    stage.processor.setCleanerOn (Cleaner::antiPop, false);
    window.strip.refresh();
    CHECK (window.strip.describeAt (middle) == utf8 ("Respiration — laissée"));
    CHECK (window.strip.describeAt (clicks[0].left) == utf8 ("Bruit de bouche — laissé"));
    CHECK (window.strip.describeAt (pops[0].left) == utf8 ("Pop — laissé"));
}

TEST_CASE ("Effacer demande confirmation", "[strip]")
{
    Stage stage;
    stage.scanTheTake();
    Window window (stage.processor);
    REQUIRE (window.eraseButton.isEnabled());
    CHECK (window.eraseButton.getButtonText() == "Effacer");

    // Once: a question, and the take is still there.
    window.press (window.eraseButton);
    CHECK (window.eraseButton.getButtonText() == "Effacer ?");
    CHECK_FALSE (stage.engine().getScan()->isEmpty());
    CHECK_FALSE (window.strip.getShownMarks().empty());

    // Twice: gone.
    window.press (window.eraseButton);
    CHECK (stage.engine().getScan()->isEmpty());
    CHECK (window.eraseButton.getButtonText() == "Effacer");
    CHECK (window.strip.getShownMarks().empty());
    CHECK (window.strip.getHintText() == utf8 ("Appuie sur Scanner, puis lance la lecture"));
    CHECK (window.strip.getStatusText() == "aucun scan");

    // Left unanswered, the question goes away and nothing is erased.
    stage.scanTheTake();
    window.strip.refresh();
    const auto asked = juce::Time::getMillisecondCounter();
    window.press (window.eraseButton);
    REQUIRE (window.eraseButton.getButtonText() == "Effacer ?");
    REQUIRE (pumpUntil ([&] { return window.eraseButton.getButtonText() == "Effacer"; }));
    CHECK (juce::Time::getMillisecondCounter() - asked >= (juce::uint32) TakeStrip::eraseConfirmMs - 50);
    CHECK (TakeStrip::eraseConfirmMs == 3000);
    CHECK_FALSE (stage.engine().getScan()->isEmpty());

    // And the next click asks again.
    window.press (window.eraseButton);
    CHECK (window.eraseButton.getButtonText() == "Effacer ?");
    CHECK_FALSE (stage.engine().getScan()->isEmpty());
}

TEST_CASE ("+ resserre, − élargit jusqu'à voir toute la prise, et l'échelle est gardée", "[strip]")
{
    Stage stage;
    stage.scanTheTake();
    Window window (stage.processor);
    auto& scale = require<juce::Label> (*window.editor, "stripScale");

    CHECK (window.strip.getViewSeconds() == Approx (10.0));
    CHECK (scale.getText() == "10 s");

    const auto after = [&] (juce::Button& button)
    {
        window.press (button);
        return window.strip.getViewSeconds();
    };

    CHECK (after (window.zoomIn) == Approx (5.0));
    CHECK (scale.getText() == "5 s");
    CHECK (after (window.zoomIn) == Approx (2.5));
    CHECK (scale.getText() == "2,5 s");
    CHECK (stage.processor.getStripSeconds() == Approx (2.5));
    CHECK (after (window.zoomIn) == Approx (2.5));
    CHECK (after (window.zoomOut) == Approx (5.0));
    CHECK (after (window.zoomOut) == Approx (10.0));
    CHECK (after (window.zoomOut) == Approx (10.0)); // the take lasts 9.5 s: all of it is on show

    // A take of 30 s.
    stage.engine().setScan (emptyTakeOf (30.0));
    window.strip.refresh();
    CHECK (after (window.zoomOut) == Approx (20.0));
    CHECK (after (window.zoomOut) == Approx (40.0));
    CHECK (after (window.zoomOut) == Approx (40.0));
    CHECK (scale.getText() == "40 s");
    CHECK (stage.processor.getStripSeconds() == Approx (40.0));

    // The scale is the project's: a window opened again has it.
    Window again (stage.processor);
    CHECK (again.strip.getViewSeconds() == Approx (40.0));

    // A take of twenty minutes: minutes are written as minutes.
    stage.engine().setScan (emptyTakeOf (1200.0));
    window.strip.refresh();

    for (int presses = 0; presses < 12; ++presses)
        window.press (window.zoomOut);

    CHECK (window.strip.getViewSeconds() == Approx (1280.0));
    CHECK (scale.getText() == "21 min 20 s");
}

TEST_CASE ("pendant la lecture la bande suit, à l'arrêt elle défile", "[strip]")
{
    Stage stage;
    stage.scanTheTake();
    Window window (stage.processor);
    window.press (window.zoomIn);
    window.press (window.zoomIn);
    REQUIRE (window.strip.getViewSeconds() == Approx (2.5));
    const float middle = 0.5f * (float) window.lane.getWidth();

    // Playing: the playhead stays in the middle.
    play (stage.processor, stage.host, stage.take.sound, { 0, at (4.0) });
    window.strip.refresh();
    CHECK (std::abs (window.strip.getPlayheadX() - middle) <= 2.0f);
    CHECK (std::abs (window.strip.getViewStartSeconds() - (4.0 - 1.25)) <= 0.03);

    // Stopped: the strip is the user's to move.
    idle (stage.processor, stage.host, 0.1);
    window.strip.refresh();
    const double before = window.strip.getViewStartSeconds();
    window.strip.scrollBy (2.0);
    CHECK (std::abs (window.strip.getViewStartSeconds() - (before + 2.0)) <= 1.0e-6);
    window.strip.refresh();
    CHECK (std::abs (window.strip.getViewStartSeconds() - (before + 2.0)) <= 1.0e-6);
    CHECK (window.strip.getPlayheadX() < 0.0f); // the playhead is out of sight

    // Never out of reach of the take.
    window.strip.scrollBy (1000.0);
    CHECK (window.strip.getViewStartSeconds() < 9.5);
    window.strip.scrollBy (-5000.0);
    CHECK (window.strip.getViewStartSeconds() + window.strip.getViewSeconds() > 0.0);

    // The next playback takes the strip back.
    play (stage.processor, stage.host, stage.take.sound, { at (4.0), at (6.0) });
    window.strip.refresh();
    CHECK (std::abs (window.strip.getPlayheadX() - middle) <= 2.0f);
    CHECK (std::abs (window.strip.getViewStartSeconds() - (6.0 - 1.25)) <= 0.03);
}

TEST_CASE ("quand toute la prise tient dans la bande, c'est la tête de lecture qui avance", "[strip]")
{
    Stage stage;
    stage.scanTheTake();
    Window window (stage.processor);
    REQUIRE (window.strip.getViewSeconds() == Approx (10.0));
    const double start = window.strip.getViewStartSeconds();

    play (stage.processor, stage.host, stage.take.sound, { 0, at (3.0) });
    window.strip.refresh();
    CHECK (std::abs (window.strip.getViewStartSeconds() - start) <= 1.0e-6);
    CHECK (std::abs (window.strip.getPlayheadX() - window.xOf (3.0)) <= 2.0f);

    play (stage.processor, stage.host, stage.take.sound, { at (3.0), at (7.0) });
    window.strip.refresh();
    CHECK (std::abs (window.strip.getViewStartSeconds() - start) <= 1.0e-6);
    CHECK (std::abs (window.strip.getPlayheadX() - window.xOf (7.0)) <= 2.0f);

    // Far from the take, the strip goes where the playback is.
    auto longSong = quiet (62.0);
    play (stage.processor, stage.host, longSong, { at (60.0), at (61.0) });
    window.strip.refresh();
    CHECK (std::abs (window.strip.getPlayheadX() - 0.5f * (float) window.lane.getWidth()) <= 2.0f);
}

TEST_CASE ("le témoin dit si la prise est reconnue", "[strip]")
{
    Stage stage;
    stage.scanTheTake();
    Window window (stage.processor);
    CHECK (window.strip.getStatusText() == utf8 ("à l'arrêt"));

    play (stage.processor, stage.host, stage.take.sound, { 0, at (4.0) });
    stage.engine().tick();
    window.strip.refresh();
    CHECK (window.strip.getStatusText() == "reconnue");
    CHECK (window.status.getText() == "reconnue");
    CHECK (window.strip.getSummaryText().isEmpty());

    // Something else where the take was scanned.
    const auto other = otherSong();
    play (stage.processor, stage.host, other, { 0, at (4.0) });
    stage.engine().tick();
    window.strip.refresh();
    CHECK (window.strip.getStatusText() == utf8 ("prise modifiée"));
    CHECK (window.strip.getSummaryText() == utf8 ("Prise modifiée ici : re-scanne ce passage"));
    CHECK (window.summary.getText() == utf8 ("Prise modifiée ici : re-scanne ce passage"));

    // Beyond the scan.
    auto longSong = quiet (22.0);
    play (stage.processor, stage.host, longSong, { at (20.0), at (21.0) });
    stage.engine().tick();
    window.strip.refresh();
    CHECK (window.strip.getStatusText() == "hors scan");

    // The take 50 ms late.
    const auto late = moved (stage.take.sound, (int) at (0.05));
    play (stage.processor, stage.host, late, whole (late));
    stage.engine().tick();
    window.strip.refresh();
    CHECK (window.strip.getStatusText() == utf8 ("prise décalée de 50 ms (plus tard)"));
}

TEST_CASE ("le bilan d'export s'affiche sous la prise", "[strip]")
{
    Stage stage;
    stage.scanTheTake();
    Window window (stage.processor);
    CHECK (window.strip.getSummaryText().isEmpty());

    stage.processor.setNonRealtime (true);
    play (stage.processor, stage.host, stage.take.sound, whole (stage.take.sound));
    stage.processor.setNonRealtime (false);
    idle (stage.processor, stage.host, 0.1);
    window.strip.refresh();
    CHECK (window.strip.getSummaryText() == utf8 ("Dernier export : prise reconnue à 100 %"));
    CHECK (window.summary.getText() == utf8 ("Dernier export : prise reconnue à 100 %"));

    // The take moved by 50 ms and exported: the strip says no, and by how much.
    const auto late = moved (stage.take.sound, (int) at (0.05));
    stage.processor.setNonRealtime (true);
    play (stage.processor, stage.host, late, whole (late));
    stage.processor.setNonRealtime (false);
    idle (stage.processor, stage.host, 0.1);
    window.strip.refresh();
    const auto told = window.strip.getSummaryText();
    INFO (told);
    CHECK (told.startsWith (utf8 ("Dernier export : prise reconnue à ")));
    CHECK (told.contains (utf8 ("modifiée : ")));
    CHECK (told.endsWith (utf8 ("— décalée de 50 ms")));
    CHECK_FALSE (told.contains (utf8 ("reconnue à 100 %")));
}

TEST_CASE ("rien ne se chevauche dans la bande", "[strip]")
{
    Stage stage;

    // The longest text the status can show: a scan made at another rate.
    stage.engine().setScan (emptyTakeOf (30.0, 44100.0));
    Window window (stage.processor);
    const auto longest = utf8 ("scan fait à une autre fréquence : re-scanne");
    REQUIRE (window.strip.getStatusText() == longest);

    const char* const parts[] = { "scanButton", "scanStatus", "zoomOut", "stripScale", "zoomIn", "eraseButton",
                                  "takeLane", "scanSummary" };

    for (const int width : { 720, 960, 1440 })
    {
        window.editor->setSize (width, width * theme::scanHeight / theme::designWidth);
        pump();
        INFO ("fenêtre de " << width << " px");
        std::vector<juce::Rectangle<int>> boxes;

        for (const char* id : parts)
        {
            auto& part = require<juce::Component> (*window.editor, id);
            INFO ("élément " << id);
            CHECK (visibleWithin (*window.editor, part));
            REQUIRE (window.strip.isParentOf (&part));

            const auto box = window.strip.getLocalArea (&part, part.getLocalBounds());
            CHECK_FALSE (box.isEmpty());
            CHECK (window.strip.getLocalBounds().reduced (4).contains (box));
            boxes.push_back (box);
        }

        for (size_t a = 0; a < boxes.size(); ++a)
            for (size_t b = a + 1; b < boxes.size(); ++b)
            {
                INFO (parts[a] << " et " << parts[b]);
                CHECK_FALSE (boxes[a].intersects (boxes[b]));
            }
    }

    // Every text is written in full.
    CHECK (window.status.getWidth() >= juce::GlyphArrangement::getStringWidthInt (window.status.getFont(), longest));

    const auto longestSummary = utf8 ("Dernier export : prise reconnue à 100 % (modifiée : 100 %, hors scan : 100 %) — décalée de 500 ms");
    CHECK (window.summary.getWidth() >= juce::GlyphArrangement::getStringWidthInt (window.summary.getFont(), longestSummary));

    for (auto* button : { &window.scanButton, &window.eraseButton })
        for (const auto& text : { utf8 ("Arrêter"), juce::String ("Scanner"), juce::String ("Effacer ?") })
            CHECK (button->getWidth() >= juce::GlyphArrangement::getStringWidthInt (theme::font (12.0f, true), text) + 12);
}

TEST_CASE ("un clic sur une marque ne change rien", "[strip]")
{
    Stage stage;
    stage.scanTheTake();
    Window window (stage.processor);

    const auto breath = window.marks (scan::Kind::breath);
    REQUIRE (breath.size() == 1);

    std::vector<float> before;

    for (const char* id : ParamIDs::all)
        before.push_back (getParam (stage.processor, id));

    const auto scanned = stage.engine().getScan();
    const double start = window.strip.getViewStartSeconds();

    // In the middle of the breath, where the lane is.
    const auto laneBox = window.strip.getLocalArea (&window.lane, window.lane.getLocalBounds());
    click (window.strip, { (float) laneBox.getX() + 0.5f * (breath[0].left + breath[0].right), (float) laneBox.getCentreY() });

    std::vector<float> after;

    for (const char* id : ParamIDs::all)
        after.push_back (getParam (stage.processor, id));

    CHECK (after == before);
    CHECK (stage.engine().getScan() == scanned);
    CHECK (stage.processor.isCleanerOn (Cleaner::breaths));
    CHECK_FALSE (stage.engine().isArmed());
    CHECK (window.strip.getViewStartSeconds() == Approx (start));
    CHECK (window.marks (scan::Kind::breath).size() == 1);
    CHECK (window.marks (scan::Kind::breath)[0].full);
}
