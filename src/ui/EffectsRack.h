#pragma once

#include "Controls.h"

#include <memory>
#include <vector>

class LaVoixProcessor;

/** The ten creative effects: one tile each, with its on/off switch (or the
    word "bientôt" while the effect is not built), and the settings of the
    selected effect underneath. */
class EffectsRack final : public juce::Component
{
public:
    explicit EffectsRack (LaVoixProcessor& owner);
    ~EffectsRack() override;

    /** Brings the tiles and settings in line with the plugin's state. */
    void refresh();

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    class Tile;

    void showEffect (int index);
    void layoutDetail();

    LaVoixProcessor& owner;
    juce::OwnedArray<Tile> tiles;
    std::vector<std::unique_ptr<ParamControl>> detail;
    juce::Rectangle<int> detailArea;
    int shownEffect = -1;
    int shownDetailState = -1;
};
