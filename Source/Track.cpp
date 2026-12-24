/*
  ==============================================================================

    Track.cpp
    Created: 28 Feb 2026 11:30:00am
    Author:  Latho

  ==============================================================================
*/

#include "Track.h"

Track::Track(Microphone& mic, int channelNum)
	: microphone(mic), channelNumber(channelNum)
{
	// Start background thread for file I/O
	backgroundThread.startThread();

	microphone.addListener(this, channelNumber);

	trackName = "Track " + juce::String(channelNumber + 1);

	addAndMakeVisible(trackNameLabel);

	addAndMakeVisible(trackNameEditor);
	trackNameEditor.setText(trackName);
	trackNameEditor.setJustification(juce::Justification::centred);
	trackNameEditor.onTextChange = [this]()
	{
		const auto oldName = trackName;
		trackName = trackNameEditor.getText();
		if (onNameChanged)
			onNameChanged(oldName);   // so tracks following this one follow the new name
	};

	addAndMakeVisible(channelLabel);

	addAndMakeVisible(spectrogramSpeedSelector);
	spectrogramSpeedSelector.addItem("1x (more time)", 1);
	spectrogramSpeedSelector.addItem("2x", 2);
	spectrogramSpeedSelector.addItem("3x", 3);
	spectrogramSpeedSelector.setSelectedId(2, juce::dontSendNotification);
	spectrogramSpeedSelector.onChange = [this]() { setChannelSpeed(spectrogramSpeedSelector.getSelectedId()); };

	addAndMakeVisible(channelSelector);
	for (int i = 0; i < 64; ++i)
		channelSelector.addItem("Channel " + juce::String(i + 1), i + 1);
	channelSelector.setSelectedId(channelNumber + 1, juce::dontSendNotification);
	channelSelector.onChange = [this]() { setChannelNumber(channelSelector.getSelectedId() - 1); };

	addAndMakeVisible(recordButton);
	recordButton.setClickingTogglesState(true);
	recordButton.onClick = [this]() { toggleRecording(); };

	addAndMakeVisible(armButton);
	armButton.setClickingTogglesState(true);
	armButton.onClick = [this]() { toggleArmed(); };

	addAndMakeVisible(triggerButton);
	triggerButton.setClickingTogglesState(true);
	triggerButton.setEnabled(false);   // until armed
	triggerButton.setTooltip("Start a recording now, pre-roll included, as if this track had heard song. "
	                         "Click again to stop. Tracks that follow this one record with it, and the "
	                         "recording is always kept. The track must be armed.");
	triggerButton.onClick = [this]() { setManualTrigger(triggerButton.getToggleState()); };

	addAndMakeVisible(removeButton);
	removeButton.setTooltip("Remove this track");
	removeButton.onClick = [this]() { if (onRemoveRequested) onRemoveRequested(); };

	// Every control funnels through applyDetectorSettings(), which takes
	// recordingLock - the audio thread reads the detector mid-block.
	auto onSettingChanged = [this]() { applyDetectorSettings(); };

	addAndMakeVisible(triggerLabel);

	addAndMakeVisible(triggerSelector);
	triggerSelector.addItem("Own detector", 1);
	triggerSelector.setSelectedId(1, juce::dontSendNotification);
	triggerSelector.setTooltip("Own detector: this track records when it hears song.\n"
	                           "A track name: this track records whenever that track records - same "
	                           "start and end - and keeps or discards its file with it (e.g. an "
	                           "accelerometer channel following its mic). Arm both.");
	triggerSelector.onChange = [this]()
	{
		setTriggerSource(triggerSelector.getSelectedId() == 1 ? juce::String() : triggerSelector.getText());
	};

	addAndMakeVisible(captureModeLabel);

	addAndMakeVisible(captureModeSelector);
	captureModeSelector.addItem("Song", (int)CaptureMode::Song);
	captureModeSelector.addItem("Song + calls", (int)CaptureMode::SongAndCalls);
	captureModeSelector.setSelectedId((int)CaptureMode::Song, juce::dontSendNotification);
	captureModeSelector.setTooltip("Song: only singing is saved; calls and cage noise are not.\n"
	                               "Song + calls: any vocalisation is saved (e.g. for female boxes); "
	                               "cage noise still is not.");
	captureModeSelector.onChange = [this]()
	{
		// Each mode has its own sensible minimum - one call is ~0.4 s of
		// detected song, a song bout 1.5 s and up.
		minSongSlider.setValue(SongDetector::defaultMinSongSecondsFor(getCaptureMode()), juce::dontSendNotification);
		applyDetectorSettings();
	};

	addAndMakeVisible(ratioLabel);

	addAndMakeVisible(ratioSlider);
	ratioSlider.setRange(SongDetector::MIN_RATIO_THRESHOLD, SongDetector::MAX_RATIO_THRESHOLD, 0.1);
	ratioSlider.setSkewFactorFromMidPoint(2.0);
	ratioSlider.setValue(SongDetector::DEFAULT_RATIO_THRESHOLD, juce::dontSendNotification);
	ratioSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 50, 20);
	ratioSlider.setTooltip("How much more energy per Hz a sound must have at 1.5-8 kHz than below 500 Hz "
	                       "to count as bird. Raise it if hops, flaps or hum get saved; lower it if "
	                       "noisy song syllables are missed.");
	ratioSlider.onValueChange = onSettingChanged;

	addAndMakeVisible(snrMarginLabel);

	addAndMakeVisible(snrMarginSlider);
	snrMarginSlider.setRange(SongDetector::MIN_SNR_MARGIN_DB, SongDetector::MAX_SNR_MARGIN_DB, 1.0);
	snrMarginSlider.setValue(SongDetector::DEFAULT_SNR_MARGIN_DB, juce::dontSendNotification);
	snrMarginSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 50, 20);
	snrMarginSlider.setTextValueSuffix(" dB");
	snrMarginSlider.setTooltip("How far above this box's background hiss the 1.5-8 kHz band must be. "
	                            "Keeps a quiet box's own noise from looking bird-like. "
	                            "Broad plateau - 6 to 15 dB all work.");
	snrMarginSlider.onValueChange = onSettingChanged;

	addAndMakeVisible(minSongLabel);

	addAndMakeVisible(minSongSlider);
	minSongSlider.setRange(0.0, 5.0, 0.05);
	minSongSlider.setValue(SongDetector::SONG_MODE_MIN_SONG_SECONDS, juce::dontSendNotification);
	minSongSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 50, 20);
	minSongSlider.setTextValueSuffix(" s");
	minSongSlider.setTooltip("Seconds of detected song a capture needs to be kept. Shorter ones are "
	                         "deleted when they end (counted as Discarded).");
	minSongSlider.onValueChange = onSettingChanged;

	addAndMakeVisible(preRollLabel);

	addAndMakeVisible(preRollSlider);
	preRollSlider.setRange(0.1, DetectorSettings::MAX_PRE_ROLL, 0.1);
	preRollSlider.setValue(DetectorSettings::DEFAULT_PRE_ROLL, juce::dontSendNotification);
	preRollSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 50, 20);
	preRollSlider.setTextValueSuffix(" s");
	preRollSlider.setTooltip("Audio kept from before the song was first detected. Intro notes come up to "
	                         "a second before the first motif and don't trigger the detector themselves, "
	                         "so keep this above ~1 s to include them.");
	preRollSlider.onValueChange = onSettingChanged;

	addAndMakeVisible(postRollLabel);

	addAndMakeVisible(postRollSlider);
	postRollSlider.setRange(0.2, 5.0, 0.1);
	postRollSlider.setValue(2.0, juce::dontSendNotification);
	postRollSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 50, 20);
	postRollSlider.setTextValueSuffix(" s");
	postRollSlider.setTooltip("A file ends after this long without song. Song resuming within it "
	                          "extends the same file, so a bout with pauses lands in one file.");
	postRollSlider.onValueChange = onSettingChanged;

	addAndMakeVisible(settingsToggleButton);
	settingsToggleButton.setTooltip("Show/hide the detector tuning sliders for this track");
	settingsToggleButton.onClick = [this]() { setSettingsExpanded(!settingsExpanded); };

	addAndMakeVisible(settingsSummaryLabel);
	settingsSummaryLabel.setFont(juce::Font(12.0f));
	settingsSummaryLabel.setColour(juce::Label::textColourId, juce::Colours::grey);
	settingsSummaryLabel.setJustificationType(juce::Justification::centredLeft);

	addAndMakeVisible(levelMeter);

	addAndMakeVisible(spectrogram);

	addAndMakeVisible(statusLabel);
	statusLabel.setJustificationType(juce::Justification::centredLeft);

	addAndMakeVisible(capturesLabel);
	capturesLabel.setJustificationType(juce::Justification::centredRight);
	capturesLabel.setColour(juce::Label::textColourId, juce::Colours::grey);
	capturesLabel.setFont(juce::Font(12.0f));

	// Push initial control values into the detector/display so a freshly created
	// track is consistent even before audio starts.
	applyDetectorSettings();

	// Start collapsed - a page of many tracks shouldn't default to showing
	// every tuning slider for every box.
	setSettingsExpanded(false);
}

