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

    addAndMakeVisible(settingsLabel);
    settingsLabel.setJustificationType(juce::Justification::centredLeft);
    settingsLabel.setColour(juce::Label::textColourId, juce::Colours::grey);
    settingsLabel.setTooltip("Clips are analysed with this box's current Live-tab detector settings "
                             "(or the Detector Defaults if no track records into this folder), so the "
                             "song seconds here are what the detector would measure now.");

    addAndMakeVisible(rangeSelector);
    rangeSelector.addItem("Last 48 Hours", 1);
    rangeSelector.addItem("Last 30 Days", 2);
    rangeSelector.setSelectedId(1, juce::dontSendNotification);
    // The range decides which day folders are read at all, so changing it
    // rescans (which also rebuilds the matching histogram).
    rangeSelector.onChange = [this]() { rescanDetections(); };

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

    // Jobs capture `this`, so they must be finished before any member is
    // destroyed. Done in the destructor BODY rather than left to the pool's own
    // destructor, which would otherwise run after the members it touches.
    analysisPool.removeAllJobs(true, 5000);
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

    topRow.removeFromLeft(20);
    settingsLabel.setBounds(topRow);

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

    {
        const auto s = mainComponent.getDetectorSettingsFor(trackName);
        settingsLabel.setText(juce::String("Analysed as: ")
                                  + (s.captureMode == CaptureMode::Song ? "Song" : "Song + calls")
                                  + ", bird ratio " + juce::String(s.ratioThreshold, 1)
                                  + ", min song " + juce::String(s.minSongSeconds, 2) + " s",
                              juce::dontSendNotification);
    }

    if (trackName.isEmpty() || !recordingFolder.isDirectory())
    {
        if (recordingFolder.isDirectory())
            summaryLabel.setText("No box selected", juce::dontSendNotification);
        rebuildHourlyHistogram();
        detectionListBox.updateContent();
        detailLabel.setText("Select a detection to preview", juce::dontSendNotification);
        previewedFile = juce::File();
        spectrogramView.clear();
        return;
    }

    // Only the selected range is read. Captures live in <YYYYMMDD>/<HH> folders,
    // so whole days and hours older than the range are skipped by name without
    // ever being listed - a box with weeks of history no longer costs a full walk.
    const bool lastDays = rangeSelector.getSelectedId() == 2;
    const auto cutoff = juce::Time::getCurrentTime()
                        - (lastDays ? juce::RelativeTime::days(30.0) : juce::RelativeTime::hours(48.0));

    auto trackFolder = recordingFolder.getChildFile(trackName);
    juce::Array<juce::File> files;
    collectFilesSince(trackFolder, cutoff, files, 0);

    for (auto& f : files)
    {
        Detection d;
        d.file = f;
        d.timestamp = f.getLastModificationTime();
        if (d.timestamp >= cutoff)   // the oldest day/hour folder kept straddles the cutoff
            allDetectionsForTrack.add(d);
    }

    std::sort(allDetectionsForTrack.begin(), allDetectionsForTrack.end(),
              [](const Detection& a, const Detection& b) { return a.timestamp > b.timestamp; });

    juce::String summary = juce::String(allDetectionsForTrack.size()) + " detections in the last "
                           + (lastDays ? "30 days" : "48 hours") + " for " + trackName;
    if (allDetectionsForTrack.size() > maxListedDetections)
        summary << " (showing most recent " << maxListedDetections << ")";
    summaryLabel.setText(summary, juce::dontSendNotification);

    if (rangeSelector.getSelectedId() == 2)
        rebuildDailyHistogram();
    else
        rebuildHourlyHistogram();

    detectionListBox.updateContent();
}

