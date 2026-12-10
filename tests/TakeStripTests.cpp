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
#include <utility>
#include <vector>

using Catch::Approx;
using namespace testing;

// The strip of the Scan mode, in the window: what it shows of the take, what
// its buttons do, and what a click on a mark does.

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
          allAuto (require<juce::TextButton> (*editor, "stripAllAuto")),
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
    juce::TextButton& allAuto;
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

using Keys = juce::ModifierKeys;
const Keys leftClick (Keys::leftButtonModifier);
const Keys rightClick (Keys::rightButtonModifier);
const Keys ctrlClick (Keys::leftButtonModifier | Keys::ctrlModifier);
const Keys altClick (Keys::leftButtonModifier | Keys::altModifier);

/** What the mouse does in the strip, at so many pixels from the left of the
    lane, half-way up it. The strip is told as a host tells it, and answers
    at once: nothing here waits for the window's timer. */
struct Hand
{
    explicit Hand (Window& windowToUse) : window (windowToUse) {}

    juce::Point<float> placeOf (float x) const
    {
        const auto lane = window.lane.getBounds();
        return { (float) lane.getX() + x, (float) lane.getCentreY() };
    }

    void pressAt (juce::Point<float> place, Keys keys = leftClick)
    {
        held = keys;
        pressed = place;
        window.strip.mouseDown (mouseEvent (window.strip, place, held, pressed));
    }

    void press (float x, Keys keys = leftClick) { pressAt (placeOf (x), keys); }
    void dragTo (float x) { window.strip.mouseDrag (mouseEvent (window.strip, placeOf (x), held, pressed)); }

    /** The button let go is still among the modifiers, as a host has it. */
    void releaseAt (juce::Point<float> place) { window.strip.mouseUp (mouseEvent (window.strip, place, held, pressed)); }
    void release (float x) { releaseAt (placeOf (x)); }

    void click (float x, Keys keys = leftClick)
    {
        press (x, keys);
        release (x);
    }

    void clickAt (juce::Point<float> place)
    {
        pressAt (place);
        releaseAt (place);
    }

    void hover (float x) { window.strip.mouseMove (mouseEvent (window.strip, placeOf (x), Keys(), placeOf (x))); }

    Window& window;
    Keys held;
    juce::Point<float> pressed;
};

float middleOf (const TakeStrip::ShownMark& mark)
{
    return 0.5f * (mark.left + mark.right);
}

const char* nameOf (scan::Kind kind)
{
    return kind == scan::Kind::breath ? "respiration" : kind == scan::Kind::click ? "bruit de bouche" : "pop";
}

/** What the plugin's scan holds for a mark on show. */
scan::Choice choiceIn (const scan::Scan& scanned, const TakeStrip::ShownMark& shown)
{
    for (const auto& mark : scanned.getMarks())
        if (mark.kind == shown.kind && mark.start == shown.start)
            return mark.choice;

    FAIL ("le scan n'a pas cette marque");
    return scan::Choice::automatic;
}

/** The noises of the scan that carry a choice made by hand. */
std::vector<std::pair<scan::Kind, std::int64_t>> chosenIn (const scan::Scan& scanned)
{
    std::vector<std::pair<scan::Kind, std::int64_t>> chosen;

    for (const auto& mark : scanned.getMarks())
        if (mark.choice != scan::Choice::automatic)
            chosen.emplace_back (mark.kind, mark.start);

    return chosen;
}

/** Ten seconds made by hand, for the aim: a breath of 20 ms at 2 s, a
    breath from 4.0 to 4.5 s with a mouth noise in its middle, and at 6 s a
    mouth noise with a pop a tenth of a second after it. */
scan::Scan crowdedTake()
{
    auto passage = emptyTakeOf (10.0).getPassages().front();
    passage.voiceDb = -18.0f;
    passage.roomDb = -72.0f;
    passage.voiceKnown = true;

    const auto breathOf = [&passage] (double from, double seconds)
    {
        scan::Breath breath;
        breath.firstStep = (std::int32_t) std::lround (from * sampleRate / (double) passage.stepSamples);
        const auto steps = (size_t) std::lround (seconds * sampleRate / (double) passage.stepSamples);
        breath.underVoice.assign (steps, scan::packBreathDb (20.0f));
        breath.aboveRoom.assign (steps, scan::packBreathDb (30.0f));

        for (auto& weight : breath.weight)
            weight.assign (steps, 255);

        return breath;
    };

    const auto clickOf = [] (double seconds)
    {
        scan::Click click;
        click.first = (std::int32_t) at (seconds);
        click.last = click.first + 96;
        click.amount = 255;
        click.leastSensitivity = 1;
        return click;
    };

    scan::Pop pop;
    pop.start = (std::int32_t) at (6.1);
    pop.strengths.assign (40, 255);

    passage.breaths = { breathOf (2.0, 0.02), breathOf (4.0, 0.5) };
    passage.clicks = { clickOf (4.25), clickOf (6.0) };
    passage.pops = { pop };
    return scan::Scan (sampleRate, { passage });
}

/** How many pixels of the lane are of the clear colour a choice is signed
    with, in the rows above the marks, around this place. */