Track::~Track()
{
    // Stop any active writing
    {
        const juce::ScopedLock sl(writerLock);
        activeWriter = nullptr;
    }
    threadedWriter.reset();

    microphone.removeListener(this);
}

void Track::paint(juce::Graphics& g)
{
    g.fillAll(getLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId).darker(0.1f));
    g.setColour(juce::Colours::grey);
    g.drawRect(getLocalBounds(), 2);
}

void Track::resized()
{
	auto bounds = getLocalBounds().reduced(5);

	auto topRow = bounds.removeFromTop(30);
	removeButton.setBounds(topRow.removeFromRight(30));
	topRow.removeFromRight(5);
	spectrogramSpeedSelector.setBounds(topRow.removeFromRight(120));
	topRow.removeFromRight(5);
	settingsToggleButton.setBounds(topRow.removeFromRight(100));
	topRow.removeFromRight(5);

	trackNameLabel.setBounds(topRow.removeFromLeft(45));
	trackNameEditor.setBounds(topRow.removeFromLeft(100));
	topRow.removeFromLeft(5);

	channelLabel.setBounds(topRow.removeFromLeft(50));
	channelSelector.setBounds(topRow.removeFromLeft(100));

	topRow.removeFromLeft(10);
	recordButton.setBounds(topRow.removeFromLeft(60));
	topRow.removeFromLeft(5);
	armButton.setBounds(topRow.removeFromLeft(50));
	topRow.removeFromLeft(5);
	triggerButton.setBounds(topRow.removeFromLeft(65));

	bounds.removeFromTop(5);

	if (settingsExpanded)
	{
		auto triggerRow = bounds.removeFromTop(25);
		triggerLabel.setBounds(triggerRow.removeFromLeft(60));
		triggerSelector.setBounds(triggerRow.removeFromLeft(200));

		bounds.removeFromTop(5);
		auto detectorRow = bounds.removeFromTop(25);
		captureModeLabel.setBounds(detectorRow.removeFromLeft(60));
		captureModeSelector.setBounds(detectorRow.removeFromLeft(120));
		detectorRow.removeFromLeft(10);
		ratioLabel.setBounds(detectorRow.removeFromLeft(70));
		ratioSlider.setBounds(detectorRow.removeFromLeft(150));
		detectorRow.removeFromLeft(10);
		snrMarginLabel.setBounds(detectorRow.removeFromLeft(85));
		snrMarginSlider.setBounds(detectorRow.removeFromLeft(150));

		bounds.removeFromTop(5);
		auto captureRow = bounds.removeFromTop(25);
		minSongLabel.setBounds(captureRow.removeFromLeft(60));
		minSongSlider.setBounds(captureRow.removeFromLeft(120));
		captureRow.removeFromLeft(10);
		preRollLabel.setBounds(captureRow.removeFromLeft(70));
		preRollSlider.setBounds(captureRow.removeFromLeft(150));
		captureRow.removeFromLeft(10);
		postRollLabel.setBounds(captureRow.removeFromLeft(85));
		postRollSlider.setBounds(captureRow.removeFromLeft(150));

		bounds.removeFromTop(5);
	}
	else
	{
		auto summaryRow = bounds.removeFromTop(20);
		settingsSummaryLabel.setBounds(summaryRow);

		bounds.removeFromTop(5);
	}

	auto statusRow = bounds.removeFromTop(25);
	capturesLabel.setBounds(statusRow.removeFromRight(260));
	statusLabel.setBounds(statusRow);

	bounds.removeFromTop(5);

	// Level meter on left side
	levelMeter.setBounds(bounds.removeFromLeft(40));
	bounds.removeFromLeft(5);

	spectrogram.setBounds(bounds);
}

