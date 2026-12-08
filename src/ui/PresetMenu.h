#pragma once

#include "Theme.h"

class LaVoixProcessor;

/** The preset shown in the top strip; a click opens the list. Component ID
    "presetMenu".

    The text is the preset last chosen, followed by "(modifié)" as soon as a
    style setting is no longer what that preset gives it. */
class PresetMenu final : public juce::Component
{
public:
    explicit PresetMenu (LaVoixProcessor& owner);

    /** Follows the plugin: the preset in place, and whether it was changed since. */
    void refresh();

    /** What the strip shows: "Hard-tune", or "Hard-tune (modifié)". */
    juce::String getShownText() const { return shownText; }

    /** The lines of the list, in order: one per preset. */
    juce::StringArray getItemTexts() const;

    /** The line that carries the tick: the preset in place. */
    int getTickedItem() const;

    /** As a click on that line of the list. A line that does not exist does nothing. */
    void choose (int index);

    /** Where the text is written. */
    juce::Rectangle<int> getTextBounds() const;

    /** The width that holds the caption and the longest text there can be. */
    static constexpr int preferredWidth = 232;
    static constexpr int preferredHeight = 26;

    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& event) override;
    void mouseEnter (const juce::MouseEvent& event) override;
    void mouseExit (const juce::MouseEvent& event) override;

private:
    juce::Rectangle<int> getBoxBounds() const;
    juce::PopupMenu buildList() const;

    LaVoixProcessor& owner;
    juce::String shownText;
    bool pointedAt = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PresetMenu)
};
