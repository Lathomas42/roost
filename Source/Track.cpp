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
	trackNameEditor.onTextChange = [this]() { trackName = trackNameEditor.getText(); };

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

	addAndMakeVisible(removeButton);
	removeButton.setTooltip("Remove this track");
	removeButton.onClick = [this]() { if (onRemoveRequested) onRemoveRequested(); };

	addAndMakeVisible(thresholdLabel);

	addAndMakeVisible(thresholdSlider);
	thresholdSlider.setRange(0.0, 1.0, 0.01);
	thresholdSlider.setValue(0.1);
	thresholdSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 50, 20);
	// The slider handlers go through the set*Value() setters rather than poking
	// soundDetector directly: those take recordingLock, which the audio thread's
	// reads of the detector (and setDetectionWindow's ring-buffer realloc) require.
	thresholdSlider.onValueChange = [this]()
	{
		setThresholdValue((float)thresholdSlider.getValue());
		updateSettingsSummary();
	};

	addAndMakeVisible(preRollLabel);

	addAndMakeVisible(preRollSlider);
	preRollSlider.setRange(0.1, 2.0, 0.1);
	preRollSlider.setValue(0.5);
	preRollSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 50, 20);
	preRollSlider.setTextValueSuffix(" s");
	preRollSlider.onValueChange = [this]()
	{
		setPreRollDuration((float)preRollSlider.getValue());
		updateSettingsSummary();
	};

	addAndMakeVisible(detectionWindowLabel);

	addAndMakeVisible(detectionWindowSlider);
	detectionWindowSlider.setRange(0.05, 0.5, 0.01);
	detectionWindowSlider.setValue(SoundDetector::DEFAULT_DETECTION_WINDOW);
	detectionWindowSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 50, 20);
	detectionWindowSlider.setTextValueSuffix(" s");
	detectionWindowSlider.onValueChange = [this]()
	{
		setDetectionWindowValue((float)detectionWindowSlider.getValue());
		updateSettingsSummary();
	};

	addAndMakeVisible(crossingsLabel);

	addAndMakeVisible(crossingsSlider);
	crossingsSlider.setRange(1, 10, 1);  // Envelope has much fewer crossings than raw audio!
	crossingsSlider.setValue(SoundDetector::DEFAULT_CROSSINGS_THRESHOLD);
	crossingsSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 50, 20);
	crossingsSlider.onValueChange = [this]()
	{
		setCrossingsThresholdValue((int)crossingsSlider.getValue());
		updateSettingsSummary();
	};

	addAndMakeVisible(confirmLabel);

	addAndMakeVisible(confirmSlider);
	confirmSlider.setRange(0.0, 1.0, 0.05);
	confirmSlider.setValue(confirmDuration);
	confirmSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 50, 20);
	confirmSlider.setTextValueSuffix(" s");
	confirmSlider.setTooltip("How long the detector must keep firing before a file is actually "
	                          "started (0 = commit on first detection, the old behaviour)");
	confirmSlider.onValueChange = [this]()
	{
		setConfirmDuration((float)confirmSlider.getValue());
		updateSettingsSummary();
	};

	addAndMakeVisible(silenceLabel);

	addAndMakeVisible(silenceSlider);
	silenceSlider.setRange(0.1, 3.0, 0.1);
	silenceSlider.setValue(silenceDuration);
	silenceSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 50, 20);
	silenceSlider.setTextValueSuffix(" s");
	silenceSlider.onValueChange = [this]()
	{
		silenceDuration = (float)silenceSlider.getValue();
		updateSilenceThreshold();
		updateSettingsSummary();
	};

	addAndMakeVisible(adaptiveButton);
	adaptiveButton.setToggleState(true, juce::dontSendNotification);
	adaptiveButton.setTooltip("Trigger relative to the running background noise floor");
	adaptiveButton.onClick = [this]()
	{
		setAdaptiveEnabledValue(adaptiveButton.getToggleState());
		updateSettingsSummary();
	};

	addAndMakeVisible(detectorLabel);

	addAndMakeVisible(detectorSelector);
	detectorSelector.addItem("Crossings (old)", 1);
	detectorSelector.addItem("Syllables (new)", 2);
	detectorSelector.setSelectedId(1, juce::dontSendNotification);
	detectorSelector.setTooltip("Which detector is allowed to start a recording. Both always run, "
	                            "so the capture counts stay comparable either way.");
	detectorSelector.onChange = [this]()
	{
		useSongDetector.store(detectorSelector.getSelectedId() == 2, std::memory_order_relaxed);
		updateSettingsSummary();
	};

	addAndMakeVisible(snrMarginLabel);

	addAndMakeVisible(snrMarginSlider);
	snrMarginSlider.setRange(SongDetector::MIN_SNR_MARGIN_DB, SongDetector::MAX_SNR_MARGIN_DB, 1.0);
	snrMarginSlider.setValue(SongDetector::DEFAULT_SNR_MARGIN_DB);
	snrMarginSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 50, 20);
	snrMarginSlider.setTextValueSuffix(" dB");
	snrMarginSlider.setTooltip("How far above this box's background noise floor counts as sound. "
	                            "Broad plateau - 6 to 15 dB all work.");
	snrMarginSlider.onValueChange = [this]()
	{
		setSnrMarginValue((float)snrMarginSlider.getValue());
		updateSettingsSummary();
	};

	addAndMakeVisible(minSyllablesLabel);

	addAndMakeVisible(minSyllablesSlider);
	minSyllablesSlider.setRange(2, 12, 1);
	minSyllablesSlider.setValue(SongDetector::DEFAULT_MIN_SYLLABLES);
	minSyllablesSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 50, 20);
	minSyllablesSlider.setTooltip("Syllables needed within one second to count as song. "
	                               "This is the selectivity control - raise it to reject more.");
	minSyllablesSlider.onValueChange = [this]()
	{
		setMinSyllablesValue((int)minSyllablesSlider.getValue());
		updateSettingsSummary();
	};

	addAndMakeVisible(boutGapLabel);

	addAndMakeVisible(boutGapSlider);
	boutGapSlider.setRange(0.1, 3.0, 0.1);
	boutGapSlider.setValue(SongDetector::DEFAULT_BOUT_GAP);
	boutGapSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 50, 20);
	boutGapSlider.setTextValueSuffix(" s");
	boutGapSlider.setTooltip("A bout ends after this long with no new syllable. Ends on onset "
	                          "silence rather than envelope silence, so inter-motif gaps don't "
	                          "split one bout across several files.");
	boutGapSlider.onValueChange = [this]()
	{
		setBoutGapValue((float)boutGapSlider.getValue());
		updateSettingsSummary();
	};

	addAndMakeVisible(minBoutSyllablesLabel);

	addAndMakeVisible(minBoutSyllablesSlider);
	minBoutSyllablesSlider.setRange(4, 40, 1);
	minBoutSyllablesSlider.setValue(minBoutSyllables);
	minBoutSyllablesSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 50, 20);
	minBoutSyllablesSlider.setTooltip("Total syllables a bout must reach before a file is saved - "
	                                   "the strongest filter available, and worth tuning per box. "
	                                   "To calibrate: leave it at 4 for a day, then look at what was "
	                                   "captured overnight while the birds were asleep. Everything "
	                                   "from then is a false positive, so set this just above the "
	                                   "highest syllable count among those files. Set to 4 to disable.");
	minBoutSyllablesSlider.onValueChange = [this]()
	{
		setMinBoutSyllablesValue((int)minBoutSyllablesSlider.getValue());
		updateSettingsSummary();
	};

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

	bounds.removeFromTop(5);

	if (settingsExpanded)
	{
		auto thresholdRow = bounds.removeFromTop(25);
		thresholdLabel.setBounds(thresholdRow.removeFromLeft(70));
		thresholdSlider.setBounds(thresholdRow.removeFromLeft(130));
		thresholdRow.removeFromLeft(10);
		preRollLabel.setBounds(thresholdRow.removeFromLeft(60));
		preRollSlider.setBounds(thresholdRow);

		bounds.removeFromTop(5);
		auto detectorRow = bounds.removeFromTop(25);
		detectionWindowLabel.setBounds(detectorRow.removeFromLeft(80));
		detectionWindowSlider.setBounds(detectorRow.removeFromLeft(120));
		detectorRow.removeFromLeft(10);
		crossingsLabel.setBounds(detectorRow.removeFromLeft(70));
		crossingsSlider.setBounds(detectorRow.removeFromLeft(100));
		detectorRow.removeFromLeft(10);
		confirmLabel.setBounds(detectorRow.removeFromLeft(70));
		confirmSlider.setBounds(detectorRow);

		bounds.removeFromTop(5);
		auto silenceRow = bounds.removeFromTop(25);
		silenceLabel.setBounds(silenceRow.removeFromLeft(70));
		silenceSlider.setBounds(silenceRow.removeFromLeft(130));
		silenceRow.removeFromLeft(10);
		adaptiveButton.setBounds(silenceRow.removeFromLeft(130));

		bounds.removeFromTop(5);
		auto songRow = bounds.removeFromTop(25);
		detectorLabel.setBounds(songRow.removeFromLeft(65));
		detectorSelector.setBounds(songRow.removeFromLeft(140));
		songRow.removeFromLeft(10);
		snrMarginLabel.setBounds(songRow.removeFromLeft(80));
		snrMarginSlider.setBounds(songRow.removeFromLeft(120));
		songRow.removeFromLeft(10);
		minSyllablesLabel.setBounds(songRow.removeFromLeft(65));
		minSyllablesSlider.setBounds(songRow);

		bounds.removeFromTop(5);
		auto songRow2 = bounds.removeFromTop(25);
		minBoutSyllablesLabel.setBounds(songRow2.removeFromLeft(70));
		minBoutSyllablesSlider.setBounds(songRow2.removeFromLeft(120));
		songRow2.removeFromLeft(10);
		boutGapLabel.setBounds(songRow2.removeFromLeft(65));
		boutGapSlider.setBounds(songRow2.removeFromLeft(120));

		bounds.removeFromTop(5);
	}
	else
	{
		auto summaryRow = bounds.removeFromTop(20);
		settingsSummaryLabel.setBounds(summaryRow);

		bounds.removeFromTop(5);
	}

	auto statusRow = bounds.removeFromTop(25);
	capturesLabel.setBounds(statusRow.removeFromRight(220));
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

