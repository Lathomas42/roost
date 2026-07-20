/*
  ==============================================================================

    HistoryComponent.cpp
    Author:  Latho

  ==============================================================================
*/

#include "HistoryComponent.h"

HistoryComponent::HistoryComponent(MainComponent& mainComponentToWatch)
    : mainComponent(mainComponentToWatch)
{
    formatManager.registerBasicFormats();

    addAndMakeVisible(trackLabel);

    addAndMakeVisible(trackSelector);
    trackSelector.onChange = [this]() { rescanDetections(); };

    addAndMakeVisible(refreshButton);
    refreshButton.onClick = [this]()
    {
        rescanTrackList();
        rescanDetections();
    };

    addAndMakeVisible(rangeSelector);
    rangeSelector.addItem("Last 48 Hours", 1);
    rangeSelector.addItem("Last 30 Days", 2);
    rangeSelector.setSelectedId(1, juce::dontSendNotification);
    rangeSelector.onChange = [this]()
    {
        if (rangeSelector.getSelectedId() == 1)
            rebuildHourlyHistogram();
        else
            rebuildDailyHistogram();
    };

    addAndMakeVisible(summaryLabel);
    summaryLabel.setJustificationType(juce::Justification::centredLeft);
    summaryLabel.setColour(juce::Label::textColourId, juce::Colours::grey);

    addAndMakeVisible(histogram);

    addAndMakeVisible(detectionListBox);
    detectionListBox.setRowHeight(20);

    addAndMakeVisible(detailLabel);
    detailLabel.setJustificationType(juce::Justification::centredLeft);
    detailLabel.setText("Select a detection to preview", juce::dontSendNotification);

    addAndMakeVisible(spectrogramView);

    // Periodic background rescan so newly-arrived captures show up while the
    // tab is left open, without needing to click Refresh.
    startTimer(30000);
}

HistoryComponent::~HistoryComponent()
{
    stopTimer();
}

void HistoryComponent::paint(juce::Graphics& g)
{
    g.fillAll(getLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId));
}

void HistoryComponent::resized()
{
    auto bounds = getLocalBounds().reduced(10);

    auto topRow = bounds.removeFromTop(30);
    trackLabel.setBounds(topRow.removeFromLeft(40));
    trackSelector.setBounds(topRow.removeFromLeft(200));
    topRow.removeFromLeft(10);
    refreshButton.setBounds(topRow.removeFromLeft(80));

    bounds.removeFromTop(8);
    auto rangeRow = bounds.removeFromTop(26);
    rangeSelector.setBounds(rangeRow.removeFromLeft(160));
    rangeRow.removeFromLeft(10);
    summaryLabel.setBounds(rangeRow);

    bounds.removeFromTop(8);
    histogram.setBounds(bounds.removeFromTop(150));

    bounds.removeFromTop(10);

    auto listWidth = (int)(bounds.getWidth() * 0.42f);
    auto listArea = bounds.removeFromLeft(listWidth);
    detectionListBox.setBounds(listArea);

    bounds.removeFromLeft(10);
    detailLabel.setBounds(bounds.removeFromTop(20));
    bounds.removeFromTop(5);
    spectrogramView.setBounds(bounds);
}

void HistoryComponent::visibilityChanged()
{
    if (isVisible())
    {
        rescanTrackList();
        rescanDetections();
    }
}

void HistoryComponent::timerCallback()
{
    if (isVisible())
        rescanDetections();
}

void HistoryComponent::rescanTrackList()
{
    auto folder = mainComponent.getRecordingFolder();

    if (!folder.isDirectory())
    {
        trackSelector.clear(juce::dontSendNotification);
        summaryLabel.setText("No recording folder set (see \"Set Recording Folder\" on the Live tab)",
                              juce::dontSendNotification);
        return;
    }

    auto previousSelection = trackSelector.getText();

    auto subDirs = folder.findChildFiles(juce::File::findDirectories, false);
    juce::StringArray names;
    for (auto& d : subDirs)
        names.add(d.getFileName());
    names.sort(false);

    trackSelector.clear(juce::dontSendNotification);
    for (int i = 0; i < names.size(); ++i)
        trackSelector.addItem(names[i], i + 1);

    int idx = names.indexOf(previousSelection);
    if (idx >= 0)
        trackSelector.setSelectedId(idx + 1, juce::dontSendNotification);
    else if (names.size() > 0)
        trackSelector.setSelectedId(1, juce::dontSendNotification);
}

