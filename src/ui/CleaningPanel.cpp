#include "CleaningPanel.h"

#include "params/ParamIDs.h"

#include <cmath>

namespace
{
constexpr int padding = 14;
constexpr int titleHeight = 40;
constexpr int rowHeight = 26;
constexpr int rowGap = 4;
constexpr int switchWidth = 46;
constexpr int signWidth = 40;
constexpr int listenHeight = 26;
constexpr int maxKnobWidth = 100;

const char* const title = "NETTOYAGE";
const char* const listenLabel = "Écoute";
const char* const sensitivityLabel = "Sensibilité";

// Component IDs of the settings the host does not see.
const char* const localOnIDs[] = { nullptr, "popOn", "breathOn", "mouthOn" };
const char* const localListenIDs[] = { nullptr, "popListen", "breathListen", "mouthListen" };
} // namespace

//==============================================================================
/** One line: the cleaner's name, a sign of what it is removing, its switch. */
class CleaningPanel::Row final : public juce::Component
{
public:
    Row (LaVoixProcessor& ownerToUse, Cleaner cleanerToShow)
        : owner (ownerToUse),
          cleaner (cleanerToShow),
          name (theme::utf8 (cleaningModules()[(size_t) cleanerToShow].name))
    {
        setComponentID ("cleaner-" + juce::String ((int) cleaner));
        setTitle (name);

        // The de-esser's switch is a parameter; the three others are kept
        // with the project without being one.
        if (cleaner == Cleaner::deEsser)
            power = std::make_unique<SwitchControl> (owner.getState(), ParamIDs::deessOn, theme::cleaning,
                                                     SwitchControl::LabelPlacement::none);
        else
            power = std::make_unique<LocalSwitch> (localOnIDs[(size_t) cleaner], name, theme::cleaning,
                                                   LocalSwitch::LabelPlacement::none,
                                                   [this] { return owner.isCleanerOn (cleaner); },
                                                   [this] (bool wanted) { owner.setCleanerOn (cleaner, wanted); });

        addAndMakeVisible (*power);
    }

    std::function<void()> onSelect;

    float getShownDb() const noexcept
    {
        return cleaner == Cleaner::mouth ? (dotSecondsLeft > 0.0f ? CleaningPanel::fullScaleDb : 0.0f) : shownDb;
    }

    void showReduction (float reductionDb, float secondsElapsed)
    {
        const float asked = std::isfinite (reductionDb) ? reductionDb : 0.0f;
        const float elapsed = std::isfinite (secondsElapsed) ? juce::jmax (0.0f, secondsElapsed) : 0.0f;
        const float before = getShownDb();

        if (cleaner == Cleaner::mouth)
            dotSecondsLeft = asked > 0.0f ? CleaningPanel::dotSeconds : juce::jmax (0.0f, dotSecondsLeft - elapsed);
        else
            shownDb = juce::jlimit (0.0f, CleaningPanel::fullScaleDb,
                                    juce::jmax (asked, shownDb - CleaningPanel::fallDbPerSecond * elapsed));

        if (! juce::exactlyEqual (before, getShownDb()))
            repaint (getSignArea());
    }

    void refresh (bool selectedNow)
    {
        if (auto* local = dynamic_cast<LocalSwitch*> (power.get()))
            local->refresh();

        const bool onNow = owner.isCleanerOn (cleaner);
        const bool listeningNow = owner.isCleanerListening (cleaner);

        if (onNow != on || listeningNow != listening || selectedNow != selected)
        {
            on = onNow;
            listening = listeningNow;
            selected = selectedNow;
            repaint();
        }
    }

    void resized() override
    {
        power->setBounds (getLocalBounds().removeFromRight (switchWidth).reduced (4, 0));
    }