void Track::setAmplitudeThreshold(float threshold)
{
    spectrogram.setAmplitudeThreshold(threshold);
}

void Track::setPreRollDuration(float seconds)
{
    juce::ScopedLock lock(recordingLock);
    preRollDuration = seconds;
    recreatePreRollBuffers();
}

void Track::setConfirmDuration(float seconds)
{
    juce::ScopedLock lock(recordingLock);
    confirmDuration = seconds;
    updateConfirmThresholds();
    recreatePreRollBuffers(); // buffer headroom depends on confirmPatienceSamples
}

void Track::applyDetectorSettings()
{
    // The audio thread reads the detector mid-block and setDetectionWindow()
    // reallocates its ring buffer, so the whole push has to happen under
    // recordingLock. microphoneStarted() already holds it when it calls here -
    // that nesting is deliberate and safe, juce::CriticalSection is recursive.
    juce::ScopedLock lock(recordingLock);

    float thr = (float)thresholdSlider.getValue();
    soundDetector.setDefaultThreshold(thr);
    soundDetector.setDetectionWindow((float)detectionWindowSlider.getValue());
    soundDetector.setCrossingsThreshold((int)crossingsSlider.getValue());
    soundDetector.setAdaptiveEnabled(adaptiveButton.getToggleState());

    songDetector.setSnrMarginDb((float)snrMarginSlider.getValue());
    songDetector.setMinSyllables((int)minSyllablesSlider.getValue());
    songDetector.setBoutGap((float)boutGapSlider.getValue());
    minBoutSyllables = (int)minBoutSyllablesSlider.getValue();

    spectrogram.setAmplitudeThreshold(thr);

    silenceDuration = (float)silenceSlider.getValue();
    updateSilenceThreshold();

    confirmDuration = (float)confirmSlider.getValue();
    updateConfirmThresholds();

    updateSettingsSummary();
}

