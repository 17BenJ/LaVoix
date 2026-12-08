#include "EffectsRack.h"

#include "PluginProcessor.h"

namespace
{
constexpr int padding = 14;
constexpr int titleHeight = 40;
constexpr int tileHeight = 34;
constexpr int tileGap = 8;
constexpr int tilesPerRow = 5;
constexpr int maxControlWidth = 128;
const char* const title = "EFFETS CRÉATIFS";
const char* const soonText = "bientôt";
constexpr int soonWidth = 52;
} // namespace

//==============================================================================
class EffectsRack::Tile final : public juce::Component
{
public:
    Tile (juce::AudioProcessorValueTreeState& state, const ModuleDef& module)
        : name (theme::utf8 (module.name)),
          ready (module.ready),
          onValue (*state.getRawParameterValue (module.onParam)),
          power (state, module.onParam, theme::effects, SwitchControl::LabelPlacement::none)
    {
        setComponentID (juce::String ("tile-") + module.onParam);
        setTitle (name);

        if (ready)
        {
            addAndMakeVisible (power);
            return;
        }

        // Not built yet: no switch to click, and a word that says so.
        soon.setComponentID (juce::String ("soon-") + module.onParam);
        soon.setText (theme::utf8 (soonText), juce::dontSendNotification);
        soon.setFont (theme::valueFont());
        soon.setColour (juce::Label::textColourId, theme::textDim);
        soon.setJustificationType (juce::Justification::centredRight);
        soon.setBorderSize ({});
        soon.setInterceptsMouseClicks (false, false);
        addAndMakeVisible (soon);
        setDescription (theme::utf8 (soonText));
    }

    std::function<void()> onSelect;

    /** Whether the effect is heard: built, and switched on. */
    bool isOn() const { return ready && onValue.load() > 0.5f; }

    void refresh (bool selectedNow)
    {
        const int onNow = isOn() ? 1 : 0;

        if (onNow != shownOn || selectedNow != selected)
        {
            shownOn = onNow;
            selected = selectedNow;
            repaint();
        }
    }

    void resized() override
    {
        power.setBounds (getLocalBounds().removeFromRight (46).reduced (4, 0));
        soon.setBounds (getLocalBounds().withTrimmedRight (10).removeFromRight (soonWidth));
    }

    void paint (juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat();

        g.setColour (selected ? theme::border : theme::inset);
        g.fillRoundedRectangle (bounds, 6.0f);
        g.setColour (selected ? theme::effects : theme::border);
        g.drawRoundedRectangle (bounds.reduced (selected ? 0.75f : 0.5f), 6.0f, selected ? 1.5f : 1.0f);

        g.setColour (isOn() ? theme::text : theme::textDim.withMultipliedAlpha (ready ? 1.0f : 0.7f));
        g.setFont (theme::font (13.0f, selected));
        g.drawText (name, getLocalBounds().withTrimmedLeft (12).withTrimmedRight (ready ? 48 : soonWidth + 12),
                    juce::Justification::centredLeft, false);
    }

    void mouseUp (const juce::MouseEvent& event) override
    {
        if (getLocalBounds().toFloat().contains (event.position) && onSelect != nullptr)
            onSelect();
    }

private:
    const juce::String name;
    const bool ready;
    std::atomic<float>& onValue;
    SwitchControl power;
    juce::Label soon;
    bool selected = false;
    int shownOn = -1;
};

//==============================================================================
EffectsRack::EffectsRack (LaVoixProcessor& ownerToUse)
    : owner (ownerToUse)
{
    int index = 0;

    for (const auto& module : effectModules())
    {
        auto* tile = tiles.add (new Tile (owner.getState(), module));
        tile->onSelect = [this, index]
        {
            owner.setSelectedEffect (index);
            refresh();
        };
        addAndMakeVisible (tile);
        ++index;
    }

    refresh();
}

EffectsRack::~EffectsRack() = default;

void EffectsRack::paint (juce::Graphics& g)
{
    theme::drawPanel (g, getLocalBounds().toFloat());
    theme::drawTitle (g, getLocalBounds().removeFromTop (titleHeight).reduced (padding, 0),
                      theme::utf8 (title), theme::effects);
}

void EffectsRack::resized()
{
    auto bounds = getLocalBounds().reduced (padding, 0).withTrimmedBottom (padding);
    bounds.removeFromTop (titleHeight);

    const int tileWidth = (bounds.getWidth() - tileGap * (tilesPerRow - 1)) / tilesPerRow;

    for (int i = 0; i < tiles.size(); ++i)
    {
        const int column = i % tilesPerRow;
        const int row = i / tilesPerRow;
        tiles[i]->setBounds (bounds.getX() + column * (tileWidth + tileGap),
                             bounds.getY() + row * (tileHeight + tileGap),
                             tileWidth, tileHeight);
    }

    const int rows = (tiles.size() + tilesPerRow - 1) / tilesPerRow;
    bounds.removeFromTop (rows * tileHeight + (rows - 1) * tileGap + 10);
    detailArea = bounds;
    layoutDetail();
}

void EffectsRack::layoutDetail()
{
    if (detail.empty())
        return;

    const int width = juce::jmin (maxControlWidth, detailArea.getWidth() / (int) detail.size());
    auto area = detailArea;

    for (auto& control : detail)
        control->setBounds (area.removeFromLeft (width).reduced (6, 0));
}

void EffectsRack::showEffect (int index)
{
    detail.clear();

    for (const char* paramID : effectModules()[(size_t) index].controls)
    {
        detail.push_back (makeControl (owner.getState(), paramID, theme::effects));
        addAndMakeVisible (*detail.back());
    }

    shownEffect = index;
    shownDetailState = -1;
    layoutDetail();
}

void EffectsRack::refresh()
{
    const int selected = owner.getSelectedEffect();

    if (selected != shownEffect)
        showEffect (selected);

    for (int i = 0; i < tiles.size(); ++i)
        tiles[i]->refresh (i == selected);

    // The settings of an effect that is switched off, or not built yet,
    // stay visible but faint.
    const int stateNow = tiles[selected]->isOn() ? 1 : 0;

    if (stateNow != shownDetailState)
    {
        shownDetailState = stateNow;

        for (auto& control : detail)
            control->setAlpha (stateNow == 1 ? 1.0f : theme::offAlpha);
    }
}
