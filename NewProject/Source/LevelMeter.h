/*
  ==============================================================================

    LevelMeter.h
    Created: 28 Feb 2026 12:30:00pm
    Author:  Latho

  ==============================================================================
*/

#pragma once
#include <JuceHeader.h>

class LevelMeter : public juce::Component, private juce::Timer
{
public:
    LevelMeter()
    {
        startTimerHz(30); // 30 FPS refresh
    }

    ~LevelMeter() override
    {
        stopTimer();
    }

    void paint(juce::Graphics& g) override
    {
        auto bounds = getLocalBounds().toFloat();

        // Background
        g.setColour(juce::Colours::black);
        g.fillRect(bounds);

        // Border
        g.setColour(juce::Colours::grey);
        g.drawRect(bounds, 1.0f);

        // Get current level (thread-safe)
        auto currentLevel = level.load();
        auto peakLevel = peak.load();

        // Draw level bar
        if (currentLevel > 0.01f)
        {
            auto levelHeight = bounds.getHeight() * currentLevel;
            auto levelBounds = bounds.removeFromBottom(levelHeight);

            // Create gradient from green -> yellow -> red
            juce::ColourGradient gradient(juce::Colours::red, 0.0f, 0.0f,
                                         juce::Colours::green, 0.0f, bounds.getHeight(), false);
            gradient.addColour(0.5, juce::Colours::yellow);

            g.setGradientFill(gradient);
            g.fillRect(levelBounds);
        }

        // Draw peak indicator
        if (peakLevel > 0.01f)
        {
            auto peakY = bounds.getHeight() * (1.0f - peakLevel);
            g.setColour(juce::Colours::white);
            g.drawLine(bounds.getX(), peakY, bounds.getRight(), peakY, 2.0f);
        }

        // Draw dB markers
        g.setColour(juce::Colours::white.withAlpha(0.5f));
        g.setFont(8.0f);

        auto height = bounds.getHeight();

        // 0 dB (top)
        g.drawLine(bounds.getX(), bounds.getY(), bounds.getRight() - 5, bounds.getY(), 1.0f);
        g.drawText("0", bounds.getRight() - 18, bounds.getY(), 15, 10, juce::Justification::left);

        // -20 dB
        auto y20 = height * 0.5f;
        g.drawLine(bounds.getX(), y20, bounds.getRight() - 5, y20, 1.0f);
        g.drawText("-20", bounds.getRight() - 25, y20 - 5, 20, 10, juce::Justification::left);

        // -40 dB (bottom)
        g.drawLine(bounds.getX(), bounds.getBottom() - 1, bounds.getRight() - 5, bounds.getBottom() - 1, 1.0f);
        g.drawText("-40", bounds.getRight() - 25, bounds.getBottom() - 12, 20, 10, juce::Justification::left);
    }

    void setLevel(float newLevel)
    {
        // Convert RMS to dB scale
        auto db = 20.0f * std::log10(std::max(newLevel, 0.00001f));

        // Map dB to 0-1 range (-40dB to 0dB)
        auto normalizedLevel = juce::jmap(db, -40.0f, 0.0f, 0.0f, 1.0f);
        normalizedLevel = juce::jlimit(0.0f, 1.0f, normalizedLevel);

        // Update level
        level.store(normalizedLevel);

        // Update peak hold
        auto currentPeak = peak.load();
        if (normalizedLevel > currentPeak)
        {
            peak.store(normalizedLevel);
            peakHoldCounter = 0;
        }
    }

    float getLevel() const
    {
        return level.load();
    }

private:
    void timerCallback() override
    {
        repaint();

        // Slower decay for level
        auto currentLevel = level.load();
        if (currentLevel > 0.0f)
        {
            level.store(currentLevel * 0.85f); // Slower decay
        }

        // Peak hold for 1 second, then decay
        if (++peakHoldCounter > 30) // 30 frames = 1 second at 30fps
        {
            auto currentPeak = peak.load();
            if (currentPeak > 0.0f)
            {
                peak.store(currentPeak * 0.95f);
            }
        }
    }

    std::atomic<float> level{ 0.0f };
    std::atomic<float> peak{ 0.0f };
    int peakHoldCounter = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(LevelMeter)
};