void Track::updateSilenceThreshold()
{
    if (currentSampleRate > 0.0 && currentBlockSize > 0)
        silenceThreshold = juce::jmax(1, (int)((silenceDuration * currentSampleRate) / currentBlockSize));
}

void Track::updateConfirmThresholds()
{
    if (currentSampleRate > 0.0)
    {
        confirmActiveSamplesNeeded = (int)(confirmDuration * currentSampleRate);

        // Give the candidate a few multiples of confirmDuration worth of elapsed
        // time to accumulate that much *active* time before giving up. Real song
        // bouts keep re-triggering; a single brief burst won't.
        confirmPatienceSamples = juce::jmax((int)(confirmPatienceMinSeconds * currentSampleRate),
                                             (int)(confirmActiveSamplesNeeded * confirmPatienceMultiplier));
    }
}

void Track::recreatePreRollBuffers()
{
    if (currentSampleRate <= 0.0)
        return;

    // The syllable detector needs several syllables of evidence before it can
    // call a bout, so it confirms up to getMaxDecisionLatencySeconds() AFTER the
    // bout actually started. The ring has to hold that much extra history or the
    // first syllables would already have been overwritten by the time we reach
    // back for them. Costs about a second of audio per track.
    int preRollSamples = (int)(currentSampleRate * preRollDuration);
    int backdateSamples = (int)(currentSampleRate * songDetector.getMaxDecisionLatencySeconds());
    int bufferSize = preRollSamples + backdateSamples;
    preRollBuffer.setSize(1, bufferSize);
    preRollBuffer.clear();

    // Ordered buffer holds the pre-roll, plus everything buffered during the
    // candidate (confirmation) phase, plus the existing file-creation-latency
    // headroom - candidate audio is buffered the same bounded, no-allocation way
    // audio already was while a file was still being created.
    updateConfirmThresholds();
    int fileCreationHeadroom = (int)(currentSampleRate * preFileHeadroomSeconds);
    // Whichever detector is selected, the buffer has to cover the longest
    // candidate either can produce - the syllable detector's is much longer,
    // and the selector can be flipped at any time without a resize.
    maxCandidateSamples = (int)(currentSampleRate * maxCandidateSeconds);
    int headroom = juce::jmax(confirmPatienceSamples, maxCandidateSamples) + fileCreationHeadroom;
    orderedPreRollBuffer.setSize(1, bufferSize + headroom);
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

    thresholdLabel.setVisible(expanded);
    thresholdSlider.setVisible(expanded);
    preRollLabel.setVisible(expanded);
    preRollSlider.setVisible(expanded);
    detectionWindowLabel.setVisible(expanded);
    detectionWindowSlider.setVisible(expanded);
    crossingsLabel.setVisible(expanded);
    crossingsSlider.setVisible(expanded);
    confirmLabel.setVisible(expanded);
    confirmSlider.setVisible(expanded);
    silenceLabel.setVisible(expanded);
    silenceSlider.setVisible(expanded);
    adaptiveButton.setVisible(expanded);
    detectorLabel.setVisible(expanded);
    detectorSelector.setVisible(expanded);
    snrMarginLabel.setVisible(expanded);
    snrMarginSlider.setVisible(expanded);
    minSyllablesLabel.setVisible(expanded);
    minSyllablesSlider.setVisible(expanded);
    boutGapLabel.setVisible(expanded);
    boutGapSlider.setVisible(expanded);
    minBoutSyllablesLabel.setVisible(expanded);
    minBoutSyllablesSlider.setVisible(expanded);
    settingsSummaryLabel.setVisible(!expanded);

    resized();

    if (onHeightChanged)
        onHeightChanged();
}