void Track::setChannelNumber(int newChannel)
{
    if (newChannel != channelNumber && newChannel >= 0 && newChannel < 64)
    {
        microphone.removeListener(this);
        channelNumber = newChannel;
        microphone.addListener(this, channelNumber);
        channelSelector.setSelectedId(channelNumber + 1, juce::dontSendNotification);

        // Reset spectrogram to clear old channel data
        spectrogram.reset();
    }
}

void Track::setChannelSpeed(int newSpeed)
{
    spectrogram.setTimeStretch(newSpeed);
}

CaptureMode Track::getCaptureMode() const
{
    return captureModeSelector.getSelectedId() == (int)CaptureMode::SongAndCalls ? CaptureMode::SongAndCalls
                                                                                  : CaptureMode::Song;
}

Track::DetectorSettings Track::getDetectorSettings() const
{
    DetectorSettings s;
    s.captureMode = getCaptureMode();
    s.ratioThreshold = (float)ratioSlider.getValue();
    s.snrMargin = (float)snrMarginSlider.getValue();
    s.minSongSeconds = (float)minSongSlider.getValue();
    s.preRoll = (float)preRollSlider.getValue();
    s.postRoll = (float)postRollSlider.getValue();
    return s;
}

void Track::setDetectorSettings(const DetectorSettings& s)
{
    captureModeSelector.setSelectedId((int)s.captureMode, juce::dontSendNotification);
    ratioSlider.setValue(s.ratioThreshold, juce::dontSendNotification);
    snrMarginSlider.setValue(s.snrMargin, juce::dontSendNotification);
    minSongSlider.setValue(s.minSongSeconds, juce::dontSendNotification);
    preRollSlider.setValue(s.preRoll, juce::dontSendNotification);
    postRollSlider.setValue(s.postRoll, juce::dontSendNotification);
    applyDetectorSettings();
}

void Track::setTriggerSource(const juce::String& leaderName)
{
    // A track can't follow itself.
    triggerSource = leaderName == trackName ? juce::String() : leaderName;
    updateTriggerUi();

    if (onTriggerSourceChanged)
        onTriggerSourceChanged();   // the owner resolves the name and calls setLeader()
}

void Track::setLeader(Track* newLeader)
{
    bool endedCapture = false;
    CaptureEnd ended;
    {
        // Holding the lock means the audio callback isn't mid-way through
        // reading the old leader, so the caller may delete it once this returns.
        juce::ScopedLock lock(recordingLock);
        if (leader.load() == newLeader)
            return;

        // A capture belongs to whatever started it; switching source ends it.
        if (capturing)
        {
            ended = endCapture(true, captureSongSamples / juce::jmax(1.0, currentSampleRate));
            endedCapture = true;
        }
        leader.store(newLeader, std::memory_order_release);
        followedCaptureId = 0;   // join the new leader's capture if one is running
    }

    if (endedCapture)
        finishCapture(ended.keep, ended.duration, ended.song, ended.pre, ended.incomplete, ended.manual);

    updateSettingsSummary();
    if (armed)
        statusLabel.setText(isFollowing() ? "Armed - following " + triggerSource + "..." : "Armed - listening...",
                            juce::dontSendNotification);
}

void Track::setTriggerChoices(const juce::StringArray& otherTrackNames)
{
    triggerSelector.clear(juce::dontSendNotification);
    triggerSelector.addItem("Own detector", 1);

    juce::StringArray names(otherTrackNames);
    // Keep a source that isn't currently a track (removed, or not loaded yet)
    // selectable rather than silently dropping the setting.
    if (isFollowing() && !names.contains(triggerSource))
        names.add(triggerSource);

    for (int i = 0; i < names.size(); ++i)
        triggerSelector.addItem(names[i], i + 2);

    updateTriggerUi();
}

void Track::updateTriggerUi()
{
    int id = 1;
    for (int i = 0; i < triggerSelector.getNumItems(); ++i)
        if (isFollowing() && triggerSelector.getItemText(i) == triggerSource)
            id = triggerSelector.getItemId(i);
    if (isFollowing() && id == 1)
    {
        triggerSelector.addItem(triggerSource, triggerSelector.getNumItems() + 1);
        id = triggerSelector.getNumItems();
    }
    triggerSelector.setSelectedId(id, juce::dontSendNotification);

    // The detector's settings don't apply while following; pre/post-roll don't
    // either, since start and end come from the leader.
    const bool own = !isFollowing();
    setManualTrigger(getManualTrigger());   // a follower can't be triggered by hand
    for (juce::Component* c : { (juce::Component*)&captureModeSelector, (juce::Component*)&ratioSlider,
                                (juce::Component*)&snrMarginSlider, (juce::Component*)&minSongSlider,
                                (juce::Component*)&preRollSlider, (juce::Component*)&postRollSlider })
        c->setEnabled(own);

    updateSettingsSummary();
}

