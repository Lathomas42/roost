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

    addAndMakeVisible(snrMarginLabel);

    addAndMakeVisible(snrMarginSlider);
    snrMarginSlider.setRange(SongDetector::MIN_SNR_MARGIN_DB, SongDetector::MAX_SNR_MARGIN_DB, 1.0);
    snrMarginSlider.setValue(SongDetector::DEFAULT_SNR_MARGIN_DB, juce::dontSendNotification);
    snrMarginSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 50, 20);
    snrMarginSlider.setTextValueSuffix(" dB");
    snrMarginSlider.setTooltip("Syllables are counted at this margin above each clip's own noise "
                                "floor. Match it to the box's Live-tab setting or the counts here "
                                "won't correspond to what the detector saw.");
    snrMarginSlider.onValueChange = [this]()
    {
        clearSyllableCache();
        detectionListBox.repaint();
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
    snrMarginLabel.setBounds(topRow.removeFromLeft(80));
    snrMarginSlider.setBounds(topRow.removeFromLeft(170));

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

// Runs the real detector over a whole file. Deliberately not a reimplementation:
// SongDetector is fed the samples exactly as the audio thread would feed them, so
// the count here cannot drift from the count the live gate uses.
static int analyseSyllables(const juce::File& file, float snrMarginDb)
{
    juce::AudioFormatManager formatManager;
    formatManager.registerBasicFormats();

    std::unique_ptr<juce::AudioFormatReader> reader(formatManager.createReaderFor(file));
    if (reader == nullptr || reader->sampleRate <= 0.0 || reader->lengthInSamples <= 0)
        return 0;

    SongDetector detector;
    detector.setSamplingRate(reader->sampleRate);
    detector.setSnrMarginDb(snrMarginDb);

    // Same safety cap as StaticSpectrogramView - review clips are seconds long,
    // this only guards against something unexpectedly huge.
    const juce::int64 total = juce::jmin(reader->lengthInSamples,
                                          (juce::int64)(reader->sampleRate * 60.0 * 5));

    const int blockSize = 4096;
    juce::AudioBuffer<float> block(1, blockSize);

    for (juce::int64 pos = 0; pos < total;)
    {
        const int n = (int)juce::jmin((juce::int64)blockSize, total - pos);
        reader->read(&block, 0, n, pos, true, false);
        detector.processBuffer(block.getReadPointer(0), n);
        pos += n;
    }

    // maxBout, not total: this is the number Track's minBoutSyllables gate
    // compares against, so it is the one to calibrate that control against.
    return detector.getMaxBoutSyllables();
}

int HistoryComponent::syllablesFor(const juce::File& f)
{
    const juce::String key = f.getFullPathName();

    {
        const juce::ScopedLock sl(cacheLock);
        auto it = syllableCache.find(key);
        if (it != syllableCache.end())
            return it->second;

        if (analysisInFlight.count(key) > 0)
            return -1;                       // already queued - draw the placeholder

        analysisInFlight.insert(key);
    }

    const float snr = (float)snrMarginSlider.getValue();
    const int generation = cacheGeneration.load(std::memory_order_acquire);
    juce::Component::SafePointer<HistoryComponent> safeThis(this);

    analysisPool.addJob([this, safeThis, f, key, snr, generation]()
    {
        const int count = analyseSyllables(f, snr);

        {
            const juce::ScopedLock sl(cacheLock);

            // Margin changed while this was running. Both maps were already
            // cleared by clearSyllableCache(), and any in-flight entry for this
            // path now belongs to a newer request - so touch nothing and leave.
            if (generation != cacheGeneration.load(std::memory_order_acquire))
                return;

            analysisInFlight.erase(key);
            syllableCache[key] = count;
        }

        // The pool is drained in the destructor before members go away, so the
        // capture above stays valid for the job itself - but this hop lands
        // later, on the message thread, where the component may already be gone.
        juce::MessageManager::callAsync([safeThis]()
        {
            if (auto* self = safeThis.getComponent())
                self->detectionListBox.repaint();
        });
    });

    return -1;
}

void HistoryComponent::clearSyllableCache()
{
    // Invalidate first, then drop only the jobs that haven't started. Waiting for
    // running ones would stall the message thread for as long as a file takes to
    // analyse, on every step of a slider drag; the generation check in the job
    // discards their results instead.
    cacheGeneration.fetch_add(1, std::memory_order_acq_rel);
    analysisPool.removeAllJobs(false, 0);

    const juce::ScopedLock sl(cacheLock);
    syllableCache.clear();
    analysisInFlight.clear();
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

    const int syllables = syllablesFor(d.file); // -1 until the background pass lands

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

    // Syllable count is the number the "Bout syll." control is set against, so it
    // gets the emphasis: brighter, and greyed while still being counted.
    if (syllables < 0)
    {
        g.setColour(juce::Colours::grey);
        g.drawText("...", x, 0, 46, height, juce::Justification::centredRight);
    }
    else
    {
        g.setColour(syllables >= 25 ? juce::Colours::limegreen
                                     : (syllables >= 10 ? juce::Colours::white
                                                        : juce::Colours::grey));
        g.drawText(juce::String(syllables), x, 0, 46, height, juce::Justification::centredRight);
    }
    x += 52;

    g.setColour(juce::Colours::grey);
    g.drawText("syll", x, 0, 32, height, juce::Justification::centredLeft);
    x += 38;

    g.setColour(juce::Colours::lightgrey);
    g.drawText(d.file.getFileName(), x, 0, juce::jmax(0, width - x - 6), height,
               juce::Justification::centredLeft);
}

void HistoryComponent::listBoxItemClicked(int row, const juce::MouseEvent&)
{
    if (row < 0 || row >= allDetectionsForTrack.size())
        return;

    auto& d = allDetectionsForTrack.getReference(row);

    const int syllables = syllablesFor(d.file);
    juce::String detail = d.file.getFileName()
                          + "  (" + d.timestamp.formatted("%Y-%m-%d %H:%M:%S") + ")";
    if (syllables >= 0)
        detail << "   -   " << syllables << " syllables at "
               << juce::String(snrMarginSlider.getValue(), 0) << " dB margin";

    detailLabel.setText(detail, juce::dontSendNotification);
    spectrogramView.setFile(d.file);
}
