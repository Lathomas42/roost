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
    void rebuildHourlyHistogram();
    void rebuildDailyHistogram();
    void probeDurationIfNeeded(Detection& d);

    // Syllable count per clip, produced by running the real SongDetector over the
    // file rather than reimplementing its onset logic - so the number shown here
    // is by construction the same one the live detector counts, and the two can't
    // drift apart. This is the number the "Bout syll." control is calibrated
    // against, which is why it belongs in the review tab.
    //
    // Unlike the duration probe (a header read), this reads and analyses the
    // whole file, so it runs on a pool and the row shows a placeholder until the
    // result lands. Results are cached by path so the 30 s rescan - which rebuilds
    // allDetectionsForTrack from scratch - doesn't discard the work.
    // Null while the background pass is still running. The whole analysis is
    // cached, not just the count, because the preview panel draws the same
    // per-frame traces - computing it twice would double the work for no reason.
    std::shared_ptr<const SongAnalysis> analysisFor(const juce::File& f);
    void clearSyllableCache();                // after the SNR margin changes

    juce::ThreadPool analysisPool{ 2 };
    juce::CriticalSection cacheLock;
    std::map<juce::String, std::shared_ptr<const SongAnalysis>> syllableCache;
    std::set<juce::String> analysisInFlight;
    // Bumped whenever the SNR margin changes. A job already running carries the
    // old margin, and waiting for it would block the message thread mid-drag, so
    // instead it is allowed to finish and its result is discarded on arrival.
    std::atomic<int> cacheGeneration{ 0 };

    MainComponent& mainComponent;
    juce::AudioFormatManager formatManager; // shared, registered once - used to probe clip durations

    juce::Label trackLabel{ {}, "Box:" };
    juce::ComboBox trackSelector;
    juce::TextButton refreshButton{ "Refresh" };

    // The syllable count depends on the SNR margin, and each box is tuned
    // differently - counting a quiet box's clips at another box's margin would
    // give a number that doesn't match anything. Exposed here so the review
    // matches whatever that box is actually running.
    juce::Label snrMarginLabel{ {}, "SNR margin:" };
    juce::Slider snrMarginSlider;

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