void Track::applyDetectorSettings()
{
    // The audio thread reads the detector and the pre-roll buffers mid-block,
    // so the whole push happens under recordingLock. microphoneStarted() already
    // holds it when it calls here - juce::CriticalSection is recursive.
    juce::ScopedLock lock(recordingLock);

    const auto s = getDetectorSettings();
    songDetector.setCaptureMode(s.captureMode);
    songDetector.setRatioThreshold(s.ratioThreshold);
    songDetector.setSnrMarginDb(s.snrMargin);

    if (currentSampleRate > 0.0)
    {
        postRollSamples = (int)(s.postRoll * currentSampleRate);
        minSongSamples = (int)(s.minSongSeconds * currentSampleRate);
    }

    // The ring is sized for the largest pre-roll (see recreatePreRollBuffers),
    // so a new value applies to the next capture with no resize.
    preRollDuration = s.preRoll;

    updateSettingsSummary();
}

void Track::recreatePreRollBuffers()
{
    if (currentSampleRate <= 0.0)
        return;

    // The detector recognises song up to getMaxDecisionLatencySeconds() after it
    // started (it needs a share of its window to be song-like first), so the
    // ring holds that much on top of the pre-roll - the back-dating would
    // otherwise reach for audio already overwritten. Plus one block, because a
    // capture's snapshot includes the block it was detected in.
    //
    // Sized for the LARGEST pre-roll, not this track's: a follower copies its
    // leader's snapshot length, whatever the leader's pre-roll is, and the
    // pre-roll slider can then change without discarding history. ~4 s of
    // mono float per track.
    int preRollSamples = (int)(currentSampleRate * DetectorSettings::MAX_PRE_ROLL);
    int backdateSamples = (int)(currentSampleRate * songDetector.getMaxDecisionLatencySeconds());
    int bufferSize = preRollSamples + backdateSamples + juce::jmax(currentBlockSize, 512);
    preRollBuffer.setSize(1, bufferSize);
    preRollBuffer.clear();

    // Ordered buffer holds the snapshot plus whatever arrives while the file is
    // still being created on the message thread.
    int fileCreationHeadroom = (int)(currentSampleRate * preFileHeadroomSeconds);
    orderedPreRollBuffer.setSize(1, bufferSize + fileCreationHeadroom);
    orderedPreRollBuffer.clear();

    preRollBufferIndex = 0;
    preRollValidSamples = 0;  // buffers were just cleared - nothing valid in them yet
}

void Track::snapshotPreRoll(int wantSamples)
{
    const int ringSize = preRollBuffer.getNumSamples();
    if (ringSize <= 0)
    {
        preRollPendingSamples = 0;
        return;
    }

    wantSamples = juce::jlimit(0, ringSize, wantSamples);
    if (wantSamples == 0)
    {
        preRollPendingSamples = 0;
        return;
    }

    // preRollBufferIndex is the next slot to be written, i.e. the OLDEST sample.
    // Walk back `wantSamples` from there to find where the copy should start,
    // then unwrap the ring into chronological order.
    int start = preRollBufferIndex - wantSamples;
    if (start < 0)
        start += ringSize;

    const int firstChunk = juce::jmin(wantSamples, ringSize - start);
    orderedPreRollBuffer.copyFrom(0, 0, preRollBuffer, 0, start, firstChunk);

    if (firstChunk < wantSamples)
        orderedPreRollBuffer.copyFrom(0, firstChunk, preRollBuffer, 0, 0, wantSamples - firstChunk);

    preRollPendingSamples = wantSamples;
}

void Track::setSettingsExpanded(bool expanded)
{
    settingsExpanded = expanded;
    settingsToggleButton.setButtonText(expanded ? "Hide Settings" : "Show Settings");

    for (juce::Component* c : { (juce::Component*)&triggerLabel, (juce::Component*)&triggerSelector,
                                (juce::Component*)&captureModeLabel, (juce::Component*)&captureModeSelector,
                                (juce::Component*)&ratioLabel, (juce::Component*)&ratioSlider,
                                (juce::Component*)&snrMarginLabel, (juce::Component*)&snrMarginSlider,
                                (juce::Component*)&minSongLabel, (juce::Component*)&minSongSlider,
                                (juce::Component*)&preRollLabel, (juce::Component*)&preRollSlider,
                                (juce::Component*)&postRollLabel, (juce::Component*)&postRollSlider })
        c->setVisible(expanded);
    settingsSummaryLabel.setVisible(!expanded);

    resized();

    if (onHeightChanged)
        onHeightChanged();
}

void Track::updateSettingsSummary()
{
    const auto s = getDetectorSettings();
    juce::String summary;

    if (isFollowing())
    {
        // The detector settings don't apply while following - only the leader's do.
        summary << "Follows " << triggerSource << (getLeader() == nullptr ? " (no such track)" : "")
                << "  |  recording starts, ends and is kept with it";
        settingsSummaryLabel.setText(summary, juce::dontSendNotification);
        return;
    }

    summary << (s.captureMode == CaptureMode::Song ? "Song" : "Song + calls")
            << "  |  Bird ratio " << juce::String(s.ratioThreshold, 1)
            << "  |  Margin " << juce::String(s.snrMargin, 0) << " dB"
            << "  |  Min song " << juce::String(s.minSongSeconds, 2) << "s"
            << "  |  Pre-roll " << juce::String(s.preRoll, 1) << "s"
            << "  |  Post-roll " << juce::String(s.postRoll, 1) << "s";
    settingsSummaryLabel.setText(summary, juce::dontSendNotification);
}

