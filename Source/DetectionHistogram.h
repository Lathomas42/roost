/*
  ==============================================================================

    DetectionHistogram.h
    Author:  Latho

    A simple bar chart of detection counts per time bucket (hour or day),
    used by HistoryComponent. No charting library needed - same hand-drawn
    approach as LevelMeter/SpectrogramComponent elsewhere in this project.

  ==============================================================================
*/

#pragma once
#include <JuceHeader.h>

class DetectionHistogram : public juce::Component
{
public:
    DetectionHistogram() = default;

    void setData(const juce::StringArray& labels, const juce::Array<int>& counts)
    {
        barLabels = labels;
        barCounts = counts;
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colours::black);
        g.setColour(juce::Colours::grey);
        g.drawRect(getLocalBounds(), 1);

        if (barCounts.isEmpty())
        {
            g.setColour(juce::Colours::grey);
            g.setFont(13.0f);
            g.drawText("No detections in this range", getLocalBounds(), juce::Justification::centred);
            return;
        }

        auto bounds = getLocalBounds().reduced(4).toFloat();
        const float labelAreaHeight = 14.0f;
        auto chartBounds = bounds.withTrimmedBottom(labelAreaHeight);

        int maxCount = 1;
        for (auto c : barCounts)
            maxCount = juce::jmax(maxCount, c);

        int n = barCounts.size();
        float barSlotWidth = chartBounds.getWidth() / (float)n;
        float barWidth = juce::jmax(1.0f, barSlotWidth * 0.7f);

        for (int i = 0; i < n; ++i)
        {
            float x = chartBounds.getX() + i * barSlotWidth + (barSlotWidth - barWidth) * 0.5f;
            float h = barCounts[i] > 0 ? chartBounds.getHeight() * ((float)barCounts[i] / (float)maxCount) : 0.0f;
            float y = chartBounds.getBottom() - h;

            g.setColour(barCounts[i] > 0 ? juce::Colours::limegreen.withAlpha(0.85f)
                                          : juce::Colours::darkgrey.withAlpha(0.4f));
            g.fillRect(x, y, barWidth, juce::jmax(1.0f, h));

            if (barCounts[i] > 0 && barWidth > 10.0f)
            {
                g.setColour(juce::Colours::white.withAlpha(0.8f));
                g.setFont(9.0f);
                g.drawText(juce::String(barCounts[i]), (int)x, (int)y - 12, (int)barWidth, 11,
                           juce::Justification::centred);
            }
        }

        // Sparse x-axis labels so they don't overlap
        g.setColour(juce::Colours::white.withAlpha(0.7f));
        g.setFont(9.0f);
        int maxLabels = juce::jmax(1, (int)(chartBounds.getWidth() / 55.0f));
        int labelStride = juce::jmax(1, (n + maxLabels - 1) / maxLabels);
        for (int i = 0; i < n; i += labelStride)
        {
            float x = chartBounds.getX() + i * barSlotWidth;
            g.drawText(barLabels[i], (int)x, (int)chartBounds.getBottom() + 1,
                       (int)(barSlotWidth * labelStride), (int)labelAreaHeight,
                       juce::Justification::centredLeft);
        }
    }

private:
    juce::StringArray barLabels;
    juce::Array<int> barCounts;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(DetectionHistogram)
};
