/*
  ==============================================================================

    DetectorDefaultsPanel.h
    Author:  Latho

    Standalone panel of the same detector-tuning controls each Track exposes,
    used as a shared template: new tracks are seeded from it, and "Apply to
    All Tracks" pushes it into every existing track at once. Exists because
    most boxes converge on similar settings (the noise floor is tracked per
    box, and the spectral test is level-independent), so re-tuning each track
    by hand is usually unnecessary repetition.

  ==============================================================================
*/

#pragma once
#include <JuceHeader.h>
#include "SongDetector.h"

class DetectorDefaultsPanel : public juce::Component
{
public:
    // Everything that decides what a box records. Track takes and returns the
    // whole set, so seeding, Apply-to-All and persistence all move it as one.
    struct Values
    {
        CaptureMode captureMode = CaptureMode::Song;
        float ratioThreshold = SongDetector::DEFAULT_RATIO_THRESHOLD;
        float snrMargin = SongDetector::DEFAULT_SNR_MARGIN_DB;
        float minSongSeconds = SongDetector::SONG_MODE_MIN_SONG_SECONDS;
        // Intro notes run up to ~1 s ahead of the first motif and sit too low in
        // frequency to count as song-like, so the pre-roll has to cover them.
        float preRoll = DEFAULT_PRE_ROLL;
        float postRoll = 2.0f;

        static constexpr float DEFAULT_PRE_ROLL = 1.5f;
        static constexpr float MAX_PRE_ROLL = 3.0f;

        void writeTo(juce::XmlElement& e) const
        {
            e.setAttribute("captureMode", (int)captureMode);
            e.setAttribute("ratioThreshold", ratioThreshold);
            e.setAttribute("snrMargin", snrMargin);
            e.setAttribute("minSongSeconds", minSongSeconds);
            e.setAttribute("preRoll", preRoll);
            e.setAttribute("postRoll", postRoll);
        }

        // Settings saved before the spectral detector have none of these
        // attributes; they load as the defaults. The old onset detector's
        // snrMargin is deliberately not reused - it measured something else -
        // and its pre-roll is raised to at least the new default, because the
        // old detector silently added up to a second of back-dating on top.
        static Values readFrom(const juce::XmlElement& e)
        {
            Values v;
            const bool current = e.hasAttribute("captureMode");
            v.captureMode = e.getIntAttribute("captureMode", (int)CaptureMode::Song) == (int)CaptureMode::SongAndCalls
                                ? CaptureMode::SongAndCalls : CaptureMode::Song;
            v.ratioThreshold = (float)e.getDoubleAttribute("ratioThreshold", SongDetector::DEFAULT_RATIO_THRESHOLD);
            v.snrMargin = current ? (float)e.getDoubleAttribute("snrMargin", SongDetector::DEFAULT_SNR_MARGIN_DB)
                                  : SongDetector::DEFAULT_SNR_MARGIN_DB;
            v.minSongSeconds = (float)e.getDoubleAttribute("minSongSeconds", SongDetector::defaultMinSongSecondsFor(v.captureMode));
            v.preRoll = (float)e.getDoubleAttribute("preRoll", DEFAULT_PRE_ROLL);
            if (!current)
                v.preRoll = juce::jmax(v.preRoll, DEFAULT_PRE_ROLL);
            v.postRoll = (float)e.getDoubleAttribute("postRoll", 2.0);
            return v;
        }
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

        addAndMakeVisible(captureModeLabel);
        addAndMakeVisible(captureModeSelector);
        captureModeSelector.addItem("Song", (int)CaptureMode::Song);
        captureModeSelector.addItem("Song + calls", (int)CaptureMode::SongAndCalls);
        captureModeSelector.onChange = [this]()
        {
            // Switching mode resets min song to that mode's default - the two
            // modes' sensible values are a factor of four apart.
            minSongSlider.setValue(SongDetector::defaultMinSongSecondsFor(getMode()), juce::dontSendNotification);
        };

        addAndMakeVisible(ratioLabel);
        addAndMakeVisible(ratioSlider);
        ratioSlider.setRange(SongDetector::MIN_RATIO_THRESHOLD, SongDetector::MAX_RATIO_THRESHOLD, 0.1);
        ratioSlider.setSkewFactorFromMidPoint(2.0);
        ratioSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 60, 20);