void Track::finishCapture(bool keep, double durationSeconds, double songSeconds, double preRollSeconds,
                          bool incomplete, bool manual)
{
    stopRecordingToFile(); // blocking flush, so the file is complete before it is indexed or deleted

    const auto file = captureFile;
    captureFile = juce::File();
    auto t = juce::Time::getCurrentTime();

    if (keep && !incomplete && file.existsAsFile())
    {
        ++savedCount;

        // One index per day folder: <Output>/<Track>/<YYYYMMDD>/songs.csv, next
        // to the hour folders it lists. The WAVs remain the record of truth;
        // this just saves opening each one to learn what it holds.
        auto dayFolder = file.getParentDirectory().getParentDirectory();
        auto index = dayFolder.getChildFile("songs.csv");
        const bool isNew = !index.existsAsFile();
        if (juce::FileOutputStream out(index); out.openedOk())
        {
            if (isNew)
                out << "file,start,duration_s,song_s,pre_roll_s,mode,bird_ratio,level_margin_db\n";
            const auto s = getDetectorSettings();
            // A follower's song_s is its leader's, and its mode names the leader.
            const juce::String mode = isFollowing() ? "follows " + triggerSource
                                    : manual ? juce::String("manual")
                                    : (s.captureMode == CaptureMode::Song ? "song" : "song+calls");
            out << file.getRelativePathFrom(dayFolder).replaceCharacter('\\', '/') << ','
                << captureStartTime.formatted("%Y-%m-%d %H:%M:%S")
                << juce::String::formatted(".%03d", captureStartTime.getMilliseconds()) << ','
                << juce::String(durationSeconds, 3) << ',' << juce::String(songSeconds, 3) << ','
                << juce::String(preRollSeconds, 3) << ','
                << mode << ','
                << juce::String(s.ratioThreshold, 2) << ',' << juce::String(s.snrMargin, 1) << '\n';
        }
        else
        {
            juce::Logger::writeToLog("Track '" + trackName + "': cannot write " + index.getFullPathName());
        }

        statusLabel.setText("Saved " + juce::String(durationSeconds, 1) + "s ("
                            + juce::String(songSeconds, 1) + "s song)  -  listening...",
                            juce::dontSendNotification);
        juce::Logger::writeToLog("Track '" + trackName + "' saved " + file.getFileName()
                                 + "  duration=" + juce::String(durationSeconds, 2)
                                 + "s song=" + juce::String(songSeconds, 2) + "s");
    }
    else
    {
        ++discardedCount;
        if (file.existsAsFile())
            file.deleteFile();

        const juce::String why = incomplete || (keep && !file.existsAsFile()) ? "file could not be written"
                                 : isFollowing() ? triggerSource + " discarded its capture"
                                                 : "under min song";
        statusLabel.setText("Discarded " + juce::String(songSeconds, 2) + "s of song (" + why + ")  -  listening...",
                            juce::dontSendNotification);
        if (incomplete)
            juce::Logger::writeToLog("Track '" + trackName + "': capture discarded - the file was never ready");
    }

    capturesLabel.setText("Saved: " + juce::String(savedCount) + "   Discarded: " + juce::String(discardedCount)
                          + "  (last " + t.formatted("%H:%M:%S") + ")",
                          juce::dontSendNotification);

}

void Track::toggleRecording()
{
    if (recording)
    {
        // Stop manual recording
        double duration = 0.0;
        {
            juce::ScopedLock lock(recordingLock);
            duration = currentSampleRate > 0.0 ? recordedSamples / currentSampleRate : 0.0;
            recording = false;
            recordedSamples = 0;
        }

        stopRecordingToFile(); // blocking flush - done outside recordingLock
        captureFile = juce::File();

        recordButton.setToggleState(false, juce::dontSendNotification);
        recordButton.setButtonText("Record");
        recordButton.setColour(juce::TextButton::buttonColourId,
                               getLookAndFeel().findColour(juce::TextButton::buttonColourId));
        statusLabel.setText("Recorded " + juce::String(duration, 2) + " seconds",
                           juce::dontSendNotification);
    }
    else
    {
        // Manual and triggered recording share the one writer, so a manual
        // recording takes over from the detector rather than racing it.
        if (armed)
            setArmed(false);

        juce::ScopedLock lock(recordingLock);

        if (currentSampleRate > 0.0)
        {
            startRecordingToFile();

            recordedSamples = 0;
            recording = true;

            recordButton.setToggleState(true, juce::dontSendNotification);
            recordButton.setButtonText("Stop");
            recordButton.setColour(juce::TextButton::buttonColourId, juce::Colours::red);

            statusLabel.setText("Recording...", juce::dontSendNotification);
        }
        else
        {
            recordButton.setToggleState(false, juce::dontSendNotification);
        }
    }
}

void Track::toggleArmed()
{
    setArmed(!armed);
}

void Track::setArmed(bool shouldArm)
{
    if (shouldArm == armed)
        return;

    if (shouldArm && recording)
        toggleRecording(); // finish the manual recording first - they share the writer

    bool endedCapture = false;
    CaptureEnd ended;

    {
        juce::ScopedLock lock(recordingLock);

        armed = shouldArm;

        if (armed)
        {
            capturing = false;
            preRollPending = false;
            preRollPendingSamples = 0;
            overrunReported = false;
            manualWasOn = false;

            recreatePreRollBuffers();
            songDetector.clear();
        }
        else if (capturing)
        {
            // Disarming mid-capture keeps what was recorded if it qualifies, the
            // same as if the post-roll had run out. A follower has no verdict of
            // its own yet, so it keeps what it has.
            ended = endCapture(isFollowing() || captureManual || captureSongSamples >= minSongSamples,
                               captureSongSamples / currentSampleRate);
            endedCapture = true;
        }
    }

    // Synchronously, not via callAsync: toggleRecording() disarms and then opens
    // its own writer, which a late finishCapture would close.
    if (endedCapture)
        finishCapture(ended.keep, ended.duration, ended.song, ended.pre, ended.incomplete, ended.manual);

    setManualTrigger(false);   // arming starts clean; disarming ended any manual recording above

    // UI (called on the message thread)
    armButton.setToggleState(armed, juce::dontSendNotification);
    armButton.setColour(juce::TextButton::buttonColourId,
                        armed ? juce::Colours::orange
                              : getLookAndFeel().findColour(juce::TextButton::buttonColourId));
    statusLabel.setText(!armed ? "Ready"
                        : isFollowing() ? "Armed - following " + triggerSource + "..."
                                        : "Armed - listening...",
                        juce::dontSendNotification);
}