void Track::updateSettingsSummary()
{
    // Only summarise the settings that are actually in force - showing the
    // crossing-counter's sliders while the syllable detector is armed would
    // describe a detector that isn't the one making the decisions.
    juce::String summary;

    if (getUseSongDetector())
    {
        summary << "Syllables  |  SNR " << juce::String(snrMarginSlider.getValue(), 0) << " dB"
                << "  |  Min syll. " << (int)minSyllablesSlider.getValue()
                << "  |  Bout syll. " << (int)minBoutSyllablesSlider.getValue()
                << "  |  Confirm " << juce::String(confirmSlider.getValue(), 2) << "s"
                << "  |  Bout gap " << juce::String(boutGapSlider.getValue(), 2) << "s";
    }
    else
    {
        summary << "Crossings  |  Thr " << juce::String(thresholdSlider.getValue(), 2)
                << "  |  Window " << juce::String(detectionWindowSlider.getValue(), 2) << "s"
                << "  |  Crossings " << (int)crossingsSlider.getValue()
                << "  |  Confirm " << juce::String(confirmSlider.getValue(), 2) << "s"
                << "  |  Silence " << juce::String(silenceSlider.getValue(), 2) << "s"
                << "  |  " << (adaptiveButton.getToggleState() ? "Adaptive" : "Fixed thr.");
    }

    summary << "  |  Pre-roll " << juce::String(preRollSlider.getValue(), 2) << "s";
    settingsSummaryLabel.setText(summary, juce::dontSendNotification);
}

