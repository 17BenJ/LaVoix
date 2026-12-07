#include "PluginEditor.h"

namespace
{
constexpr int headerHeight = 56;
constexpr int middleHeight = 300;
constexpr int deEsserWidth = 240;
constexpr int gap = 6; // each panel is inset by this much inside its cell
constexpr int refreshRateHz = 30;
} // namespace

LaVoixEditor::LaVoixEditor (LaVoixProcessor& ownerToUse)
    : juce::AudioProcessorEditor (ownerToUse),
      owner (ownerToUse),
      header (ownerToUse.getState()),
      deEsser (ownerToUse.getState()),
      autotune (ownerToUse),
      effects (ownerToUse)
{
    setLookAndFeel (&lookAndFeel);

    for (auto* component : std::initializer_list<juce::Component*> { &header, &deEsser, &autotune, &effects })
        surface.addAndMakeVisible (component);

    addAndMakeVisible (surface);

    // Lay the panels out once, on the design-size surface.
    surface.setSize (theme::designWidth, theme::designHeight);
    auto bounds = surface.getLocalBounds();
    header.setBounds (bounds.removeFromTop (headerHeight));
    bounds = bounds.reduced (gap, 0).withTrimmedBottom (gap);
    auto middle = bounds.removeFromTop (middleHeight);
    deEsser.setBounds (middle.removeFromLeft (deEsserWidth).reduced (gap));
    autotune.setBounds (middle.reduced (gap));
    effects.setBounds (bounds.reduced (gap));

    setResizable (true, true);
    getConstrainer()->setFixedAspectRatio ((double) theme::designWidth / (double) theme::designHeight);
    setResizeLimits (theme::designWidth * 3 / 4, theme::designHeight * 3 / 4,
                     theme::designWidth * 3 / 2, theme::designHeight * 3 / 2);
    setSize (theme::designWidth, theme::designHeight);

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
}

void LaVoixEditor::refresh()
{
    deEsser.refresh();
    autotune.refresh();
    effects.refresh();
}

void LaVoixEditor::timerCallback()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    const auto elapsed = (float) ((now - lastTickMs) * 0.001);
    lastTickMs = now;

    header.setLevels (owner.getInputMeter().read(), owner.getOutputMeter().read(), elapsed);
    refresh();
}