void Track::setManualTrigger(bool on)
{
    // Only an armed track on its own detector can be triggered: a follower's
    // recordings belong to its leader.
    on = on && armed && !isFollowing();
    manualTrigger.store(on, std::memory_order_relaxed);

    triggerButton.setToggleState(on, juce::dontSendNotification);
    triggerButton.setButtonText(on ? "Stop" : "Trigger");
    triggerButton.setColour(juce::TextButton::buttonOnColourId, juce::Colours::red);
    triggerButton.setEnabled(armed && !isFollowing());
}

void Track::stopEverything()
{
    if (armed)
        setArmed(false);
    if (recording)
        toggleRecording();
}

void Track::audioDataReceived(int channelNum, const float* samples, int numSamples)
{
    // Calculate RMS level efficiently using squared values
    float sumSquares = 0.0f;
    for (int i = 0; i < numSamples; ++i)
        sumSquares += samples[i] * samples[i];
    float rms = numSamples > 0 ? std::sqrt(sumSquares / numSamples) : 0.0f;

    // Update level meter (lock-free)
    levelMeter.setLevel(rms);

    // Feed samples to spectrogram (lock-free FIFO)
    for (int i = 0; i < numSamples; ++i)
        spectrogram.pushNextSampleIntoFifo(samples[i]);

    // Try to acquire lock, but skip recording if contended
    juce::ScopedTryLock tryLock(recordingLock);
    if (!tryLock.isLocked())
        return; // Skip this buffer if we can't get lock immediately

    // Armed mode - song-triggered recording (FeedbackPlease's SongFileWriter
    // model): a file starts when song starts, with the pre-roll and however long
    // the detector took to be sure in front, and runs until song has been off
    // for the post-roll. Song resuming within the post-roll extends the same
    // file. Whether the file is KEPT is decided when it ends, by how much song
    // it actually held - there is no confirmation phase and no cooldown.
    if (armed)
    {
        // The ring runs continuously, captures included, so a song that starts
        // right after a file ends still gets its full pre-roll.
        if (preRollBuffer.getNumSamples() > 0)
        {
            int bufferSize = preRollBuffer.getNumSamples();
            for (int i = 0; i < numSamples; ++i)
            {
                preRollBuffer.setSample(0, preRollBufferIndex, samples[i]);
                preRollBufferIndex = (preRollBufferIndex + 1) % bufferSize;
            }
            preRollValidSamples = juce::jmin(bufferSize, preRollValidSamples + numSamples);
        }

        if (Track* lead = leader.load(std::memory_order_acquire))
            followLeader(*lead, samples, numSamples);
        else if (isFollowing())
            loseLeader(samples, numSamples);
        else
            followDetector(samples, numSamples);
    }
    // Manual recording mode
    else if (recording)
    {
        const juce::ScopedLock wl(writerLock);
        auto* writer = activeWriter.load(std::memory_order_acquire);
        if (writer != nullptr)
        {
            const float* channelData[1] = { samples };
            writer->write(channelData, numSamples);
            recordedSamples += numSamples;
        }
    }
}

//==============================================================================
// Capture helpers (audio thread, under recordingLock)

void Track::followDetector(const float* samples, int numSamples)
{
    songDetector.processBuffer(samples, numSamples);
    songDetector.consumeDetection();   // the level below is what drives recording
    const bool song = songDetector.isSongActive();

    // The Trigger button holds a capture open exactly like song does, with two
    // differences: it starts at once (nothing to back-date), and a capture it
    // touched is always kept, whatever the detector heard.
    const bool manual = manualTrigger.load(std::memory_order_relaxed);
    const bool manualReleased = manualWasOn && !manual;
    manualWasOn = manual;

    if (!capturing && (song || manual))
    {
        // Reach back past the pre-roll by however long the detector took to
        // recognise the song, plus this block (already in the ring) so nothing
        // between detection and the file is lost.
        const int songSoFar = (song ? songDetector.getSongStartDelaySamples() : 0) + numSamples;
        beginCapture((int)(currentSampleRate * preRollDuration) + songSoFar, songSoFar, manual && !song);
    }
    else if (capturing)
    {
        writeCaptureBlock(samples, numSamples);
    }

    if (capturing)
    {
        if (manual)
            captureManual = true;
        if (song)
            captureSongSamples += numSamples;

        if (song || manual)
            samplesSinceSong = 0;
        else
            samplesSinceSong += numSamples;

        // Releasing the button ends the recording there and then (unless the
        // bird is singing, in which case it carries on as a normal capture and
        // runs out its post-roll).
        if (samplesSinceSong >= postRollSamples || (manualReleased && !song))
            postFinish(endCapture(captureManual || captureSongSamples >= minSongSamples,
                                  captureSongSamples / currentSampleRate));
    }

    // Live overlay: the song fraction against the mode's threshold, shaded
    // yellow while a capture is short of min song and green once it will be
    // kept - so what the box is about to save is visible as it happens.
    const int detectorStateForDisplay = !capturing ? 0
                                        : (captureManual || captureSongSamples >= minSongSamples ? 2 : 1);
    spectrogram.updateDetectorState(songDetector.getFraction(), songDetector.getSongFraction(),
                                    detectorStateForDisplay);
}

void Track::followLeader(Track& lead, const float* samples, int numSamples)
{
    // The leader publishes each capture's id, how much history it started with,
    // and, once it ends, its verdict - all from the same audio callback, so a
    // follower lags its leader by at most one block. Mirroring the leader's
    // snapshot length makes the two files start at the same moment.
    const int id = lead.publishedCaptureId.load(std::memory_order_acquire);

    if (!capturing && id != followedCaptureId && lead.publishedCapturing.load(std::memory_order_acquire))
    {
        followedCaptureId = id;
        const int snapshot = lead.publishedSnapshotSamples.load(std::memory_order_relaxed) + numSamples;
        const int leaderPre = lead.publishedPreRollSamples.load(std::memory_order_relaxed);
        beginCapture(snapshot, snapshot - leaderPre);   // same pre-roll figure as the leader's file
    }
    else if (capturing)
    {
        writeCaptureBlock(samples, numSamples);

        if (lead.publishedEndedId.load(std::memory_order_acquire) == followedCaptureId)
            postFinish(endCapture(lead.publishedEndedKept.load(std::memory_order_relaxed),
                                  lead.publishedEndedSongSeconds.load(std::memory_order_relaxed)));
    }

    spectrogram.updateDetectorState(0.0f, 0.0f, capturing ? 2 : 0);
}

