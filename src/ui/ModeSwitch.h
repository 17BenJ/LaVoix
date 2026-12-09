#pragma once

#include "PluginProcessor.h"
#include "Theme.h"

/** The two ways of working, side by side in the top strip: "Live" on the
    left, "Scan" on the right. The half in place is lit; a click on the
    other one changes the mode. Component ID "modeSwitch". */
class ModeSwitch final : public juce::Component
{
public:
    explicit ModeSwitch (LaVoixProcessor& owner);

    /** Follows the plugin: the mode in place. */
    void refresh();

    /** As a click on that half. */
    void choose (LaVoixProcessor::Mode mode);

    /** The half that is lit. */
    LaVoixProcessor::Mode getShownMode() const noexcept { return shown; }

    static constexpr int preferredWidth = 112;
    static constexpr int preferredHeight = 26;

    void paint (juce::Graphics& g) override;
    void mouseUp (const juce::MouseEvent& event) override;

private:
    LaVoixProcessor& owner;
    LaVoixProcessor::Mode shown;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ModeSwitch)
};