int clearPixelsAbove (Window& window, float x)
{
    const auto lane = window.lane.getBounds();
    const juce::Rectangle<int> area (lane.getX() + juce::roundToInt (x) - 4, lane.getY(), 9, 15);
    const auto picture = window.strip.createComponentSnapshot (area, false, 1.0f);
    const auto clear = theme::text;
    int count = 0;

    for (int y = 0; y < picture.getHeight(); ++y)
        for (int column = 0; column < picture.getWidth(); ++column)
        {
            const auto pixel = picture.getPixelAt (column, y);

            if (std::abs (pixel.getRed() - clear.getRed()) + std::abs (pixel.getGreen() - clear.getGreen())
                    + std::abs (pixel.getBlue() - clear.getBlue()) < 60)
                ++count;
        }

    return count;
}

/** The settings at which the noises of the demonstration take are left
    alone, their modules still in play. */
void leaveTheNoisesAlone (LaVoixProcessor& processor)
{
    setParam (processor, ParamIDs::popAmount, 2.0f);
    setParam (processor, ParamIDs::breathAmount, 1.0f);
    setParam (processor, ParamIDs::mouthSens, 1.0f);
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

TEST_CASE ("la bulle dit ce qui arrive et quoi faire", "[strip]")
{
    Stage stage;
    stage.scanTheTake();
    Window window (stage.processor);
    Hand hand (window);

    const auto breath = window.marks (scan::Kind::breath);
    const auto clicks = window.marks (scan::Kind::click);
    const auto pops = window.marks (scan::Kind::pop);
    REQUIRE (breath.size() == 1);
    REQUIRE (clicks.size() == 2);
    REQUIRE (pops.size() == 1);
    const float middle = middleOf (breath[0]);

    // What the settings take: a click would keep it.
    CHECK (window.strip.describeAt (middle) == utf8 ("Respiration — retirée · clic : garder"));
    CHECK (window.strip.describeAt (clicks[0].left) == utf8 ("Bruit de bouche — retiré · clic : garder"));
    CHECK (window.strip.describeAt (clicks[1].left + 2.0f) == utf8 ("Bruit de bouche — retiré · clic : garder"));
    CHECK (window.strip.describeAt (pops[0].left) == utf8 ("Pop — atténué · clic : garder"));

    // Nothing where there is nothing.
    CHECK (window.strip.describeAt (window.xOf (3.0)).isEmpty());
    CHECK (window.strip.describeAt (-50.0f).isEmpty());
    CHECK (window.strip.describeAt ((float) window.lane.getWidth() + 50.0f).isEmpty());

    // Decided by hand: said, with the way back.
    hand.click (middle);
    CHECK (window.strip.describeAt (middle) == utf8 ("Respiration — laissée (ton choix) · clic droit : automatique"));
    hand.click (middle);
    CHECK (window.strip.describeAt (middle) == utf8 ("Respiration — retirée (ton choix) · clic droit : automatique"));
    hand.click (clicks[1].left);
    CHECK (window.strip.describeAt (clicks[1].left) == utf8 ("Bruit de bouche — laissé (ton choix) · clic droit : automatique"));
    hand.click (clicks[1].left);
    CHECK (window.strip.describeAt (clicks[1].left) == utf8 ("Bruit de bouche — retiré (ton choix) · clic droit : automatique"));
    hand.click (pops[0].left);
    CHECK (window.strip.describeAt (pops[0].left) == utf8 ("Pop — laissé (ton choix) · clic droit : automatique"));
    hand.click (pops[0].left);
    CHECK (window.strip.describeAt (pops[0].left) == utf8 ("Pop — atténué (ton choix) · clic droit : automatique"));

    // What the settings leave alone: a click would take it.
    stage.processor.clearMarkChoices();
    leaveTheNoisesAlone (stage.processor);
    window.strip.refresh();
    CHECK (window.strip.describeAt (middle) == utf8 ("Respiration — laissée · clic : retirer"));
    CHECK (window.strip.describeAt (clicks[0].left) == utf8 ("Bruit de bouche — laissé · clic : retirer"));
    CHECK (window.strip.describeAt (pops[0].left) == utf8 ("Pop — laissé · clic : atténuer"));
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

    // Twice, and not in the same breath: gone.
    pump (TakeStrip::confirmGuardMs + 50);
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
    REQUIRE (window.strip.getStatusText() == utf8 ("scan fait à 44,1 kHz : Efface-le pour scanner à 48 kHz"));
    const auto longest = utf8 ("scan fait à 176,4 kHz : Efface-le pour scanner à 88,2 kHz");

    const char* const parts[] = { "scanButton", "scanStatus", "zoomOut", "stripScale", "zoomIn", "stripAllAuto", "eraseButton",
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

    for (const auto& text : { utf8 ("Un passage n'a pas pu être scanné : re-scanne-le"),
                              utf8 ("Dernier export : fait à 176,4 kHz, le scan est à 88,2 kHz — traité comme en Live") })
        CHECK (window.summary.getWidth() >= juce::GlyphArrangement::getStringWidthInt (window.summary.getFont(), text));

    for (auto* button : { &window.scanButton, &window.eraseButton, &window.allAuto })
        for (const auto& text : { utf8 ("Arrêter"), juce::String ("Scanner"), juce::String ("Effacer ?"), juce::String ("Tout auto ?") })
            CHECK (button->getWidth() >= juce::GlyphArrangement::getStringWidthInt (theme::font (12.0f, true), text) + 12);
}

//==============================================================================
// A click on a mark: the noise is kept, removed, or handed back.

TEST_CASE ("un clic sur une marque pleine la garde, un clic sur une marque estompée la retire", "[strip]")
{
    Stage stage;
    stage.scanTheTake();
    Window window (stage.processor);
    Hand hand (window);

    std::vector<float> before;

    for (const char* id : ParamIDs::all)
        before.push_back (getParam (stage.processor, id));

    const double start = window.strip.getViewStartSeconds();
    const auto kinds = { scan::Kind::breath, scan::Kind::click, scan::Kind::pop };

    for (const auto kind : kinds)
    {
        INFO (nameOf (kind));

        // The last of its kind: for the mouth, the noise that stands alone.
        const auto mark = window.marks (kind).back();
        REQUIRE (mark.full);
        REQUIRE (mark.choice == scan::Choice::automatic);
        const float x = middleOf (mark);

        hand.click (x);
        auto now = window.marks (kind).back();
        CHECK_FALSE (now.full);
        CHECK (now.choice == scan::Choice::kept);
        CHECK (now.start == mark.start);
        CHECK (choiceIn (*stage.engine().getScan(), mark) == scan::Choice::kept);

        // Faint, it is taken again - by hand, this time.
        hand.click (x);
        now = window.marks (kind).back();
        CHECK (now.full);
        CHECK (now.choice == scan::Choice::removed);
        CHECK (choiceIn (*stage.engine().getScan(), mark) == scan::Choice::removed);

        hand.click (x);
        CHECK (window.marks (kind).back().choice == scan::Choice::kept);
        CHECK (choiceIn (*stage.engine().getScan(), mark) == scan::Choice::kept);
    }

    CHECK (chosenIn (*stage.engine().getScan()).size() == 3);

    // Nothing else has moved: no setting, no switch, not the view.
    std::vector<float> after;

    for (const char* id : ParamIDs::all)
        after.push_back (getParam (stage.processor, id));

    CHECK (after == before);
    CHECK (stage.processor.isCleanerOn (Cleaner::breaths));
    CHECK (stage.processor.isCleanerOn (Cleaner::mouth));
    CHECK (stage.processor.isCleanerOn (Cleaner::antiPop));
    CHECK_FALSE (stage.engine().isArmed());
    CHECK (window.strip.getViewStartSeconds() == Approx (start));
    CHECK (window.strip.getShownMarks().size() == 4);

    // Noises the settings leave alone, their modules in play: a click takes them.
    stage.processor.clearMarkChoices();
    leaveTheNoisesAlone (stage.processor);
    window.strip.refresh();

    for (const auto kind : kinds)
    {
        INFO (nameOf (kind) << ", laissé par les réglages");

        // The first of its kind: for the mouth, the noise on the note, which
        // the lowest Sensibilité does not take.
        const auto mark = window.marks (kind).front();
        REQUIRE_FALSE (mark.full);
        REQUIRE (mark.choice == scan::Choice::automatic);

        hand.click (middleOf (mark));
        const auto now = window.marks (kind).front();
        CHECK (now.full);
        CHECK (now.choice == scan::Choice::removed);
        CHECK (choiceIn (*stage.engine().getScan(), mark) == scan::Choice::removed);
    }
}

TEST_CASE ("un clic droit la rend à l'automatique", "[strip]")
{
    Stage stage;
    stage.scanTheTake();
    Window window (stage.processor);
    Hand hand (window);

    const auto shown = [&] { return window.marks (scan::Kind::breath)[0]; };
    REQUIRE (window.marks (scan::Kind::breath).size() == 1);
    const float x = middleOf (shown());

    // Nothing to hand back: nothing changes.
    const auto untouched = stage.engine().getScan();
    hand.click (x, rightClick);
    CHECK (stage.engine().getScan() == untouched);

    // The right button, or Ctrl, or Alt with the left one.
    for (const auto gesture : { rightClick, ctrlClick, altClick })
    {
        hand.click (x);
        REQUIRE (shown().choice == scan::Choice::kept);
        REQUIRE_FALSE (shown().full);

        hand.click (x, gesture);
        CHECK (shown().choice == scan::Choice::automatic);
        CHECK (shown().full);
        CHECK_FALSE (stage.engine().getScan()->hasChoices());
    }

    // A noise removed by hand goes back the same way.
    hand.click (x);
    hand.click (x);
    REQUIRE (shown().choice == scan::Choice::removed);
    hand.click (x, rightClick);
    CHECK (shown().choice == scan::Choice::automatic);
    CHECK_FALSE (stage.engine().getScan()->hasChoices());

    // What a click does, asked for by name.
    window.strip.clickAt (x, false);
    CHECK (shown().choice == scan::Choice::kept);
    window.strip.clickAt (x, true);
    CHECK (shown().choice == scan::Choice::automatic);
}

TEST_CASE ("un clic à côté ne fait rien", "[strip]")
{
    Stage stage;
    stage.scanTheTake();
    Window window (stage.processor);
    Hand hand (window);

    const auto breath = window.marks (scan::Kind::breath);
    const auto clicks = window.marks (scan::Kind::click);
    const auto pops = window.marks (scan::Kind::pop);
    REQUIRE (breath.size() == 1);
    REQUIRE (clicks.size() == 2);
    REQUIRE (pops.size() == 1);
    const auto untouched = stage.engine().getScan();

    hand.click (window.xOf (3.0));           // in the phrase: no noise there
    hand.click (clicks[1].left - 7.0f);      // beside a line
    hand.click (clicks[1].left + 7.0f);
    hand.click (pops[0].left + 7.0f);
    hand.click (breath[0].left - 2.0f);      // just before the breath
    hand.click (breath[0].right + 2.0f);

    // Under a mark, but not in the lane.
    const auto lane = window.lane.getBounds();
    hand.clickAt ({ (float) lane.getX() + middleOf (breath[0]), (float) lane.getBottom() + 8.0f });
    hand.clickAt ({ (float) lane.getX() + middleOf (breath[0]), (float) lane.getY() - 8.0f });

    CHECK (stage.engine().getScan() == untouched);
    CHECK_FALSE (stage.engine().getScan()->hasChoices());
}

TEST_CASE ("on vise un trait à 6 px près, et un trait posé sur une plage l'emporte", "[strip]")
{
    Stage stage;
    stage.engine().setScan (crowdedTake());
    Window window (stage.processor);
    REQUIRE (window.strip.getViewSeconds() == Approx (10.0));

    const auto breaths = window.marks (scan::Kind::breath);
    const auto clicks = window.marks (scan::Kind::click);
    const auto pops = window.marks (scan::Kind::pop);
    REQUIRE (breaths.size() == 2);
    REQUIRE (clicks.size() == 2);
    REQUIRE (pops.size() == 1);

    const auto shortBreath = breaths[0], longBreath = breaths[1];
    const auto clickInBreath = clicks[0], clickAlone = clicks[1], pop = pops[0];
    const float apart = pop.left - clickAlone.left;
    INFO ("respiration courte de " << shortBreath.left << " à " << shortBreath.right << " px ; longue de " << longBreath.left
          << " à " << longBreath.right << " px, un trait à " << clickInBreath.left << " px ; deux traits à " << apart << " px l'un de l'autre");
    REQUIRE (shortBreath.right - shortBreath.left < 4.0f);
    REQUIRE (clickInBreath.left > longBreath.left + 12.0f);
    REQUIRE (clickInBreath.left < longBreath.right - 12.0f);
    REQUIRE (apart > 8.0f);
    REQUIRE (apart < 11.0f);

    using Chosen = std::vector<std::pair<scan::Kind, std::int64_t>>;

    /** What a click at this place of the lane chooses. */
    const auto chosenBy = [&] (float x)
    {
        stage.processor.clearMarkChoices();
        window.strip.refresh();
        window.strip.clickAt (x, false);
        return chosenIn (*stage.engine().getScan());
    };

    const auto only = [] (const TakeStrip::ShownMark& mark)
    {
        return Chosen { { mark.kind, mark.start } };
    };

    // A line: six pixels on either side, no more.
    CHECK (chosenBy (clickAlone.left) == only (clickAlone));
    CHECK (chosenBy (clickAlone.left - 5.5f) == only (clickAlone));
    CHECK (chosenBy (clickAlone.left - 7.0f).empty());
    CHECK (chosenBy (pop.left + 5.5f) == only (pop));
    CHECK (chosenBy (pop.left + 7.0f).empty());

    // Between two lines: the closest.
    CHECK (chosenBy (clickAlone.left + 0.4f * apart) == only (clickAlone));
    CHECK (chosenBy (clickAlone.left + 0.6f * apart) == only (pop));

    // A line on a range wins as far as it reaches; beyond, the range.
    CHECK (chosenBy (clickInBreath.left) == only (clickInBreath));
    CHECK (chosenBy (clickInBreath.left + 5.5f) == only (clickInBreath));
    CHECK (chosenBy (clickInBreath.left - 5.5f) == only (clickInBreath));
    CHECK (chosenBy (clickInBreath.left + 8.0f) == only (longBreath));
    CHECK (chosenBy (longBreath.left + 1.0f) == only (longBreath));
    CHECK (chosenBy (longBreath.right - 1.0f) == only (longBreath));
    CHECK (chosenBy (longBreath.left - 2.0f).empty()); // wide enough as it is

    // A range too narrow to aim at is 12 pixels wide for the mouse.
    const float middle = middleOf (shortBreath);
    CHECK (chosenBy (middle + 5.0f) == only (shortBreath));
    CHECK (chosenBy (middle - 5.0f) == only (shortBreath));
    CHECK (chosenBy (middle + 7.0f).empty());
    CHECK (chosenBy (middle - 7.0f).empty());

    // The tooltip speaks of the mark a click would take.
    stage.processor.clearMarkChoices();
    window.strip.refresh();
    CHECK (window.strip.describeAt (clickAlone.left - 5.5f).startsWith ("Bruit de bouche"));
    CHECK (window.strip.describeAt (clickAlone.left - 7.0f).isEmpty());
    CHECK (window.strip.describeAt (clickAlone.left + 0.6f * apart).startsWith ("Pop"));
    CHECK (window.strip.describeAt (clickInBreath.left + 5.5f).startsWith ("Bruit de bouche"));
    CHECK (window.strip.describeAt (clickInBreath.left + 8.0f).startsWith ("Respiration"));
    CHECK (window.strip.describeAt (middle + 5.0f).startsWith ("Respiration"));
    CHECK (window.strip.describeAt (middle + 7.0f).isEmpty());
}

TEST_CASE ("faire défiler la bande n'est pas cliquer", "[strip]")
{
    Stage stage;
    stage.scanTheTake();
    Window window (stage.processor);
    Hand hand (window);

    // Five seconds on show: the take no longer fits, and scrolls under the hand.
    window.press (window.zoomIn);
    REQUIRE (window.strip.getViewSeconds() == Approx (5.0));
    window.strip.scrollBy (Take::breathAt - 2.0 - window.strip.getViewStartSeconds());

    const auto breath = [&] { return window.marks (scan::Kind::breath).at (0); };
    const float x = middleOf (breath());
    const double start = window.strip.getViewStartSeconds();
    const double perPixel = 5.0 / (double) window.lane.getWidth();
    const auto untouched = stage.engine().getScan();

    // Pressed on the breath, dragged 30 pixels, let go: the take has followed
    // the hand, the breath is still under it, and nothing was chosen.
    hand.press (x);
    hand.dragTo (x - 30.0f);
    hand.release (x - 30.0f);
    CHECK (window.strip.getViewStartSeconds() == Approx (start + 30.0 * perPixel).margin (1.0e-6));
    CHECK (std::abs (middleOf (breath()) - (x - 30.0f)) <= 1.0f);
    CHECK (stage.engine().getScan() == untouched);

    // There and back, let go where it was pressed: still not a click.
    hand.press (x - 30.0f);
    hand.dragTo (x);
    hand.dragTo (x - 30.0f);
    hand.release (x - 30.0f);
    CHECK (stage.engine().getScan() == untouched);

    // The same with the right button: nothing is handed back by scrolling.
    hand.click (x - 30.0f);
    REQUIRE (breath().choice == scan::Choice::kept);
    hand.press (x - 30.0f, rightClick);
    hand.dragTo (x);
    hand.release (x);
    CHECK (breath().choice == scan::Choice::kept);

    // A hand that trembles by two pixels has clicked.
    const float held = middleOf (breath());
    hand.press (held);
    hand.dragTo (held + 2.0f);
    hand.release (held + 2.0f);
    CHECK (breath().choice == scan::Choice::removed);
}

TEST_CASE ("pendant la lecture, le clic va à la marque qui était sous la main quand le bouton s'est enfoncé", "[strip]")
{
    Stage stage;
    stage.scanTheTake();
    Window window (stage.processor);
    Hand hand (window);

    // Five seconds on show: the take no longer fits, and passes under the
    // playhead while the host plays.
    window.press (window.zoomIn);
    REQUIRE (window.strip.getViewSeconds() == Approx (5.0));

    // Played up to half a second before the mouth noise that stands alone.
    double played = Take::clickAloneAt - 0.5;
    play (stage.processor, stage.host, stage.take.sound, { 0, at (played) });
    window.strip.refresh();

    const auto playOn = [&] (double seconds)
    {
        play (stage.processor, stage.host, stage.take.sound, { at (played), at (played + seconds) });
        played += seconds;
        window.strip.refresh();
    };

    const auto noise = [&]
    {
        const auto clicks = window.marks (scan::Kind::click);
        REQUIRE (! clicks.empty());
        REQUIRE (std::abs ((double) clicks.back().start / sampleRate - Take::clickAloneAt) < 0.05);
        return clicks.back();
    };

    // The button goes down on the mark, and a tenth of a second of the song
    // goes by before it is let go: the mark is no longer under the hand.
    const auto aimedAt = noise();
    const float x = aimedAt.left;
    hand.press (x);
    playOn (0.1);
    const float travelled = x - noise().left;
    REQUIRE (travelled > 6.0f);
    REQUIRE (window.strip.describeAt (x).isEmpty());
    hand.release (x);

    CHECK (choiceIn (*stage.engine().getScan(), aimedAt) == (aimedAt.full ? scan::Choice::kept : scan::Choice::removed));
    CHECK (chosenIn (*stage.engine().getScan()).size() == 1);

    // And a button that went down beside every mark chooses nothing, even
    // if a mark has come under the hand by the time it is let go.
    const auto before = stage.engine().getScan();
    const float ahead = noise().left - travelled;
    REQUIRE (window.strip.describeAt (ahead).isEmpty());
    hand.press (ahead);
    playOn (0.1);
    REQUIRE (std::abs (noise().left - ahead) <= 2.0f);
    hand.release (ahead);

    CHECK (stage.engine().getScan() == before);
}

TEST_CASE ("le module éteint, un clic ne fait rien et la bulle le dit", "[strip]")
{
    Stage stage;
    stage.scanTheTake();
    Window window (stage.processor);
    Hand hand (window);

    const auto clicks = window.marks (scan::Kind::click);
    const auto pops = window.marks (scan::Kind::pop);
    REQUIRE (window.marks (scan::Kind::breath).size() == 1);
    REQUIRE (clicks.size() == 2);
    REQUIRE (pops.size() == 1);
    const float x = middleOf (window.marks (scan::Kind::breath)[0]);

    const auto cursor = [&] (float place)
    {
        hand.hover (place);
        return window.strip.getMouseCursor();
    };

    const juce::MouseCursor plain (juce::MouseCursor::NormalCursor), pointing (juce::MouseCursor::PointingHandCursor);

    // In play: the hand says the mark can be clicked.
    CHECK (cursor (x) == pointing);
    CHECK (cursor (clicks[1].left) == pointing);
    CHECK (cursor (window.xOf (3.0)) == plain);

    // A choice made while the module was on.
    hand.click (x);
    REQUIRE (window.marks (scan::Kind::breath)[0].choice == scan::Choice::kept);
    const auto chosen = stage.engine().getScan();

    // Switched off: no click of any kind does anything, and the tooltip says why.
    stage.processor.setCleanerOn (Cleaner::breaths, false);
    window.strip.refresh();
    CHECK (window.strip.describeAt (x) == utf8 ("Respiration — laissée (module éteint)"));
    hand.click (x);
    hand.click (x, rightClick);
    window.strip.clickAt (x, false);
    window.strip.clickAt (x, true);
    CHECK (stage.engine().getScan() == chosen);
    CHECK (cursor (x) == plain);
    CHECK (cursor (clicks[1].left) == pointing); // the other modules are as they were

    // Back on: the choice is as it was left.
    stage.processor.setCleanerOn (Cleaner::breaths, true);
    window.strip.refresh();
    CHECK (window.marks (scan::Kind::breath)[0].choice == scan::Choice::kept);
    CHECK (window.strip.describeAt (x) == utf8 ("Respiration — laissée (ton choix) · clic droit : automatique"));
    CHECK (cursor (x) == pointing);

    // A module's own setting at nothing: the same, and the tooltip says which.
    setParam (stage.processor, ParamIDs::breathAmount, 0.0f);
    setParam (stage.processor, ParamIDs::mouthSens, 0.0f);
    setParam (stage.processor, ParamIDs::popAmount, 0.0f);
    window.strip.refresh();
    CHECK (window.strip.describeAt (x) == utf8 ("Respiration — laissée (Quantité à 0)"));
    CHECK (window.strip.describeAt (clicks[1].left) == utf8 ("Bruit de bouche — laissé (Sensibilité à 0)"));
    CHECK (window.strip.describeAt (pops[0].left) == utf8 ("Pop — laissé (Quantité à 0)"));
    hand.click (x);
    hand.click (clicks[1].left);
    hand.click (pops[0].left);
    hand.click (pops[0].left, rightClick);
    CHECK (stage.engine().getScan() == chosen);
    CHECK (cursor (clicks[1].left) == plain);
    CHECK (cursor (pops[0].left) == plain);

    // Switched off, whatever its setting: it is the switch that is named.
    stage.processor.setCleanerOn (Cleaner::mouth, false);
    stage.processor.setCleanerOn (Cleaner::antiPop, false);
    window.strip.refresh();
    CHECK (window.strip.describeAt (clicks[1].left) == utf8 ("Bruit de bouche — laissé (module éteint)"));
    CHECK (window.strip.describeAt (pops[0].left) == utf8 ("Pop — laissé (module éteint)"));
}

TEST_CASE ("une marque décidée à la main porte son signe", "[strip]")
{
    Stage stage;
    stage.scanTheTake();
    Window window (stage.processor);
    Hand hand (window);

    for (const auto kind : { scan::Kind::breath, scan::Kind::click, scan::Kind::pop })
    {
        INFO (nameOf (kind));
        const float x = middleOf (window.marks (kind).back());
        CHECK (clearPixelsAbove (window, x) == 0);

        // Kept: the mark fades, its sign does not.
        hand.click (x);
        REQUIRE (window.marks (kind).back().choice == scan::Choice::kept);
        CHECK (clearPixelsAbove (window, x) >= 8);

        hand.click (x);
        REQUIRE (window.marks (kind).back().choice == scan::Choice::removed);
        CHECK (clearPixelsAbove (window, x) >= 8);

        // Handed back: no sign.
        hand.click (x, rightClick);
        CHECK (clearPixelsAbove (window, x) == 0);
    }
}

//==============================================================================
// Tout auto, and the questions asked before something is forgotten.

namespace
{
/** A click on a button, done at once: no time passes. */
void tap (juce::Button& button)
{
    juce::Component& target = button;
    const auto centre = target.getLocalBounds().toFloat().getCentre();
    target.mouseDown (mouseEvent (target, centre, leftClick, centre));
    target.mouseUp (mouseEvent (target, centre, leftClick, centre));
}
} // namespace

TEST_CASE ("Tout auto : inactif sans choix, demande confirmation, rend tout à l'automatique", "[strip]")
{
    Stage stage;
    stage.scanTheTake();
    Window window (stage.processor);
    Hand hand (window);
    CHECK (window.allAuto.getButtonText() == "Tout auto");
    CHECK_FALSE (window.allAuto.isEnabled()); // nothing was chosen

    const auto breath = window.marks (scan::Kind::breath).at (0);
    const auto pop = window.marks (scan::Kind::pop).at (0);
    const auto numChosen = [&] { return chosenIn (*stage.engine().getScan()).size(); };

    const auto chooseTwo = [&]
    {
        hand.click (middleOf (breath));
        hand.click (pop.left);
        REQUIRE (numChosen() == 2);
    };

    chooseTwo();
    CHECK (window.allAuto.isEnabled());

    // Once: a question, and the choices are still there.
    window.press (window.allAuto);
    CHECK (window.allAuto.getButtonText() == "Tout auto ?");
    CHECK (numChosen() == 2);

    // Twice, and not in the same breath: every noise is the settings' again.
    pump (TakeStrip::confirmGuardMs + 50);
    window.press (window.allAuto);
    CHECK_FALSE (stage.engine().getScan()->hasChoices());
    CHECK_FALSE (stage.engine().getScan()->isEmpty());
    CHECK (window.allAuto.getButtonText() == "Tout auto");
    CHECK_FALSE (window.allAuto.isEnabled());
    REQUIRE (window.strip.getShownMarks().size() == 4);

    for (const auto& mark : window.strip.getShownMarks())
    {
        CHECK (mark.full);
        CHECK (mark.choice == scan::Choice::automatic);
    }

    // Left unanswered, the question goes away and nothing is forgotten.
    chooseTwo();
    const auto asked = juce::Time::getMillisecondCounter();
    window.press (window.allAuto);
    REQUIRE (window.allAuto.getButtonText() == "Tout auto ?");
    REQUIRE (pumpUntil ([&] { return window.allAuto.getButtonText() == "Tout auto"; }));
    CHECK (juce::Time::getMillisecondCounter() - asked >= (juce::uint32) TakeStrip::eraseConfirmMs - 50);
    CHECK (numChosen() == 2);
    CHECK (window.allAuto.isEnabled());

    // One question at a time.
    window.press (window.allAuto);
    REQUIRE (window.allAuto.getButtonText() == "Tout auto ?");
    window.press (window.eraseButton);
    CHECK (window.eraseButton.getButtonText() == "Effacer ?");
    CHECK (window.allAuto.getButtonText() == "Tout auto");
    window.press (window.allAuto);
    CHECK (window.allAuto.getButtonText() == "Tout auto ?");
    CHECK (window.eraseButton.getButtonText() == "Effacer");
    CHECK (numChosen() == 2);
    CHECK_FALSE (stage.engine().getScan()->isEmpty());

    // The question falls with the last choice.
    hand.click (middleOf (breath), rightClick);
    hand.click (pop.left, rightClick);
    REQUIRE (numChosen() == 0);
    CHECK (window.allAuto.getButtonText() == "Tout auto");
    CHECK_FALSE (window.allAuto.isEnabled());
}

TEST_CASE ("un double-clic n'efface ni ne remet rien", "[strip]")
{
    CHECK (TakeStrip::confirmGuardMs == 400);

    Stage stage;
    stage.scanTheTake();
    Window window (stage.processor);
    Hand hand (window);
    hand.click (middleOf (window.marks (scan::Kind::breath).at (0)));
    REQUIRE (stage.engine().getScan()->hasChoices());

    // Tout auto. The second click of a double-click, 100 ms after the first: nothing.
    tap (window.allAuto);
    CHECK (window.allAuto.getButtonText() == "Tout auto ?");
    pump (100);
    tap (window.allAuto);
    CHECK (window.allAuto.getButtonText() == "Tout auto ?");
    CHECK (stage.engine().getScan()->hasChoices());

    // Half a second after the first: an answer.
    pump (400);
    tap (window.allAuto);
    CHECK (window.allAuto.getButtonText() == "Tout auto");
    CHECK_FALSE (stage.engine().getScan()->hasChoices());
    CHECK_FALSE (stage.engine().getScan()->isEmpty());

    // Effacer, the same.
    tap (window.eraseButton);
    CHECK (window.eraseButton.getButtonText() == "Effacer ?");
    pump (100);
    tap (window.eraseButton);
    CHECK (window.eraseButton.getButtonText() == "Effacer ?");
    CHECK_FALSE (stage.engine().getScan()->isEmpty());

    pump (400);
    tap (window.eraseButton);
    CHECK (window.eraseButton.getButtonText() == "Effacer");
    CHECK (stage.engine().getScan()->isEmpty());
}

//==============================================================================
// What the strip says in words.

namespace
{
/** An export: the host renders this stretch of the song faster than it plays. */
void render (Stage& stage, const juce::AudioBuffer<float>& song, Play stretch)
{
    stage.processor.setNonRealtime (true);
    play (stage.processor, stage.host, song, stretch);
    stage.processor.setNonRealtime (false);
    idle (stage.processor, stage.host, 0.1);
}

juce::Colour colourOf (const juce::Label& label)
{
    return label.findColour (juce::Label::textColourId);
}
} // namespace

TEST_CASE ("la ligne du bas dit, dans l'ordre : la prise modifiée ici ; un passage perdu ; le dernier export", "[strip]")
{
    const auto modified = utf8 ("Prise modifiée ici : re-scanne ce passage");
    const auto lost = utf8 ("Un passage n'a pas pu être scanné : re-scanne-le");

    SECTION ("la prise modifiée passe avant le dernier export")
    {
        Stage stage;
        stage.scanTheTake();
        Window window (stage.processor);
        const auto exported = utf8 ("Dernier export : prise reconnue à 100 %");

        render (stage, stage.take.sound, whole (stage.take.sound));
        window.strip.refresh();
        REQUIRE (window.strip.getSummaryText() == exported);
        CHECK (colourOf (window.summary) == theme::textDim);

        // Something else where the take was scanned.
        const auto other = otherSong();
        play (stage.processor, stage.host, other, { 0, at (4.0) });
        stage.engine().tick();
        idle (stage.processor, stage.host, 0.1);
        window.strip.refresh();
        CHECK (window.strip.getSummaryText() == modified);
        CHECK (window.summary.getText() == modified);
        CHECK (colourOf (window.summary) == theme::warning);

        // Further along the take, where nothing changed: the last export is what there is to say.
        window.press (window.zoomIn);
        window.press (window.zoomIn);
        REQUIRE (window.strip.getViewSeconds() == Approx (2.5));
        window.strip.scrollBy (6.5 - window.strip.getViewStartSeconds());
        CHECK (window.strip.getSummaryText() == exported);
        CHECK (colourOf (window.summary) == theme::textDim);

        // And back over the passage.
        window.strip.scrollBy (1.0 - window.strip.getViewStartSeconds());
        CHECK (window.strip.getSummaryText() == modified);
    }

    SECTION ("un passage perdu passe avant le dernier export, après la prise modifiée, et s'oublie au scan suivant")
    {
        Stage stage;
        stage.scanTheTake();
        Window window (stage.processor);
        CHECK (window.strip.getSummaryText().isEmpty());

        // Further on, a long reading that nobody empties the queue of: it
        // overflows, and the passage is given up.
        auto longSong = quiet (170.0);

        for (int i = 2; i < 17; ++i)
            mixIn (longSong, stage.take.sound, 10.0 * i, sampleRate);

        window.press (window.scanButton);
        REQUIRE (stage.engine().isArmed());
        play (stage.processor, stage.host, longSong, { at (20.0), at (170.0) });
        idle (stage.processor, stage.host, 0.3);
        REQUIRE (stage.engine().waitForDigestion (30000));
        stage.engine().tick();
        REQUIRE (stage.engine().hasDroppedPassage());
        REQUIRE (stage.engine().getScan()->getPassages().size() == 1); // the take scanned first is all there is

        window.strip.refresh();
        CHECK (window.strip.getSummaryText() == lost);
        CHECK (window.summary.getText() == lost);
        CHECK (colourOf (window.summary) == theme::warning);

        // An export after that: the lost passage is still what matters.
        render (stage, stage.take.sound, whole (stage.take.sound));
        REQUIRE (stage.engine().getExportSummary().known);
        window.strip.refresh();
        CHECK (window.strip.getSummaryText() == lost);

        // Something else where the take was scanned, on show: that comes first.
        const auto other = otherSong();
        play (stage.processor, stage.host, other, { 0, at (4.0) });
        stage.engine().tick();
        idle (stage.processor, stage.host, 0.1);
        window.strip.refresh();
        CHECK (window.strip.getSummaryText() == modified);

        // Away from it, the lost passage again.
        window.press (window.zoomIn);
        window.press (window.zoomIn);
        REQUIRE (window.strip.getViewSeconds() == Approx (2.5));
        window.strip.scrollBy (6.5 - window.strip.getViewStartSeconds());
        CHECK (window.strip.getSummaryText() == lost);

        // The next scan: the lost passage is forgotten, and the export is what is said.
        window.press (window.scanButton);
        REQUIRE (stage.engine().isArmed());
        CHECK (window.strip.getSummaryText() == utf8 ("Dernier export : prise reconnue à 100 %"));
        CHECK (colourOf (window.summary) == theme::textDim);
        window.press (window.scanButton);
        CHECK_FALSE (stage.engine().isArmed());
        CHECK (window.strip.getSummaryText() == utf8 ("Dernier export : prise reconnue à 100 %"));
    }
}

TEST_CASE ("le témoin d'un scan fait à une autre fréquence dit laquelle et quoi faire", "[strip]")
{
    Stage stage;
    stage.engine().setScan (emptyTakeOf (30.0, 44100.0));
    Window window (stage.processor);

    const auto told = utf8 ("scan fait à 44,1 kHz : Efface-le pour scanner à 48 kHz");
    CHECK (window.strip.getStatusText() == told);
    CHECK (window.status.getText() == told);

    // Scanner would do nothing, and shows it; Effacer is the way out.
    CHECK_FALSE (window.scanButton.isEnabled());
    CHECK (window.eraseButton.isEnabled());
    window.press (window.scanButton);
    CHECK_FALSE (stage.engine().isArmed());

    window.press (window.eraseButton);
    pump (TakeStrip::confirmGuardMs + 50);
    window.press (window.eraseButton);
    CHECK (window.strip.getStatusText() == "aucun scan");
    CHECK (window.scanButton.isEnabled());

    // The other way round: scanned at 48 kHz, in a project now at 44.1 kHz.
    stage.scanTheTake();
    REQUIRE (prepare (stage.processor, 2, 2, 44100.0, 512));
    window.strip.refresh();
    CHECK (window.strip.getStatusText() == utf8 ("scan fait à 48 kHz : Efface-le pour scanner à 44,1 kHz"));
    CHECK_FALSE (window.scanButton.isEnabled());

    // Back at the scan's rate, all is as it was.
    REQUIRE (prepare (stage.processor, 2, 2, sampleRate, 512));
    window.strip.refresh();
    CHECK (window.strip.getStatusText() == utf8 ("à l'arrêt"));
    CHECK (window.scanButton.isEnabled());
}

TEST_CASE ("un rendu à une autre fréquence le dit", "[strip]")
{
    Stage stage;
    stage.scanTheTake();
    Window window (stage.processor);

    // The host renders at 44.1 kHz a project scanned at 48.
    REQUIRE (prepare (stage.processor, 2, 2, 44100.0, 512));
    render (stage, stage.take.sound, whole (stage.take.sound));
    window.strip.refresh();

    const auto told = utf8 ("Dernier export : fait à 44,1 kHz, le scan est à 48 kHz — traité comme en Live");
    CHECK (window.strip.getSummaryText() == told);
    CHECK (window.summary.getText() == told);
    CHECK (colourOf (window.summary) == theme::warning);
}