void Track::loseLeader(const float* samples, int numSamples)
{
    // Following a track that isn't there (removed, renamed away, or not loaded):
    // finish anything in progress, keeping it, and stay idle rather than fall
    // back to a detector the user switched off.
    if (capturing)
    {
        writeCaptureBlock(samples, numSamples);
        postFinish(endCapture(true, 0.0));
    }
    spectrogram.updateDetectorState(0.0f, 0.0f, 0);
}

void Track::beginCapture(int wantSamples, int songSoFarSamples, bool manualStart)
{
    // Never reaches past what has been written since arming.
    capturing = true;
    captureManual = manualStart;
    overrunReported = false;
    snapshotPreRoll(juce::jmin(wantSamples, preRollValidSamples));
    preRollPending = preRollPendingSamples > 0;
    captureSamples = preRollPendingSamples;
    capturePreRollSamples = juce::jmax(0, preRollPendingSamples - songSoFarSamples);  // audio before the trigger
    captureSongSamples = 0;
    samplesSinceSong = 0;

    // For tracks following this one.
    publishedSnapshotSamples.store(preRollPendingSamples, std::memory_order_relaxed);
    publishedPreRollSamples.store(capturePreRollSamples, std::memory_order_relaxed);
    publishedCapturing.store(true, std::memory_order_relaxed);
    publishedCaptureId.fetch_add(1, std::memory_order_release);

    const int generation = ++captureGeneration;
    const double bufferedSeconds = preRollPendingSamples / currentSampleRate;
    const juce::String status = isFollowing() ? "Following " + triggerSource + " - recording..."
                                : manualStart ? juce::String("Manual trigger - recording...")
                                              : juce::String("Song - recording...");
    juce::Component::SafePointer<Track> safeThis(this);
    juce::MessageManager::callAsync([safeThis, bufferedSeconds, generation, status]()
    {
        if (auto* self = safeThis.getComponent())
        {
            if (self->captureGeneration.load() != generation)
                return;   // already ended (or disarmed) - finishCapture reports it

            self->startRecordingToFile(bufferedSeconds);
            self->statusLabel.setText(status, juce::dontSendNotification);
        }
    });
}

void Track::writeCaptureBlock(const float* samples, int numSamples)
{
    bool wroteToFile = false;
    {
        const juce::ScopedLock wl(writerLock);
        auto* writer = activeWriter.load(std::memory_order_acquire);
        if (writer != nullptr)
        {
            // Write pending pre-roll first (once file is ready)
            if (preRollPending)
            {
                const float* preData[1] = { orderedPreRollBuffer.getReadPointer(0) };
                writer->write(preData, preRollPendingSamples);
                preRollPending = false;
                preRollPendingSamples = 0;
                overrunReported = false;
            }

            const float* channelData[1] = { samples };
            writer->write(channelData, numSamples);
            wroteToFile = true;
        }
    }

    if (!wroteToFile)
    {
        // File creation still pending - keep the audio in the bounded ordered
        // buffer (no allocation on the audio thread). If it fills, we drop
        // rather than block/allocate.
        if (preRollPendingSamples + numSamples <= orderedPreRollBuffer.getNumSamples())
        {
            orderedPreRollBuffer.copyFrom(0, preRollPendingSamples, samples, numSamples);
            preRollPendingSamples += numSamples;
            preRollPending = true;
        }
        else if (!overrunReported)
        {
            overrunReported = true;
            DBG("Track " + juce::String(channelNumber) + " pre-file buffer full - dropping until writer ready");
        }
    }

    captureSamples += numSamples;
}

Track::CaptureEnd Track::endCapture(bool keep, double songSeconds)
{
    capturing = false;
    ++captureGeneration;

    CaptureEnd e;
    // The writer never became ready, so the file is missing its start - don't
    // index a broken file.
    e.incomplete = preRollPending;
    e.manual = captureManual;
    e.keep = keep;
    e.duration = captureSamples / currentSampleRate;
    e.song = songSeconds;
    e.pre = capturePreRollSamples / currentSampleRate;
    preRollPending = false;
    preRollPendingSamples = 0;

    // Followers mirror the verdict, so a pair of files is kept or dropped together.
    publishedEndedKept.store(keep && !e.incomplete, std::memory_order_relaxed);
    publishedEndedSongSeconds.store((float)songSeconds, std::memory_order_relaxed);
    publishedCapturing.store(false, std::memory_order_relaxed);
    publishedEndedId.store(publishedCaptureId.load(std::memory_order_relaxed), std::memory_order_release);
    return e;
}

void Track::postFinish(const CaptureEnd& e)
{
    juce::Component::SafePointer<Track> safeThis(this);
    juce::MessageManager::callAsync([safeThis, e]()
    {
        if (auto* self = safeThis.getComponent())
            self->finishCapture(e.keep, e.duration, e.song, e.pre, e.incomplete, e.manual);
    });
}

//==============================================================================
void Track::microphoneStarted(double sampleRate, int blockSize)
{
    juce::ScopedLock lock(recordingLock);
    currentSampleRate = sampleRate;
    currentBlockSize = blockSize;

    // Configure the detector for this sample rate, then push all UI values in
    // (this is what makes loaded/persisted detector settings actually take effect).
    songDetector.setSamplingRate(sampleRate);
    applyDetectorSettings();

    // Update spectrogram with sample rate for frequency range calculation
    spectrogram.setSampleRate(sampleRate);

    recreatePreRollBuffers();

    juce::MessageManager::callAsync([this]()
    {
        statusLabel.setText("Ready (" + juce::String(currentSampleRate / 1000.0, 1) + " kHz)",
                           juce::dontSendNotification);
    });
}

