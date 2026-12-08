#include "PresetMenu.h"

#include "PluginProcessor.h"
#include "presets/Presets.h"

namespace
{
const char* const caption = "PRESET";
const char* const modifiedMark = " (modifié)";
constexpr int captionWidth = 50;
constexpr int textInset = 8;
constexpr int arrowRoom = 30; // as in the lists of choices
} // namespace

PresetMenu::PresetMenu (LaVoixProcessor& ownerToUse)
    : owner (ownerToUse)
{
    setComponentID ("presetMenu");
    setTitle ("Preset");
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    refresh();
}

void PresetMenu::refresh()
{
    const auto& all = presets::all();
    const int index = juce::jlimit (0, (int) all.size() - 1, owner.getPresetIndex());

    auto text = theme::utf8 (all[(size_t) index].name);

    if (owner.isPresetModified())
        text += theme::utf8 (modifiedMark);

    if (text != shownText)
    {
        shownText = text;
        setDescription (text);
        repaint();
    }
}

juce::PopupMenu PresetMenu::buildList() const
{
    juce::PopupMenu list;
    int id = 1;

    for (const auto& preset : presets::all())
    {
        list.addItem (id, theme::utf8 (preset.name), true, id - 1 == owner.getPresetIndex());
        ++id;
    }

    return list;
}

juce::StringArray PresetMenu::getItemTexts() const
{
    juce::StringArray texts;
    const auto list = buildList();

    for (juce::PopupMenu::MenuItemIterator line (list); line.next();)
        texts.add (line.getItem().text);

    return texts;
}

int PresetMenu::getTickedItem() const
{
    const auto list = buildList();

    for (juce::PopupMenu::MenuItemIterator line (list); line.next();)
        if (line.getItem().isTicked)
            return line.getItem().itemID - 1;

    return -1;
}

void PresetMenu::choose (int index)
{
    owner.applyPreset (index);
    refresh();
}

juce::Rectangle<int> PresetMenu::getBoxBounds() const
{
    return getLocalBounds().withTrimmedLeft (captionWidth);
}

juce::Rectangle<int> PresetMenu::getTextBounds() const
{
    return getBoxBounds().withTrimmedLeft (textInset).withTrimmedRight (arrowRoom);
}

void PresetMenu::paint (juce::Graphics& g)
{
    g.setColour (theme::textDim);
    g.setFont (theme::valueFont().withExtraKerningFactor (0.12f));
    g.drawText (caption, getLocalBounds().removeFromLeft (captionWidth), juce::Justification::centredLeft, false);

    // Drawn as the lists of choices are.
    const auto box = getBoxBounds().toFloat();
    g.setColour (theme::inset);
    g.fillRoundedRectangle (box, 5.0f);
    g.setColour (pointedAt ? theme::textDim : theme::border);
    g.drawRoundedRectangle (box.reduced (0.5f), 5.0f, 1.0f);

    const auto arrowArea = juce::Rectangle<float> (box.getRight() - 20.0f, box.getY(), 12.0f, box.getHeight());
    juce::Path arrow;
    arrow.startNewSubPath (arrowArea.getX(), arrowArea.getCentreY() - 2.5f);
    arrow.lineTo (arrowArea.getCentreX(), arrowArea.getCentreY() + 2.5f);
    arrow.lineTo (arrowArea.getRight(), arrowArea.getCentreY() - 2.5f);
    g.setColour (theme::textDim);
    g.strokePath (arrow, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    g.setColour (theme::text);
    g.setFont (theme::labelFont());
    g.drawText (shownText, getTextBounds(), juce::Justification::centredLeft, true);
}

void PresetMenu::mouseDown (const juce::MouseEvent& event)
{
    if (! getBoxBounds().contains (event.getPosition()))
        return;

    // The list opens under the box, as wide as it is, at the scale of the window.
    const auto options = juce::PopupMenu::Options()
                             .withTargetComponent (this)
                             .withTargetScreenArea (localAreaToGlobal (getBoxBounds()))
                             .withMinimumWidth (getBoxBounds().getWidth());

    buildList().showMenuAsync (options, [safe = juce::Component::SafePointer<PresetMenu> (this)] (int chosen)
    {
        if (safe != nullptr && chosen > 0)
            safe->choose (chosen - 1);
    });
}

void PresetMenu::mouseEnter (const juce::MouseEvent&)
{
    pointedAt = true;
    repaint();
}

void PresetMenu::mouseExit (const juce::MouseEvent&)
{
    pointedAt = false;
    repaint();
}
