/*
  ==============================================================================

    SpectrogramColourRamp.h
    Author:  Latho

    Perceptual "inferno"-style colour ramp (black -> purple -> magenta ->
    orange -> pale yellow), shared by the live SpectrogramComponent and the
    offline StaticSpectrogramView so both render identically instead of
    duplicating (and risking drifting) the same gradient stops twice.

  ==============================================================================
*/

#pragma once
#include <JuceHeader.h>

inline const juce::ColourGradient& getSpectrogramColourRamp()
{
    static const juce::ColourGradient ramp = []
    {
        juce::ColourGradient g(juce::Colours::black, 0.0f, 0.0f,
                                juce::Colour::fromRGB(255, 245, 190), 1.0f, 0.0f, false);
        g.addColour(0.35, juce::Colour::fromRGB(45, 10, 85));
        g.addColour(0.60, juce::Colour::fromRGB(185, 30, 90));
        g.addColour(0.85, juce::Colour::fromRGB(250, 140, 30));
        return g;
    }();
    return ramp;
}