void Track::microphoneStopped()
{
    bool wasRecording = false;
    bool endedCapture = false;
    CaptureEnd ended;
    {
        juce::ScopedLock lock(recordingLock);
        wasRecording = recording;
        recording = false;

        if (capturing)
        {
            ended = endCapture(isFollowing() || captureManual || captureSongSamples >= minSongSamples,
                               captureSongSamples / currentSampleRate);
            endedCapture = true;
        }
    }

    // Close the file on the message thread so all writer teardown stays serialized there.
    juce::MessageManager::callAsync([this, wasRecording, endedCapture, ended]()
    {
        if (endedCapture)
            finishCapture(ended.keep, ended.duration, ended.song, ended.pre, ended.incomplete, ended.manual);
        else
            stopRecordingToFile();

        if (wasRecording)
        {
            recordButton.setToggleState(false, juce::dontSendNotification);
            recordButton.setButtonText("Record");
            recordButton.setColour(juce::TextButton::buttonColourId,
                                   getLookAndFeel().findColour(juce::TextButton::buttonColourId));
            statusLabel.setText("Audio device stopped", juce::dontSendNotification);
        }
    });
}

void Track::microphoneError(const juce::String& errorMessage)
{
    juce::Logger::writeToLog("Track '" + trackName + "' error: " + errorMessage);

    bool wasActive = false;
    {
        juce::ScopedLock lock(recordingLock);
        wasActive = recording || armed;
        recording = false;
        armed = false;
        if (capturing)
            endCapture(false, 0.0);   // tells followers too; the partial file is left as is
        preRollPending = false;
        preRollPendingSamples = 0;
    }

    if (wasActive)
    {
        juce::MessageManager::callAsync([this, errorMessage]()
        {
            stopRecordingToFile();

            recordButton.setToggleState(false, juce::dontSendNotification);
            recordButton.setButtonText("Record");
            recordButton.setColour(juce::TextButton::buttonColourId,
                                   getLookAndFeel().findColour(juce::TextButton::buttonColourId));

            armButton.setToggleState(false, juce::dontSendNotification);
            setManualTrigger(false);
            armButton.setColour(juce::TextButton::buttonColourId,
                               getLookAndFeel().findColour(juce::TextButton::buttonColourId));

            statusLabel.setText("ERROR: " + errorMessage, juce::dontSendNotification);
            statusLabel.setColour(juce::Label::textColourId, juce::Colours::red);

            // Flash the status label back to normal after a few seconds
            juce::Timer::callAfterDelay(3000, [this]()
            {
                statusLabel.setColour(juce::Label::textColourId,
                                     getLookAndFeel().findColour(juce::Label::textColourId));
                statusLabel.setText("Ready", juce::dontSendNotification);
            });
        });
    }
}

void Track::startRecordingToFile(double secondsAlreadyBuffered)
{
    if (currentSampleRate <= 0.0)
        return;

    if (!recordingFolder.exists())
    {
        juce::Logger::writeToLog("Track '" + trackName + "': recording folder not set - cannot start recording");
        return;
    }

    // Named for the file's first sample, which for a triggered capture is the
    // start of the pre-roll rather than the moment song was recognised.
    auto now = juce::Time::getCurrentTime() - juce::RelativeTime::seconds(secondsAlreadyBuffered);
    captureStartTime = now;

    // Create folder structure: <Output>/TrackName/YYYYMMDD/HH/
    auto dayFolder = now.formatted("%Y%m%d");
    auto hourFolder = now.formatted("%H");

    auto saveFolder = recordingFolder
        .getChildFile(trackName)
        .getChildFile(dayFolder)
        .getChildFile(hourFolder);

    saveFolder.createDirectory();

    // Filename: TrackName_YYYYMMDD_HHMMSS_mmm.wav (millisecond precision avoids
    // collisions when two captures start within the same second).
    auto timestamp = now.formatted("%Y%m%d_%H%M%S") + juce::String::formatted("_%03d", now.getMilliseconds());
    auto filename = trackName + "_" + timestamp + ".wav";

    // Never overwrite an existing file - pick a non-clashing sibling if needed.
    auto outputFile = saveFolder.getChildFile(filename).getNonexistentSibling();

    // Create output stream
    if (auto fileStream = outputFile.createOutputStream())
    {
        juce::WavAudioFormat wavFormat;

        // Create writer
        if (auto writer = wavFormat.createWriterFor(fileStream.get(),
                                                     currentSampleRate,
                                                     1, // mono
                                                     24, // 24-bit
                                                     {},
                                                     0))
        {
            fileStream.release(); // Writer now owns the stream

            // Threaded writer with a generous FIFO (~10s) so bursts never block the
            // audio thread or overrun before the disk catches up.
            int fifoSamples = (int)(currentSampleRate * 10.0);
            threadedWriter.reset(new juce::AudioFormatWriter::ThreadedWriter(writer, backgroundThread, fifoSamples));
            captureFile = outputFile;

            // Activate the writer
            const juce::ScopedLock sl(writerLock);
            activeWriter = threadedWriter.get();

            juce::Logger::writeToLog("Track '" + trackName + "' recording -> " + outputFile.getFullPathName());
        }
        else
        {
            juce::Logger::writeToLog("Track '" + trackName + "': failed to create WAV writer");
        }
    }
    else
    {
        juce::Logger::writeToLog("Track '" + trackName + "': failed to create output stream for "
                                 + outputFile.getFullPathName());
    }
}

void Track::stopRecordingToFile()
{
    // Clear the active writer pointer under the lock (audio thread will stop using it)
    {
        const juce::ScopedLock sl(writerLock);
        activeWriter = nullptr;
    }

    // Now delete the writer (flushes remaining data to disk on background thread).
    // Done outside writerLock so a brief flush can't block the audio thread.
    threadedWriter.reset();
}