void Track::noteCaptureComplete()
{
    ++capturesCount;
    auto t = juce::Time::getCurrentTime();

    // Both detectors run on every block regardless of which one is armed, so
    // these two counts are a like-for-like A/B on identical audio - the whole
    // point of being able to switch between them without re-running anything.
    capturesLabel.setText("Captured: " + juce::String(capturesCount)
                          + "  [x" + juce::String(crossingsDetectorFires)
                          + " / s" + juce::String(syllableDetectorFires) + "]"
                          + "  (last " + t.formatted("%H:%M:%S") + ")",
                          juce::dontSendNotification);

    juce::Logger::writeToLog("Track '" + trackName + "' capture #" + juce::String(capturesCount)
                             + " at " + t.toString(true, true)
                             + "  [detector=" + (getUseSongDetector() ? "syllables" : "crossings")
                             + " crossingsFired=" + juce::String(crossingsDetectorFires)
                             + " syllablesFired=" + juce::String(syllableDetectorFires) + "]");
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
            waitingForTrigger = false;
            recordedSamples = 0;
        }

        stopRecordingToFile(); // blocking flush - done outside recordingLock

        recordButton.setToggleState(false, juce::dontSendNotification);
        recordButton.setButtonText("Record");
        recordButton.setColour(juce::TextButton::buttonColourId,
                               getLookAndFeel().findColour(juce::TextButton::buttonColourId));
        statusLabel.setText("Recorded " + juce::String(duration, 2) + " seconds",
                           juce::dontSendNotification);
        noteCaptureComplete();
    }
    else
    {
        // Start manual recording (not armed mode)
        juce::ScopedLock lock(recordingLock);

        if (currentSampleRate > 0.0)
        {
            startRecordingToFile();

            recordedSamples = 0;
            recording = true;
            waitingForTrigger = false;

            recordButton.setToggleState(true, juce::dontSendNotification);
            recordButton.setButtonText("Stop");
            recordButton.setColour(juce::TextButton::buttonColourId, juce::Colours::red);

            statusLabel.setText("Recording...", juce::dontSendNotification);
        }
    }
}

void Track::toggleArmed()
{
    setArmed(!armed);
}