        addAndMakeVisible(snrMarginLabel);
        addAndMakeVisible(snrMarginSlider);
        snrMarginSlider.setRange(SongDetector::MIN_SNR_MARGIN_DB, SongDetector::MAX_SNR_MARGIN_DB, 1.0);
        snrMarginSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 60, 20);
        snrMarginSlider.setTextValueSuffix(" dB");

        addAndMakeVisible(minSongLabel);
        addAndMakeVisible(minSongSlider);
        minSongSlider.setRange(0.0, 5.0, 0.05);
        minSongSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 60, 20);
        minSongSlider.setTextValueSuffix(" s");

        addAndMakeVisible(preRollLabel);
        addAndMakeVisible(preRollSlider);
        preRollSlider.setRange(0.1, Values::MAX_PRE_ROLL, 0.1);
        preRollSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 60, 20);
        preRollSlider.setTextValueSuffix(" s");

        addAndMakeVisible(postRollLabel);
        addAndMakeVisible(postRollSlider);
        postRollSlider.setRange(0.2, 5.0, 0.1);
        postRollSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 60, 20);
        postRollSlider.setTextValueSuffix(" s");

        addAndMakeVisible(applyButton);
        applyButton.onClick = [this]() { if (onApply) onApply(getValues()); };

        setValues({});
    }

    Values getValues() const
    {
        Values v;
        v.captureMode = getMode();
        v.ratioThreshold = (float)ratioSlider.getValue();
        v.snrMargin = (float)snrMarginSlider.getValue();
        v.minSongSeconds = (float)minSongSlider.getValue();
        v.preRoll = (float)preRollSlider.getValue();
        v.postRoll = (float)postRollSlider.getValue();
        return v;
    }

    void setValues(const Values& v)
    {
        captureModeSelector.setSelectedId((int)v.captureMode, juce::dontSendNotification);
        ratioSlider.setValue(v.ratioThreshold, juce::dontSendNotification);
        snrMarginSlider.setValue(v.snrMargin, juce::dontSendNotification);
        minSongSlider.setValue(v.minSongSeconds, juce::dontSendNotification);
        preRollSlider.setValue(v.preRoll, juce::dontSendNotification);
        postRollSlider.setValue(v.postRoll, juce::dontSendNotification);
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
        captureModeLabel.setBounds(r1.removeFromLeft(110));
        captureModeSelector.setBounds(r1.removeFromLeft(160));

        auto r2 = row();
        ratioLabel.setBounds(r2.removeFromLeft(110));
        ratioSlider.setBounds(r2);

        auto r3 = row();
        snrMarginLabel.setBounds(r3.removeFromLeft(110));
        snrMarginSlider.setBounds(r3);

        auto r4 = row();
        minSongLabel.setBounds(r4.removeFromLeft(110));
        minSongSlider.setBounds(r4);

        auto r5 = row();
        preRollLabel.setBounds(r5.removeFromLeft(110));
        preRollSlider.setBounds(r5);

        auto r6 = row();
        postRollLabel.setBounds(r6.removeFromLeft(110));
        postRollSlider.setBounds(r6);

        bounds.removeFromTop(10);
        applyButton.setBounds(bounds.removeFromTop(30).removeFromLeft(180));
    }

private:
    CaptureMode getMode() const
    {
        return captureModeSelector.getSelectedId() == (int)CaptureMode::SongAndCalls ? CaptureMode::SongAndCalls
                                                                                      : CaptureMode::Song;
    }

    juce::Label infoLabel;

    juce::Label captureModeLabel{ {}, "Capture:" };
    juce::ComboBox captureModeSelector;
    juce::Label ratioLabel{ {}, "Bird ratio:" };
    juce::Slider ratioSlider;
    juce::Label snrMarginLabel{ {}, "Level margin:" };
    juce::Slider snrMarginSlider;
    juce::Label minSongLabel{ {}, "Min song:" };
    juce::Slider minSongSlider;
    juce::Label preRollLabel{ {}, "Pre-roll:" };
    juce::Slider preRollSlider;
    juce::Label postRollLabel{ {}, "Post-roll:" };
    juce::Slider postRollSlider;

    juce::TextButton applyButton{ "Apply to All Tracks" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(DetectorDefaultsPanel)
};