void HistoryComponent::rescanDetections()
{
    allDetectionsForTrack.clear();

    auto trackName = trackSelector.getText();
    auto recordingFolder = mainComponent.getRecordingFolder();

    if (trackName.isEmpty() || !recordingFolder.isDirectory())
    {
        if (recordingFolder.isDirectory())
            summaryLabel.setText("No box selected", juce::dontSendNotification);
        rebuildHourlyHistogram();
        detectionListBox.updateContent();
        detailLabel.setText("Select a detection to preview", juce::dontSendNotification);
        spectrogramView.clear();
        return;
    }

    auto trackFolder = recordingFolder.getChildFile(trackName);
    auto files = trackFolder.findChildFiles(juce::File::findFiles, true, "*.wav");

    for (auto& f : files)
    {
        Detection d;
        d.file = f;
        d.timestamp = f.getLastModificationTime();
        allDetectionsForTrack.add(d);
    }

    std::sort(allDetectionsForTrack.begin(), allDetectionsForTrack.end(),
              [](const Detection& a, const Detection& b) { return a.timestamp > b.timestamp; });

    juce::String summary = juce::String(allDetectionsForTrack.size()) + " total detections for " + trackName;
    if (allDetectionsForTrack.size() > maxListedDetections)
        summary << " (showing most recent " << maxListedDetections << ")";
    summaryLabel.setText(summary, juce::dontSendNotification);

    if (rangeSelector.getSelectedId() == 2)
        rebuildDailyHistogram();
    else
        rebuildHourlyHistogram();

    detectionListBox.updateContent();
}

void HistoryComponent::rebuildHourlyHistogram()
{
    constexpr int numHours = 48;
    juce::StringArray labels;
    juce::Array<int> counts;

    auto now = juce::Time::getCurrentTime();
    auto nowHour = juce::Time(now.getYear(), now.getMonth(), now.getDayOfMonth(), now.getHours(), 0, 0);

    for (int i = numHours - 1; i >= 0; --i)
    {
        auto bucketStart = nowHour - juce::RelativeTime::hours((double)i);
        labels.add(bucketStart.formatted("%m/%d %Hh"));
        counts.add(0);
    }

    juce::int64 nowHourMs = nowHour.toMilliseconds();
    constexpr double msPerHour = 1000.0 * 60.0 * 60.0;

    for (auto& d : allDetectionsForTrack)
    {
        double hoursAgo = (double)(nowHourMs - d.timestamp.toMilliseconds()) / msPerHour;
        int idx = (numHours - 1) - (int)std::floor(hoursAgo);
        if (idx >= 0 && idx < numHours)
            counts.set(idx, counts[idx] + 1);
    }

    histogram.setData(labels, counts);
}

void HistoryComponent::rebuildDailyHistogram()
{
    constexpr int numDays = 30;
    juce::StringArray labels;
    juce::Array<int> counts;

    auto now = juce::Time::getCurrentTime();
    auto nowDay = juce::Time(now.getYear(), now.getMonth(), now.getDayOfMonth(), 0, 0, 0);

    for (int i = numDays - 1; i >= 0; --i)
    {
        auto bucketStart = nowDay - juce::RelativeTime::days((double)i);
        labels.add(bucketStart.formatted("%m/%d"));
        counts.add(0);
    }

    juce::int64 nowDayMs = nowDay.toMilliseconds();
    constexpr double msPerDay = 1000.0 * 60.0 * 60.0 * 24.0;

    for (auto& d : allDetectionsForTrack)
    {
        double daysAgo = (double)(nowDayMs - d.timestamp.toMilliseconds()) / msPerDay;
        int idx = (numDays - 1) - (int)std::floor(daysAgo);
        if (idx >= 0 && idx < numDays)
            counts.set(idx, counts[idx] + 1);
    }

    histogram.setData(labels, counts);
}

void HistoryComponent::probeDurationIfNeeded(Detection& d)
{
    if (d.durationSeconds >= 0.0)
        return;

    if (auto reader = std::unique_ptr<juce::AudioFormatReader>(formatManager.createReaderFor(d.file)))
        d.durationSeconds = reader->sampleRate > 0.0 ? (double)reader->lengthInSamples / reader->sampleRate : 0.0;
    else
        d.durationSeconds = 0.0;
}

int HistoryComponent::getNumRows()
{
    return juce::jmin(allDetectionsForTrack.size(), maxListedDetections);
}

void HistoryComponent::paintListBoxItem(int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected)
{
    if (rowNumber < 0 || rowNumber >= allDetectionsForTrack.size())
        return;

    if (rowIsSelected)
        g.fillAll(juce::Colours::darkblue.withAlpha(0.4f));

    auto& d = allDetectionsForTrack.getReference(rowNumber);
    probeDurationIfNeeded(d); // cheap (header-only read), lazy so only visible rows are probed

    juce::String durationText = juce::String(d.durationSeconds, 2) + "s";

    g.setColour(juce::Colours::white);
    g.setFont(13.0f);
    g.drawText(d.timestamp.formatted("%Y-%m-%d %H:%M:%S") + "   " + durationText + "   " + d.file.getFileName(),
               6, 0, width - 12, height, juce::Justification::centredLeft);
}

void HistoryComponent::listBoxItemClicked(int row, const juce::MouseEvent&)
{
    if (row < 0 || row >= allDetectionsForTrack.size())
        return;

    auto& d = allDetectionsForTrack.getReference(row);
    detailLabel.setText(d.file.getFileName() + "  (" + d.timestamp.formatted("%Y-%m-%d %H:%M:%S") + ")",
                         juce::dontSendNotification);
    spectrogramView.setFile(d.file);
}