void Track::setArmed(bool shouldArm)
{
    bool needStopFile = false;

    {
        juce::ScopedLock lock(recordingLock);

        if (shouldArm == armed)
            return;

        armed = shouldArm;

        if (armed)
        {
            waitingForTrigger = true;
            recording = false;
            candidate = false;
            candidateActiveSamples = 0;
            candidateElapsedSamples = 0;
            candidateSyllables = 0;
            recordedSamples = 0;
            silenceCounter = 0;
            silenceStartSample = 0;
            cooldownCounter = 0;
            preRollPending = false;
            preRollPendingSamples = 0;
            overrunReported = false;

            preRollValidSamples = 0;

            recreatePreRollBuffers();
            soundDetector.clear();
            songDetector.clear();
        }
        else
        {
            waitingForTrigger = false;
            recording = false;
            candidate = false;
            needStopFile = true;
        }
    }

    if (needStopFile)
        stopRecordingToFile(); // blocking flush - outside recordingLock

    // UI (called on the message thread)
    armButton.setToggleState(armed, juce::dontSendNotification);
    armButton.setColour(juce::TextButton::buttonColourId,
                        armed ? juce::Colours::orange
                              : getLookAndFeel().findColour(juce::TextButton::buttonColourId));
    statusLabel.setText(armed ? "Armed - waiting for trigger..." : "Ready",
                        juce::dontSendNotification);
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

    // Armed mode - threshold-triggered recording
    if (armed)
    {
        // Always update pre-roll buffer while waiting for a trigger (this includes
        // the cooldown period). Once a candidate/recording episode has started,
        // the ordered buffer takes over and the rolling pre-roll buffer is left
        // alone until we're back to waiting.
        if (waitingForTrigger && preRollBuffer.getNumSamples() > 0)
        {
            int bufferSize = preRollBuffer.getNumSamples();
            for (int i = 0; i < numSamples; ++i)
            {
                preRollBuffer.setSample(0, preRollBufferIndex, samples[i]);
                preRollBufferIndex = (preRollBufferIndex + 1) % bufferSize;
            }
            preRollValidSamples = juce::jmin(bufferSize, preRollValidSamples + numSamples);
        }

        // Both detectors run on every armed block, whatever is selected, and
        // they run BEFORE the cooldown check. Two reasons: their noise-floor
        // estimates must not go stale during the half-second cooldown (the old
        // code returned before this point, so they did), and running both
        // unconditionally is what makes the A/B tally a like-for-like comparison
        // on identical audio.
        soundDetector.processBuffer(samples, numSamples);
        songDetector.processBuffer(samples, numSamples);

        const bool useSong = useSongDetector.load(std::memory_order_relaxed);
        const bool crossingsFired = soundDetector.consumeDetection();
        const bool syllablesFired = songDetector.consumeDetection();

        if (crossingsFired) ++crossingsDetectorFires;
        if (syllablesFired) ++syllableDetectorFires;

        // Handle cooldown period (prevent immediate re-trigger after stopping)
        if (cooldownCounter > 0)
        {
            cooldownCounter--;

            if (cooldownCounter == 0)
            {
                // Cooldown complete - ready for next trigger
                juce::MessageManager::callAsync([this]()
                {
                    statusLabel.setText("Armed - waiting for trigger...", juce::dontSendNotification);
                });
            }

            // Idle for display purposes during cooldown (detections above are
            // deliberately discarded - that is what the cooldown is for).
            spectrogram.updateDetectorState(useSong ? songDetector.getEnvelopeValue()
                                                    : soundDetector.getEnvelopeValue(),
                                             useSong ? songDetector.getEffectiveThreshold()
                                                     : soundDetector.getEffectiveThreshold(), 0);

            return;
        }

        bool detectorFired = useSong ? syllablesFired : crossingsFired;

        // Confirmation gate. Both detectors get one; what counts as "still
        // active" differs because the two report differently.
        //
        //   crossings  fires repeatedly while it likes the audio, so the gate
        //              accumulates fired-block time (the original behaviour).
        //   syllables  fires ONCE per bout, so the equivalent is time spent
        //              with the bout still alive.
        //
        // Bypassing this for the syllable detector was a mistake: its own rule
        // (4 syllables inside 1 s) turned out to be met constantly by cage
        // noise, and with no gate every one of those became a file. Measured on
        // 2.4 min of real no-song audio at 24 dB, false bouts have a median
        // span of 0.27 s and 5 syllables, where real song bouts run 0.5-5.8 s
        // and 4-56 syllables - so bout persistence, and especially total
        // syllable count, is what actually separates them.
        const int confirmNeeded = confirmActiveSamplesNeeded;
        const bool boutStillAlive = useSong ? songDetector.isBoutActive() : detectorFired;

        // Set when a candidate is confirmed on this exact callback, so the
        // "recording" block below doesn't also append this block's samples to
        // orderedPreRollBuffer a second time (they were already appended by the
        // candidate branch just above it).
        bool justConfirmedThisBlock = false;

        if (waitingForTrigger)
        {
            if (detectorFired)
            {
                // Sound detected - don't commit to a file yet. A single
                // qualifying detection window used to be enough to save a clip,
                // which is why brief non-song bursts (a call, a hop, a cage
                // bump) were getting saved as short files. Instead, start a
                // "candidate" episode: buffer audio (pre-roll + everything from
                // here on) and require the detector to keep firing for
                // confirmDuration worth of accumulated active time before
                // actually starting to record.
                waitingForTrigger = false;
                candidate = true;
                candidateActiveSamples = numSamples;  // this block already qualified
                candidateElapsedSamples = numSamples;
                candidateSyllables = useSong ? songDetector.getSyllablesThisBout() : 0;
                overrunReported = false;

                // Snapshot the pre-roll now, into the ordered buffer. The
                // syllable detector only confirms a bout once it has seen
                // several syllables, so it reports how far back the bout really
                // started and we reach that much further into the ring - without
                // it, the opening syllables would be cut off the front of every
                // capture. Never reaches past what this waiting period actually
                // wrote (preRollValidSamples), so audio from before the previous
                // capture can't be spliced on.
                {
                    const int wantSamples = (int)(currentSampleRate * preRollDuration)
                                            + (useSong ? songDetector.getBoutStartDelaySamples() : 0);
                    snapshotPreRoll(juce::jmin(wantSamples, preRollValidSamples));
                }

                // Also buffer this triggering block right after the pre-roll, so
                // no audio is lost between trigger and confirmation.
                if (preRollPendingSamples + numSamples <= orderedPreRollBuffer.getNumSamples())
                {
                    orderedPreRollBuffer.copyFrom(0, preRollPendingSamples, samples, numSamples);
                    preRollPendingSamples += numSamples;
                }

                juce::MessageManager::callAsync([this]()
                {
                    statusLabel.setText("Candidate - confirming...", juce::dontSendNotification);
                });
            }
        }
        else if (candidate)
        {
            // Keep buffering audio since the initial trigger (bounded - sized in
            // recreatePreRollBuffers() to cover confirmPatienceSamples).
            if (preRollPendingSamples + numSamples <= orderedPreRollBuffer.getNumSamples())
            {
                orderedPreRollBuffer.copyFrom(0, preRollPendingSamples, samples, numSamples);
                preRollPendingSamples += numSamples;
            }
            else if (!overrunReported)
            {
                overrunReported = true;
                DBG("Track " + juce::String(channelNumber) + " candidate buffer full - discarding candidate");
            }

            candidateElapsedSamples += numSamples;
            if (boutStillAlive)
                candidateActiveSamples += numSamples;

            // getSyllablesThisBout() resets to 0 the moment the bout ends, so
            // keep the high-water mark rather than reading it at commit time.
            if (useSong)
                candidateSyllables = juce::jmax(candidateSyllables,
                                                 songDetector.getSyllablesThisBout());

            const bool syllableGateMet = !useSong || candidateSyllables >= minBoutSyllables;
            // A bout that has already ended can never reach the syllable count,
            // so give up immediately instead of waiting out the patience timer.
            const bool boutGaveUp = useSong && !songDetector.isBoutActive() && !syllableGateMet;

            // The crossing counter's patience is a short fixed window, because
            // it re-fires continuously while it likes the audio. The syllable
            // detector's candidate lasts as long as the bout does, and a real
            // bout can take several seconds to reach the syllable count - so
            // its only real limits are the bout ending (boutGaveUp, above) and
            // the bounded candidate buffer. Using the short window here would
            // abandon exactly the long bouts worth keeping.
            // jmax guards the case where recreatePreRollBuffers() has not run yet
            // (no sample rate); a zero cap would abandon every candidate instantly.
            const int patienceNeeded = useSong ? juce::jmax(1, maxCandidateSamples)
                                               : confirmPatienceSamples;

            if (candidateActiveSamples >= confirmNeeded && syllableGateMet)
            {
                // Confirmed! Commit to a file - everything buffered since the
                // original trigger (pre-roll + candidate audio) gets flushed to
                // it once it's ready (see the "recording" block below).
                candidate = false;
                recording = true;
                justConfirmedThisBlock = true;
                silenceCounter = 0;
                silenceStartSample = 0;
                overrunReported = false;
                preRollPending = true;
                recordedSamples = 0;

                juce::MessageManager::callAsync([this]()
                {
                    startRecordingToFile();
                    statusLabel.setText("Recording (triggered)...", juce::dontSendNotification);
                });
            }
            else if (boutGaveUp || candidateElapsedSamples >= patienceNeeded)
            {
                // Never sustained long enough - abandon. Nothing gets written
                // to disk, unlike before, where a single qualifying window was
                // enough to produce a saved file.
                candidate = false;
                waitingForTrigger = true;
                preRollPending = false;
                preRollPendingSamples = 0;
                candidateSyllables = 0;
                overrunReported = false;

                // The pre-roll ring was left untouched through the candidate
                // phase, so what it holds predates this episode. Drop it rather
                // than let a rejected bout leak into the next capture.
                preRollValidSamples = 0;

                juce::MessageManager::callAsync([this]()
                {
                    statusLabel.setText("Armed - waiting for trigger...", juce::dontSendNotification);
                });
            }
        }

        // Handle recording
        if (recording)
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

                    // Write current samples
                    const float* channelData[1] = { samples };
                    writer->write(channelData, numSamples);
                    recordedSamples += numSamples;
                    wroteToFile = true;
                }
            }

            if (!wroteToFile && !justConfirmedThisBlock)
            {
                // File creation still pending - keep the audio in the bounded ordered
                // buffer (no allocation on the audio thread). If it fills, we drop
                // rather than block/allocate. (Skipped on the confirming block itself -
                // its samples were already appended by the candidate branch above.)
                int currentSize = preRollPendingSamples;
                if (currentSize + numSamples <= orderedPreRollBuffer.getNumSamples())
                {
                    orderedPreRollBuffer.copyFrom(0, currentSize, samples, numSamples);
                    preRollPendingSamples = currentSize + numSamples;
                }
                else if (!overrunReported)
                {
                    overrunReported = true;
                    DBG("Track " + juce::String(channelNumber) + " pre-file buffer full - dropping until writer ready");
                }
            }

            // Check for silence to auto-stop. Uses the same band-limited, adaptive
            // signal as onset (envelope vs. the detector's own adaptive threshold)
            // rather than a separate raw broadband RMS value - previously onset and
            // offset were judged on two unrelated metrics, which could let broadband
            // noise outside the song band hold a recording open indefinitely, or let
            // a quiet-but-real passage of song get misread as silence.
            // The syllable detector ends a bout on ONSET silence, not envelope
            // silence: a zebra finch leaves hundreds of milliseconds between
            // motifs, and judging that on the envelope chops one bout into
            // several files. isBoutActive() already applies the bout-gap timer,
            // so the silence counter below just tracks how long it has been off.
            bool stillActive = useSong
                ? songDetector.isBoutActive()
                : soundDetector.getEnvelopeValue() > soundDetector.getEffectiveThreshold();

            if (!stillActive)
            {
                // First time detecting silence - mark where it started
                if (silenceCounter == 0)
                    silenceStartSample = recordedSamples;

                silenceCounter++;

                if (silenceCounter > silenceThreshold)
                {
                    // Silence detected - stop recording (queue to message thread!)
                    auto durationTrimmed = silenceStartSample / currentSampleRate;

                    recording = false;
                    waitingForTrigger = true;
                    silenceCounter = 0;
                    silenceStartSample = 0;
                    preRollPending = false;
                    preRollPendingSamples = 0;

                    // The cooldown and the detector reset exist because the
                    // crossing counter can re-fire immediately on the same
                    // decaying envelope it just triggered on. The syllable
                    // detector structurally cannot: a new bout needs the previous
                    // one to have ended (boutGap with no onset at all) and then
                    // minSyllables fresh onsets inside a window. So it gets
                    // neither, and consecutive bouts are not blocked.
                    //
                    // Clearing it was actively harmful. The reset discards the
                    // converged noise floor, and the min-tracker then re-seeds
                    // from a running minimum of whatever follows - which, if the
                    // bird is still singing, is the song itself. Measured over
                    // 119 real bouts, clearing at a bout onset puts the gate
                    // 5.2 dB too high across the first second and loses 32% of
                    // the syllables in it (18.5% over two seconds); 81% of bouts
                    // lost at least one. With minBoutSyllables set high that can
                    // drop the whole bout below the bar, not just its opening.
                    if (!useSong)
                    {
                        cooldownCounter = cooldownThreshold;
                        soundDetector.clear();
                    }

                    // The pre-roll ring still holds this capture's audio; drop it
                    // so the next capture can't splice a slice of this one onto
                    // its front. Harmless without a cooldown - the back-dating is
                    // capped at what the ring has actually refilled, and anything
                    // earlier than that is already in the file just written.
                    preRollValidSamples = 0;

                    // Stop file and update UI on message thread (NOT audio thread!)
                    juce::MessageManager::callAsync([this, durationTrimmed]()
                    {
                        stopRecordingToFile();
                        statusLabel.setText("Captured " + juce::String(durationTrimmed, 2) + "s - cooldown...",
                                           juce::dontSendNotification);
                        noteCaptureComplete();
                    });
                }
            }
            else
            {
                silenceCounter = 0; // Reset silence counter
                silenceStartSample = 0; // Reset silence marker
            }
        }

        // Feed the live detector signals to the spectrogram overlay (envelope,
        // adaptive threshold, and candidate/confirmed state) so the
        // confirmation gate is visible on the scrolling display, not just
        // inferable from the status text.
        // Shows whichever detector is actually armed, so the overlay always
        // describes the signal the recording decision is being made on.
        int detectorStateForDisplay = recording ? 2 : (candidate ? 1 : 0);
        spectrogram.updateDetectorState(useSong ? songDetector.getEnvelopeValue()
                                                : soundDetector.getEnvelopeValue(),
                                         useSong ? songDetector.getEffectiveThreshold()
                                                 : soundDetector.getEffectiveThreshold(),
                                         detectorStateForDisplay);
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