void HistoryComponent::collectFilesSince(const juce::File& folder, juce::Time cutoff,
                                         juce::Array<juce::File>& out, int depth)
{
    // Names Track writes: YYYYMMDD day folders holding HH hour folders. A
    // folder named neither (e.g. a box nested one level deeper) is searched,
    // but only a couple of levels down, so a stray tree can't bring back the
    // full walk.
    auto dayStart = [](const juce::String& name, juce::Time& t)
    {
        if (name.length() != 8 || !name.containsOnly("0123456789"))
            return false;
        t = juce::Time(name.substring(0, 4).getIntValue(), name.substring(4, 6).getIntValue() - 1,
                       name.substring(6, 8).getIntValue(), 0, 0);
        return true;
    };

    out.addArray(folder.findChildFiles(juce::File::findFiles, false, "*.wav"));

    for (auto& sub : folder.findChildFiles(juce::File::findDirectories, false))
    {
        const auto name = sub.getFileName();
        juce::Time day;

        if (dayStart(name, day))
        {
            if (day + juce::RelativeTime::days(1.0) <= cutoff)
                continue;   // the whole day is before the range

            out.addArray(sub.findChildFiles(juce::File::findFiles, false, "*.wav"));
            for (auto& hourDir : sub.findChildFiles(juce::File::findDirectories, false))
            {
                const auto h = hourDir.getFileName();
                const bool isHour = h.length() == 2 && h.containsOnly("0123456789");
                if (isHour && day + juce::RelativeTime::hours(h.getIntValue() + 1.0) <= cutoff)
                    continue;   // the whole hour is before the range
                out.addArray(hourDir.findChildFiles(juce::File::findFiles, true, "*.wav"));
            }
        }
        else if (depth < 2)
        {
            collectFilesSince(sub, cutoff, out, depth + 1);
        }
    }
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

std::shared_ptr<const SongAnalysis> HistoryComponent::analysisFor(const juce::File& f)
{
    // Keyed by path AND the box's settings: retuning a box on the Live tab
    // makes its clips miss the cache and be re-analysed with the new values,
    // with nothing to invalidate.
    const auto settings = mainComponent.getDetectorSettingsFor(trackSelector.getText());
    const juce::String path = f.getFullPathName();
    const juce::String key = path + "|" + SongAnalysis::keyFor(settings);

    {
        const juce::ScopedLock sl(cacheLock);
        auto it = analysisCache.find(key);
        if (it != analysisCache.end())
            return it->second;

        if (analysisInFlight.count(key) > 0)
            return nullptr;                  // already queued - draw the placeholder

        analysisInFlight.insert(key);
    }

    juce::Component::SafePointer<HistoryComponent> safeThis(this);

    analysisPool.addJob([this, safeThis, f, key, path, settings]()
    {
        auto result = std::make_shared<const SongAnalysis>(SongAnalysis::fromFile(f, settings));

        {
            const juce::ScopedLock sl(cacheLock);
            analysisInFlight.erase(key);
            analysisCache[key] = result;
        }

        // The pool is drained in the destructor before members go away, so the
        // capture above stays valid for the job itself - but this hop lands
        // later, on the message thread, where the component may already be gone.
        juce::MessageManager::callAsync([safeThis, path]()
        {
            if (auto* self = safeThis.getComponent())
            {
                self->detectionListBox.repaint();

                // If this is the clip currently being previewed, the overlay was
                // drawn before the analysis existed - push it in now.
                if (self->previewedFile.getFullPathName() == path)
                    self->spectrogramView.setAnalysis(self->analysisFor(self->previewedFile));
            }
        });
    });

    return nullptr;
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

    auto analysis = analysisFor(d.file);        // null until the background pass lands

    g.setFont(13.0f);

    int x = 6;
    g.setColour(juce::Colours::white);
    g.drawText(d.timestamp.formatted("%Y-%m-%d %H:%M:%S"), x, 0, 150, height,
               juce::Justification::centredLeft);
    x += 156;

    g.setColour(juce::Colours::lightgrey);
    g.drawText(juce::String(d.durationSeconds, 2) + "s", x, 0, 52, height,
               juce::Justification::centredRight);
    x += 60;

    // Seconds of song, the number "Min song" is set against: green if the box
    // would keep this clip with its current settings, grey if it would not
    // (e.g. clips saved by the old detector), and "..." while being analysed.
    if (analysis == nullptr)
    {
        g.setColour(juce::Colours::grey);
        g.drawText("...", x, 0, 46, height, juce::Justification::centredRight);
    }
    else
    {
        g.setColour(analysis->wouldKeep() ? juce::Colours::limegreen : juce::Colours::grey);
        g.drawText(juce::String(analysis->songSeconds, 1), x, 0, 46, height, juce::Justification::centredRight);
    }
    x += 52;

    g.setColour(juce::Colours::grey);
    g.drawText("s song", x, 0, 44, height, juce::Justification::centredLeft);
    x += 50;

    g.setColour(juce::Colours::lightgrey);
    g.drawText(d.file.getFileName(), x, 0, juce::jmax(0, width - x - 6), height,
               juce::Justification::centredLeft);
}

void HistoryComponent::listBoxItemClicked(int row, const juce::MouseEvent&)
{
    if (row < 0 || row >= allDetectionsForTrack.size())
        return;

    auto& d = allDetectionsForTrack.getReference(row);

    auto analysis = analysisFor(d.file);

    juce::String detail = d.file.getFileName()
                          + "  (" + d.timestamp.formatted("%Y-%m-%d %H:%M:%S") + ")";
    if (analysis != nullptr)
        detail << "   -   " << juce::String(analysis->songSeconds, 2) << " s song, "
               << (analysis->wouldKeep() ? "would be kept" : "would be discarded");

    detailLabel.setText(detail, juce::dontSendNotification);

    previewedFile = d.file;
    spectrogramView.setFile(d.file);
    spectrogramView.setAnalysis(analysis);   // may be null; filled in when the pass lands
}
