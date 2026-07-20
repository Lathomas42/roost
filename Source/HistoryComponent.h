/*
  ==============================================================================

    HistoryComponent.h
    Author:  Latho

    Second tab: summarizes how many detections a box has had over the last
    48 hours / 30 days, and lets you browse and preview (via a static
    spectrogram) individual saved clips. Reads directly off the filesystem -
    every capture already lives at
        <RecordingFolder>/<TrackName>/<YYYYMMDD>/<HH>/<name>.wav
    which is a complete, permanent, timestamped record on its own; no
    separate log/database is needed. Deliberately decoupled from the live
    Track objects - only reads MainComponent::getRecordingFolder() - so
    history for a box remains browsable even if that track is later removed
    or renamed in the Live tab.

  ==============================================================================
*/

#pragma once
#include <JuceHeader.h>
#include "MainComponent.h"
#include "DetectionHistogram.h"
#include "StaticSpectrogramView.h"

class HistoryComponent : public juce::Component,
                          public juce::ListBoxModel,
                          private juce::Timer
{
public:
    explicit HistoryComponent(MainComponent& mainComponentToWatch);
    ~HistoryComponent() override;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void visibilityChanged() override;

    // juce::ListBoxModel
    int getNumRows() override;
    void paintListBoxItem(int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected) override;
    void listBoxItemClicked(int row, const juce::MouseEvent&) override;

private:
    struct Detection
    {
        juce::File file;
        juce::Time timestamp;      // file's last-modification time (files are write-once)
        double durationSeconds = -1.0; // -1 = not yet probed (lazy, see paintListBoxItem)
    };

    void timerCallback() override;
    void rescanTrackList();
    void rescanDetections();
    void rebuildHourlyHistogram();
    void rebuildDailyHistogram();
    void probeDurationIfNeeded(Detection& d);

    MainComponent& mainComponent;
    juce::AudioFormatManager formatManager; // shared, registered once - used to probe clip durations

    juce::Label trackLabel{ {}, "Box:" };
    juce::ComboBox trackSelector;
    juce::TextButton refreshButton{ "Refresh" };

    juce::ComboBox rangeSelector; // "Last 48 Hours" / "Last 30 Days"
    juce::Label summaryLabel;
    DetectionHistogram histogram;

    juce::ListBox detectionListBox{ "Detections", this };
    juce::Label detailLabel;
    StaticSpectrogramView spectrogramView;

    // Full recursive scan for the selected box, newest first. Listing/probing
    // is capped (see maxListedDetections) so a box with years of history
    // doesn't stall the UI - the histogram counts use the full scan (cheap,
    // filesystem metadata only), only the list + duration probing is capped.
    juce::Array<Detection> allDetectionsForTrack;
    static constexpr int maxListedDetections = 300;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(HistoryComponent)
};
