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
#include <map>
#include <set>
#include <memory>
#include "MainComponent.h"
#include "DetectionHistogram.h"
#include "SongAnalysis.h"
#include "SongDetector.h"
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
    // WAVs under `folder` that can be from `cutoff` onwards, skipping day/hour
    // folders that end before it. See rescanDetections().
    static void collectFilesSince(const juce::File& folder, juce::Time cutoff,
                                  juce::Array<juce::File>& out, int depth);
    void rebuildHourlyHistogram();
    void rebuildDailyHistogram();
    void probeDurationIfNeeded(Detection& d);

    // Seconds of song per clip, produced by running the real SongDetector over
    // the file with the box's own settings rather than reimplementing it - so the
    // number shown here is by construction the one the live detector measures,
    // and the two can't drift apart. This is the number "Min song" is set
    // against, which is why it belongs in the review tab.
    //
    // Unlike the duration probe (a header read), this reads and analyses the
    // whole file, so it runs on a pool and the row shows a placeholder until the
    // result lands. Results are cached by path + settings so the 30 s rescan -
    // which rebuilds allDetectionsForTrack from scratch - doesn't discard the work.
    // Null while the background pass is still running. The whole analysis is
    // cached, not just the number, because the preview panel draws the same
    // per-column traces - computing it twice would double the work for no reason.
    std::shared_ptr<const SongAnalysis> analysisFor(const juce::File& f);

    juce::ThreadPool analysisPool{ 2 };
    juce::CriticalSection cacheLock;
    std::map<juce::String, std::shared_ptr<const SongAnalysis>> analysisCache;
    std::set<juce::String> analysisInFlight;

    MainComponent& mainComponent;
    juce::AudioFormatManager formatManager; // shared, registered once - used to probe clip durations

    juce::Label trackLabel{ {}, "Box:" };
    juce::ComboBox trackSelector;
    juce::TextButton refreshButton{ "Refresh" };

    // Which settings the clips are analysed with (the selected box's, taken
    // from its live track - see MainComponent::getDetectorSettingsFor).
    juce::Label settingsLabel;

    juce::ComboBox rangeSelector; // "Last 48 Hours" / "Last 30 Days"
    juce::Label summaryLabel;
    DetectionHistogram histogram;

    juce::ListBox detectionListBox{ "Detections", this };
    juce::Label detailLabel;
    StaticSpectrogramView spectrogramView;
    juce::File previewedFile;   // so a late-arriving analysis can update the preview

    // Full recursive scan for the selected box, newest first. Listing/probing
    // is capped (see maxListedDetections) so a box with years of history
    // doesn't stall the UI - the histogram counts use the full scan (cheap,
    // filesystem metadata only), only the list + duration probing is capped.
    juce::Array<Detection> allDetectionsForTrack;
    static constexpr int maxListedDetections = 300;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(HistoryComponent)
};
