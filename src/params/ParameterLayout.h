#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

/** Builds the full set of automatable parameters, in ParamIDs::all order. */
juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

/** The short label shown next to a control inside the plugin window
    ("Quantité"). The host is given a longer, unambiguous name
    ("De-esser Quantité") so that automation lanes can be told apart. */
juce::String parameterLabel (juce::StringRef parameterID);
