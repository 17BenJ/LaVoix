#include "PluginEditor.h"

namespace
{
constexpr int headerHeight = 56;
constexpr int middleHeight = 300;
constexpr int cleaningWidth = 240;
constexpr int gap = 6; // each panel is inset by this much inside its cell
constexpr int refreshRateHz = 30;

/** The window keeps the proportions of the design surface. */
constexpr int heightFor (int width)
{
    return width * theme::designHeight / theme::designWidth;
}
} // namespace

LaVoixEditor::LaVoixEditor (LaVoixProcessor& ownerToUse)
    : juce::AudioProcessorEditor (ownerToUse),
      owner (ownerToUse),
      header (ownerToUse),
      cleaning (ownerToUse),
      autotune (ownerToUse),
      effects (ownerToUse)
{
    setLookAndFeel (&lookAndFeel);
    setOpaque (true); // paint() fills the whole window

    for (auto* component : std::initializer_list<juce::Component*> { &header, &cleaning, &autotune, &effects })
        surface.addAndMakeVisible (component);

    addAndMakeVisible (surface);

    // Lay the panels out once, on the design-size surface.
    surface.setSize (theme::designWidth, theme::designHeight);
    auto bounds = surface.getLocalBounds();
    header.setBounds (bounds.removeFromTop (headerHeight));
    bounds = bounds.reduced (gap, 0).withTrimmedBottom (gap);
    auto middle = bounds.removeFromTop (middleHeight);
    cleaning.setBounds (middle.removeFromLeft (cleaningWidth).reduced (gap));
    autotune.setBounds (middle.reduced (gap));
    effects.setBounds (bounds.reduced (gap));

    setResizable (true, true);
    getConstrainer()->setFixedAspectRatio ((double) theme::designWidth / (double) theme::designHeight);
    setResizeLimits (LaVoixProcessor::minEditorWidth, heightFor (LaVoixProcessor::minEditorWidth),
                     LaVoixProcessor::maxEditorWidth, heightFor (LaVoixProcessor::maxEditorWidth));

    // Reopen at the size the window was left at. Only sizes set from here on
    // are remembered: applying the limits above already resized the window once.
    const int width = owner.getEditorWidth();
    setSize (width, heightFor (width));
    rememberSize = true;

    refresh();
    lastTickMs = juce::Time::getMillisecondCounterHiRes();
    startTimerHz (refreshRateHz);
}

LaVoixEditor::~LaVoixEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void LaVoixEditor::paint (juce::Graphics& g)
{
    g.fillAll (theme::background);
}

void LaVoixEditor::resized()
{
    const float scale = (float) getWidth() / (float) theme::designWidth;
    surface.setTransform (juce::AffineTransform::scale (scale));
    surface.setBounds (0, 0, theme::designWidth, theme::designHeight);

    if (rememberSize)
        owner.setEditorWidth (getWidth());
}

void LaVoixEditor::refresh()
{
    header.refresh();
    cleaning.refresh();
    autotune.refresh();
    effects.refresh();
}

void LaVoixEditor::timerCallback()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    const auto elapsed = (float) ((now - lastTickMs) * 0.001);
    lastTickMs = now;

    header.setLevels (owner.getInputMeter().read(), owner.getOutputMeter().read(), elapsed);
    cleaning.tick (elapsed);
    refresh();
}