void Track::microphoneStarted(double sampleRate, int blockSize)
{
    juce::ScopedLock lock(recordingLock);
    currentSampleRate = sampleRate;
    currentBlockSize = blockSize;

    // Configure sound detector for this sample rate, then push all UI values in
    // (this is what makes loaded/persisted detector settings actually take effect).
    soundDetector.setSamplingRate(sampleRate);
    songDetector.setSamplingRate(sampleRate);
    applyDetectorSettings();

    // Calculate cooldown threshold (0.5 seconds to prevent rapid re-triggering)
    cooldownThreshold = juce::jmax(1, (int)((0.5f * sampleRate) / blockSize));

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
    {
        juce::ScopedLock lock(recordingLock);
        wasRecording = recording;
        recording = false;
        waitingForTrigger = false;
        candidate = false;
    }

    // Close the file on the message thread so all writer teardown stays serialized there.
    juce::MessageManager::callAsync([this, wasRecording]()
    {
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
        waitingForTrigger = false;
        candidate = false;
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

void Track::startRecordingToFile()
{
    if (currentSampleRate <= 0.0)
        return;

    if (!recordingFolder.exists())
    {
        juce::Logger::writeToLog("Track '" + trackName + "': recording folder not set - cannot start recording");
        return;
    }

    // Get current time
    auto now = juce::Time::getCurrentTime();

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
