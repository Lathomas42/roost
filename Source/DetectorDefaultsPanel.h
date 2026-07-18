/*
  ==============================================================================

    DetectorDefaultsPanel.h
    Author:  Latho

    Standalone panel of the same detector-tuning controls each Track exposes,
    used as a shared template: new tracks are seeded from it, and "Apply to
    All Tracks" pushes it into every existing track at once. Exists because
    most boxes converge on similar settings (adaptive noise-floor tracking
    already does most of the per-box normalization), so re-tuning each track
    by hand is usually unnecessary repetition.

  ==============================================================================
*/

#pragma once
#include <JuceHeader.h>
#include "SoundDetector.h"

class DetectorDefaultsPanel : public juce::Component
{
public:
    struct Values
    {
        float threshold = 0.1f;
        float preRoll = 0.5f;
        float detectionWindow = SoundDetector::DEFAULT_DETECTION_WINDOW;
        int crossingsThreshold = SoundDetector::DEFAULT_CROSSINGS_THRESHOLD;
        float confirmDuration = 0.25f;
        float silenceDuration = 0.3f;
        bool adaptive = true;
    };

    DetectorDefaultsPanel()
    {
        addAndMakeVisible(infoLabel);
        infoLabel.setText("These become the starting point for new tracks. "
                           "\"Apply to All\" pushes them into every existing track too.",
                           juce::dontSendNotification);
        infoLabel.setFont(juce::Font(13.0f));
        infoLabel.setJustificationType(juce::Justification::topLeft);
        infoLabel.setMinimumHorizontalScale(1.0f);

        addAndMakeVisible(thresholdLabel);
        addAndMakeVisible(thresholdSlider);
        thresholdSlider.setRange(0.0, 1.0, 0.01);
        thresholdSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 60, 20);

        addAndMakeVisible(preRollLabel);
        addAndMakeVisible(preRollSlider);
        preRollSlider.setRange(0.1, 2.0, 0.1);
        preRollSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 60, 20);
        preRollSlider.setTextValueSuffix(" s");

        addAndMakeVisible(detectionWindowLabel);
        addAndMakeVisible(detectionWindowSlider);
        detectionWindowSlider.setRange(0.05, 0.5, 0.01);
        detectionWindowSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 60, 20);
        detectionWindowSlider.setTextValueSuffix(" s");

        addAndMakeVisible(crossingsLabel);
        addAndMakeVisible(crossingsSlider);
        crossingsSlider.setRange(1, 10, 1);
        crossingsSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 60, 20);

        addAndMakeVisible(confirmLabel);
        addAndMakeVisible(confirmSlider);
        confirmSlider.setRange(0.0, 1.0, 0.05);
        confirmSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 60, 20);
        confirmSlider.setTextValueSuffix(" s");

        addAndMakeVisible(silenceLabel);
        addAndMakeVisible(silenceSlider);
        silenceSlider.setRange(0.1, 3.0, 0.1);
        silenceSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 60, 20);
        silenceSlider.setTextValueSuffix(" s");

        addAndMakeVisible(adaptiveButton);
        adaptiveButton.setTooltip("Trigger relative to the running background noise floor");

        addAndMakeVisible(applyButton);
        applyButton.onClick = [this]() { if (onApply) onApply(getValues()); };
    }

    Values getValues() const
    {
        Values v;
        v.threshold = (float)thresholdSlider.getValue();
        v.preRoll = (float)preRollSlider.getValue();
        v.detectionWindow = (float)detectionWindowSlider.getValue();
        v.crossingsThreshold = (int)crossingsSlider.getValue();
        v.confirmDuration = (float)confirmSlider.getValue();
        v.silenceDuration = (float)silenceSlider.getValue();
        v.adaptive = adaptiveButton.getToggleState();
        return v;
    }

    void setValues(const Values& v)
    {
        thresholdSlider.setValue(v.threshold, juce::dontSendNotification);
        preRollSlider.setValue(v.preRoll, juce::dontSendNotification);
        detectionWindowSlider.setValue(v.detectionWindow, juce::dontSendNotification);
        crossingsSlider.setValue(v.crossingsThreshold, juce::dontSendNotification);
        confirmSlider.setValue(v.confirmDuration, juce::dontSendNotification);
        silenceSlider.setValue(v.silenceDuration, juce::dontSendNotification);
        adaptiveButton.setToggleState(v.adaptive, juce::dontSendNotification);
    }

    // Called with the current slider values when "Apply to All Tracks" is clicked.
    std::function<void(const Values&)> onApply;

    void resized() override
    {
        auto bounds = getLocalBounds().reduced(10);

        infoLabel.setBounds(bounds.removeFromTop(36));
        bounds.removeFromTop(8);

        auto row = [&]() { auto r = bounds.removeFromTop(26); bounds.removeFromTop(6); return r; };

        auto r1 = row();
        thresholdLabel.setBounds(r1.removeFromLeft(110));
        thresholdSlider.setBounds(r1);

        auto r2 = row();
        preRollLabel.setBounds(r2.removeFromLeft(110));
        preRollSlider.setBounds(r2);

        auto r3 = row();
        detectionWindowLabel.setBounds(r3.removeFromLeft(110));
        detectionWindowSlider.setBounds(r3);

        auto r4 = row();
        crossingsLabel.setBounds(r4.removeFromLeft(110));
        crossingsSlider.setBounds(r4);

        auto r5 = row();
        confirmLabel.setBounds(r5.removeFromLeft(110));
        confirmSlider.setBounds(r5);

        auto r6 = row();
        silenceLabel.setBounds(r6.removeFromLeft(110));
        silenceSlider.setBounds(r6);

        auto r7 = row();
        adaptiveButton.setBounds(r7);

        bounds.removeFromTop(10);
        applyButton.setBounds(bounds.removeFromTop(30).removeFromLeft(180));
    }

private:
    juce::Label infoLabel;

    juce::Label thresholdLabel{ {}, "Threshold:" };
    juce::Slider thresholdSlider;
    juce::Label preRollLabel{ {}, "Pre-roll:" };
    juce::Slider preRollSlider;
    juce::Label detectionWindowLabel{ {}, "Det. Window:" };
    juce::Slider detectionWindowSlider;
    juce::Label crossingsLabel{ {}, "Crossings:" };
    juce::Slider crossingsSlider;
    juce::Label confirmLabel{ {}, "Confirm:" };
    juce::Slider confirmSlider;
    juce::Label silenceLabel{ {}, "Silence:" };
    juce::Slider silenceSlider;
    juce::ToggleButton adaptiveButton{ "Adaptive thr." };

    juce::TextButton applyButton{ "Apply to All Tracks" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(DetectorDefaultsPanel)
};