    void paint (juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat();
        const bool marked = selected || listening;

        // A line that is listening says so, chosen or not: what comes out
        // of the plugin is then only what this cleaner removes.
        g.setColour (selected ? theme::border : theme::inset);
        g.fillRoundedRectangle (bounds, 6.0f);
        g.setColour (listening ? theme::warning : selected ? theme::cleaning : theme::border);
        g.drawRoundedRectangle (bounds.reduced (marked ? 0.75f : 0.5f), 6.0f, marked ? 1.5f : 1.0f);

        g.setColour (on ? theme::text : theme::textDim);
        g.setFont (theme::font (13.0f, selected));
        g.drawText (name, getLocalBounds().withTrimmedLeft (10).withRight (getSignArea().getX() - 6),
                    juce::Justification::centredLeft, false);

        const auto sign = getSignArea().toFloat();

        if (cleaner == Cleaner::mouth)
        {
            // A dot that blinks each time a click is erased.
            const auto dot = sign.withSizeKeepingCentre (8.0f, 8.0f);

            if (dotSecondsLeft > 0.0f)
            {
                g.setColour (theme::cleaning);
                g.fillEllipse (dot);
            }
            else
            {
                g.setColour (theme::background);
                g.fillEllipse (dot);
                g.setColour (theme::border.brighter (0.2f));
                g.drawEllipse (dot.reduced (0.5f), 1.0f);
            }

            return;
        }

        // A bar that grows from the right: the further left, the more is removed.
        const auto well = sign.withSizeKeepingCentre (sign.getWidth(), 8.0f);
        g.setColour (theme::background);
        g.fillRoundedRectangle (well, 3.0f);
        g.setColour (theme::border.brighter (0.2f));
        g.drawRoundedRectangle (well.reduced (0.5f), 3.0f, 1.0f);

        if (shownDb > 0.0f)
        {
            const auto inside = well.reduced (2.0f);
            const float width = juce::jmax (2.0f, inside.getWidth() * shownDb / CleaningPanel::fullScaleDb);

            g.setColour (theme::cleaning);
            g.fillRoundedRectangle (inside.withLeft (inside.getRight() - width), 1.5f);
        }
    }

    void mouseUp (const juce::MouseEvent& event) override
    {
        if (getLocalBounds().toFloat().contains (event.position) && onSelect != nullptr)
            onSelect();
    }

private:
    juce::Rectangle<int> getSignArea() const
    {
        return getLocalBounds().withTrimmedRight (switchWidth + 4).removeFromRight (signWidth);
    }

    LaVoixProcessor& owner;
    const Cleaner cleaner;
    const juce::String name;
    std::unique_ptr<juce::Component> power;
    float shownDb = 0.0f;
    float dotSecondsLeft = 0.0f;
    bool on = true, listening = false, selected = false;
};

//==============================================================================
CleaningPanel::CleaningPanel (LaVoixProcessor& ownerToUse)
    : owner (ownerToUse),
      deEsserAmount (ownerToUse.getState(), ParamIDs::deessAmount, theme::cleaning),
      deEsserSoftness (ownerToUse.getState(), ParamIDs::deessSoft, theme::cleaning),
      popAmount (ownerToUse.getState(), ParamIDs::popAmount, theme::cleaning),
      breathAmount (ownerToUse.getState(), ParamIDs::breathAmount, theme::cleaning),
      mouthSensitivity (ownerToUse.getState(), ParamIDs::mouthSens, theme::cleaning),
      breathSensitivity ("breathSens", theme::utf8 (sensitivityLabel), LaVoixProcessor::defaultBreathSensitivity,
                         theme::cleaning,
                         [this] { return owner.getBreathSensitivity(); },
                         [this] (float percent) { owner.setBreathSensitivity (percent); }),
      deEsserListen (ownerToUse.getState(), ParamIDs::deessListen, theme::cleaning, SwitchControl::LabelPlacement::right),
      popListen (localListenIDs[(size_t) Cleaner::antiPop], theme::utf8 (listenLabel), theme::cleaning,
                 LocalSwitch::LabelPlacement::right,
                 [this] { return owner.isCleanerListening (Cleaner::antiPop); },
                 [this] (bool wanted) { owner.setCleanerListening (Cleaner::antiPop, wanted); }),
      breathListen (localListenIDs[(size_t) Cleaner::breaths], theme::utf8 (listenLabel), theme::cleaning,
                    LocalSwitch::LabelPlacement::right,
                    [this] { return owner.isCleanerListening (Cleaner::breaths); },
                    [this] (bool wanted) { owner.setCleanerListening (Cleaner::breaths, wanted); }),
      mouthListen (localListenIDs[(size_t) Cleaner::mouth], theme::utf8 (listenLabel), theme::cleaning,
                   LocalSwitch::LabelPlacement::right,
                   [this] { return owner.isCleanerListening (Cleaner::mouth); },
                   [this] (bool wanted) { owner.setCleanerListening (Cleaner::mouth, wanted); })
{
    setComponentID ("cleaningPanel");
    setTitle (theme::utf8 ("Nettoyage"));

    for (int line = 0; line < numLines; ++line)
    {
        auto* row = rows.add (new Row (owner, (Cleaner) line));
        row->onSelect = [this, line]
        {
            owner.setSelectedCleaner (line);
            refresh();
        };
        addAndMakeVisible (row);
    }

    // One Écoute at a time in the column: the de-esser's, switched on here,
    // switches the three others off as they do each other. Automated by the
    // host, it stays what it was before the column existed.
    deEsserListen.onUserChange = [this]
    {
        if (owner.isCleanerListening (Cleaner::deEsser))
            owner.setCleanerListening (Cleaner::deEsser, true);

        refresh();
    };

    settings[(size_t) Cleaner::deEsser] = { &deEsserAmount, &deEsserSoftness, &deEsserListen };
    settings[(size_t) Cleaner::antiPop] = { &popAmount, &popListen };
    settings[(size_t) Cleaner::breaths] = { &breathAmount, &breathSensitivity, &breathListen };
    settings[(size_t) Cleaner::mouth] = { &mouthSensitivity, &mouthListen };

    for (const auto& line : settings)
        for (auto* setting : line)
            addChildComponent (setting);

    refresh();
}

