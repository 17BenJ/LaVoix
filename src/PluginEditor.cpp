#include "PluginEditor.h"

namespace
{
constexpr int headerHeight = 56;
constexpr int middleHeight = 300;
constexpr int cleaningWidth = 240;
constexpr int gap = 6; // each panel is inset by this much inside its cell
constexpr int refreshRateHz = 30;

using Mode = LaVoixProcessor::Mode;

constexpr int surfaceHeightIn (Mode mode)
{
    return mode == Mode::scan ? theme::scanHeight : theme::designHeight;
}

/** The window keeps the proportions of the design surface of its mode. */
constexpr int heightFor (int width, Mode mode)
{
    return width * surfaceHeightIn (mode) / theme::designWidth;
}
} // namespace

LaVoixEditor::LaVoixEditor (LaVoixProcessor& ownerToUse)
    : juce::AudioProcessorEditor (ownerToUse),
      owner (ownerToUse),
      header (ownerToUse),
      strip (ownerToUse),
      cleaning (ownerToUse),
      autotune (ownerToUse),
      effects (ownerToUse),
      shownMode (ownerToUse.getMode())
{
    setLookAndFeel (&lookAndFeel);
    setOpaque (true); // paint() fills the whole window

    for (auto* component : std::initializer_list<juce::Component*> { &header, &strip, &cleaning, &autotune, &effects })
        surface.addAndMakeVisible (component);

    addAndMakeVisible (surface);
    layOut();

    setResizable (true, true);
    applyLimits();

    // Reopen at the width the window was left at. Only sizes set from here on
    // are remembered: applying the limits above already resized the window once.
    const int width = owner.getEditorWidth();
    setSize (width, heightFor (width, shownMode));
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

/** The panels on the design surface of the mode in place: in Scan, the
    strip of the take between the top strip and the columns, which keep
    their size. */
void LaVoixEditor::layOut()
{
    const bool scan = shownMode == Mode::scan;
    surface.setSize (theme::designWidth, surfaceHeightIn (shownMode));

    auto bounds = surface.getLocalBounds();
    header.setBounds (bounds.removeFromTop (headerHeight));
    bounds = bounds.reduced (gap, 0).withTrimmedBottom (gap);

    strip.setVisible (scan);

    if (scan)
        strip.setBounds (bounds.removeFromTop (theme::stripHeight).reduced (gap));

    auto middle = bounds.removeFromTop (middleHeight);
    cleaning.setBounds (middle.removeFromLeft (cleaningWidth).reduced (gap));
    autotune.setBounds (middle.reduced (gap));
    effects.setBounds (bounds.reduced (gap));
}

void LaVoixEditor::applyLimits()
{
    getConstrainer()->setFixedAspectRatio ((double) theme::designWidth / (double) surfaceHeightIn (shownMode));
    setResizeLimits (LaVoixProcessor::minEditorWidth, heightFor (LaVoixProcessor::minEditorWidth, shownMode),
                     LaVoixProcessor::maxEditorWidth, heightFor (LaVoixProcessor::maxEditorWidth, shownMode));
}

/** The mode has changed: the window keeps its width and takes the height
    of the new mode. */
void LaVoixEditor::followMode()
{
    if (owner.getMode() == shownMode)
        return;

    const int width = getWidth();
    rememberSize = false; // the limits resize the window on their way
    shownMode = owner.getMode();
    layOut();
    applyLimits();
    setSize (width, heightFor (width, shownMode));
    rememberSize = true;
    resized();
}

void LaVoixEditor::resized()
{
    const float scale = (float) getWidth() / (float) theme::designWidth;
    surface.setTransform (juce::AffineTransform::scale (scale));
    surface.setBounds (0, 0, theme::designWidth, surfaceHeightIn (shownMode));

    if (rememberSize)
        owner.setEditorWidth (getWidth());
}

void LaVoixEditor::refresh()
{
    header.refresh();

    if (strip.isVisible())
        strip.refresh();

    cleaning.refresh();
    autotune.refresh();
    effects.refresh();
}

void LaVoixEditor::timerCallback()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    const auto elapsed = (float) ((now - lastTickMs) * 0.001);
    lastTickMs = now;

    followMode();
    header.setLevels (owner.getInputMeter().read(), owner.getOutputMeter().read(), elapsed);
    cleaning.tick (elapsed);
    refresh();
}