CleaningPanel::~CleaningPanel() = default;

void CleaningPanel::tick (float secondsElapsed)
{
    auto& path = owner.getSignalPath();

    showReduction (Cleaner::deEsser, path.readDeEsserReductionDb(), secondsElapsed);
    showReduction (Cleaner::antiPop, path.readPopReductionDb(), secondsElapsed);
    showReduction (Cleaner::breaths, path.readBreathReductionDb(), secondsElapsed);
    showReduction (Cleaner::mouth, path.readMouthClick() ? fullScaleDb : 0.0f, secondsElapsed);
}

float CleaningPanel::getShownReductionDb (Cleaner cleaner) const noexcept
{
    return rows[(int) cleaner]->getShownDb();
}

void CleaningPanel::showReduction (Cleaner cleaner, float reductionDb, float secondsElapsed)
{
    rows[(int) cleaner]->showReduction (reductionDb, secondsElapsed);
}

void CleaningPanel::paint (juce::Graphics& g)
{
    theme::drawPanel (g, getLocalBounds().toFloat());
    theme::drawTitle (g, getLocalBounds().removeFromTop (titleHeight).reduced (padding, 0),
                      theme::utf8 (title), theme::cleaning);
}

void CleaningPanel::resized()
{
    auto bounds = getLocalBounds().reduced (padding, 0).withTrimmedBottom (padding);
    bounds.removeFromTop (titleHeight);

    for (auto* row : rows)
    {
        row->setBounds (bounds.removeFromTop (rowHeight));
        bounds.removeFromTop (rowGap);
    }

    bounds.removeFromTop (10 - rowGap);
    settingsArea = bounds;
    layoutSettings();
}

void CleaningPanel::layoutSettings()
{
    if (shownLine < 0 || settingsArea.isEmpty())
        return;

    // The knobs side by side, the Écoute switch under them.
    const auto& line = settings[(size_t) shownLine];
    auto area = settingsArea;

    line.back()->setBounds (area.removeFromBottom (listenHeight));
    area.removeFromBottom (6);

    const int knobs = (int) line.size() - 1;
    const int width = juce::jmin (maxKnobWidth, area.getWidth() / knobs);
    auto row = area.withSizeKeepingCentre (width * knobs, area.getHeight());

    for (int i = 0; i < knobs; ++i)
        line[(size_t) i]->setBounds (row.removeFromLeft (width).reduced (6, 0));
}

void CleaningPanel::refresh()
{
    const int line = owner.getSelectedCleaner();

    if (line != shownLine)
    {
        for (int other = 0; other < numLines; ++other)
            for (auto* setting : settings[(size_t) other])
                setting->setVisible (other == line);

        shownLine = line;
        layoutSettings();
    }

    for (int i = 0; i < rows.size(); ++i)
        rows[i]->refresh (i == line);

    breathSensitivity.refresh();
    popListen.refresh();
    breathListen.refresh();
    mouthListen.refresh();

    // The settings of a cleaner that is switched off stay visible but faint.
    const float alpha = owner.isCleanerOn ((Cleaner) line) ? 1.0f : theme::offAlpha;

    for (auto* setting : settings[(size_t) line])
        setting->setAlpha (alpha);
}
