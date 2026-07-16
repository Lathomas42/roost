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

	addAndMakeVisible(thresholdLabel);

	addAndMakeVisible(thresholdSlider);
	thresholdSlider.setRange(0.0, 1.0, 0.01);
	thresholdSlider.setValue(0.1);
	thresholdSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 50, 20);
	thresholdSlider.onValueChange = [this]() 
	{ 
		float threshold = (float)thresholdSlider.getValue();
		setAmplitudeThreshold(threshold);
		soundDetector.setDefaultThreshold(threshold);
	};

	addAndMakeVisible(preRollLabel);

	addAndMakeVisible(preRollSlider);
	preRollSlider.setRange(0.1, 2.0, 0.1);
	preRollSlider.setValue(0.5);
	preRollSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 50, 20);
	preRollSlider.setTextValueSuffix(" s");
	preRollSlider.onValueChange = [this]() { setPreRollDuration((float)preRollSlider.getValue()); };

	addAndMakeVisible(detectionWindowLabel);

	addAndMakeVisible(detectionWindowSlider);
	detectionWindowSlider.setRange(0.05, 0.5, 0.01);
	detectionWindowSlider.setValue(SoundDetector::DEFAULT_DETECTION_WINDOW);
	detectionWindowSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 50, 20);
	detectionWindowSlider.setTextValueSuffix(" s");
	detectionWindowSlider.onValueChange = [this]() 
	{ 
		soundDetector.setDetectionWindow((float)detectionWindowSlider.getValue());
	};

	addAndMakeVisible(crossingsLabel);

	addAndMakeVisible(crossingsSlider);
	crossingsSlider.setRange(1, 10, 1);  // Envelope has much fewer crossings than raw audio!
	crossingsSlider.setValue(SoundDetector::DEFAULT_CROSSINGS_THRESHOLD);
	crossingsSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 50, 20);
	crossingsSlider.onValueChange = [this]() 
	{ 
		soundDetector.setCrossingsThreshold((int)crossingsSlider.getValue());
	};

	addAndMakeVisible(levelMeter);

	addAndMakeVisible(spectrogram);

	addAndMakeVisible(statusLabel);
	statusLabel.setJustificationType(juce::Justification::centred);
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
	spectrogramSpeedSelector.setBounds(topRow.removeFromRight(120));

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
	crossingsSlider.setBounds(detectorRow);

	bounds.removeFromTop(5);
	statusLabel.setBounds(bounds.removeFromTop(25));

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

    // Resize pre-roll buffer when sample rate is known
    if (currentSampleRate > 0.0)
    {
        int bufferSize = static_cast<int>(currentSampleRate * preRollDuration);
        preRollBuffer.setSize(1, bufferSize);
        preRollBuffer.clear();

        // Allocate ordered buffer larger (pre-roll + 1 second headroom for file creation delays)
        orderedPreRollBuffer.setSize(1, bufferSize + static_cast<int>(currentSampleRate));
        preRollBufferIndex = 0;
    }
}

void Track::toggleRecording()
{
    if (recording)
    {
        // Stop recording
        juce::ScopedLock lock(recordingLock);

        auto duration = recordedSamples / currentSampleRate;

        stopRecordingToFile();

        recording = false;
        waitingForTrigger = false;
        recordedSamples = 0;

        recordButton.setButtonText("Record");
        recordButton.setColour(juce::TextButton::buttonColourId, 
                               getLookAndFeel().findColour(juce::TextButton::buttonColourId));

        statusLabel.setText("Recorded " + juce::String(duration, 2) + " seconds", 
                           juce::dontSendNotification);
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

            recordButton.setButtonText("Stop");
            recordButton.setColour(juce::TextButton::buttonColourId, juce::Colours::red);

            statusLabel.setText("Recording...", juce::dontSendNotification);
        }
    }
}

void Track::toggleArmed()
{
    juce::ScopedLock lock(recordingLock);

    armed = !armed;

    if (armed)
    {
        // Enable armed mode
        armButton.setColour(juce::TextButton::buttonColourId, juce::Colours::orange);
        waitingForTrigger = true;
        recording = false;
        recordedSamples = 0;
        silenceCounter = 0;
        cooldownCounter = 0; // Reset cooldown when arming
        preRollPending = false; // Reset pre-roll flag

        // Initialize pre-roll buffer
        if (currentSampleRate > 0.0)
        {
            int bufferSize = static_cast<int>(currentSampleRate * preRollDuration);
            preRollBuffer.setSize(1, bufferSize);
            preRollBuffer.clear();

            // Allocate ordered buffer larger for file creation delays
            orderedPreRollBuffer.setSize(1, bufferSize + static_cast<int>(currentSampleRate));
            preRollBufferIndex = 0;
        }

        statusLabel.setText("Armed - waiting for trigger...", juce::dontSendNotification);
    }
    else
    {
        // Disable armed mode
        stopRecordingToFile();

        armButton.setColour(juce::TextButton::buttonColourId, 
                           getLookAndFeel().findColour(juce::TextButton::buttonColourId));
        waitingForTrigger = false;

        if (recording)
        {
            recording = false;
            statusLabel.setText("Recorded " + juce::String(recordedSamples / currentSampleRate, 2) + " seconds", 
                               juce::dontSendNotification);
        }
        else
        {
            statusLabel.setText("Ready", juce::dontSendNotification);
        }
    }
}

void Track::audioDataReceived(int channelNum, const float* samples, int numSamples)
{
    // Calculate RMS level efficiently using squared values
    float sumSquares = 0.0f;
    for (int i = 0; i < numSamples; ++i)
        sumSquares += samples[i] * samples[i];
    float rms = std::sqrt(sumSquares / numSamples);

    // Update level meter (lock-free)
    levelMeter.setLevel(rms);

    // Feed samples to spectrogram (lock-free FIFO)
    for (int i = 0; i < numSamples; ++i)
        spectrogram.pushNextSampleIntoFifo(samples[i]);

    // Try to acquire lock, but skip recording if contended
    juce::ScopedTryLock tryLock(recordingLock);
    if (!tryLock.isLocked()) {
        DBG("Track " + juce::String(channelNumber) + " SKIPPING BECAUSE RECORD LOCK!");
        return; // Skip this buffer if we can't get lock immediately
    }
    // Armed mode - threshold-triggered recording
    if (armed)
    {
        // Always update pre-roll buffer when armed and NOT recording
        // (includes cooldown period and waiting-for-trigger period)
        if (!recording && preRollBuffer.getNumSamples() > 0)
        {
            int bufferSize = preRollBuffer.getNumSamples();
            for (int i = 0; i < numSamples; ++i)
            {
                preRollBuffer.setSample(0, preRollBufferIndex, samples[i]);
                preRollBufferIndex = (preRollBufferIndex + 1) % bufferSize;
            }
        }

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
            // Skip detection and recording during cooldown
            return;
        }

        // Only run detection when waiting for trigger (NOT during recording!)
        if (waitingForTrigger)
        {
            soundDetector.processBuffer(samples, numSamples);

            if (soundDetector.consumeDetection())
            {
                // Sound detected! Prepare to start recording
                DBG("Track " + juce::String(channelNumber) + " TRIGGERED!");
                DBG("  Pre-roll buffer size: " + juce::String(preRollBuffer.getNumSamples()) + " samples");
                DBG("  Pre-roll duration: " + juce::String(preRollBuffer.getNumSamples() / currentSampleRate, 3) + "s");

                waitingForTrigger = false;
                recording = true;
                silenceCounter = 0;
                silenceStartSample = 0;
                preRollPending = true; // Flag that pre-roll needs writing

                // Copy pre-roll buffer NOW (before any writes happen)
                if (preRollBuffer.getNumSamples() > 0)
                {
                    int preRollSamples = preRollBuffer.getNumSamples();
                    int samplesFromIndexToEnd = preRollSamples - preRollBufferIndex;
                    orderedPreRollBuffer.copyFrom(0, 0, preRollBuffer, 0, preRollBufferIndex, samplesFromIndexToEnd);
                    orderedPreRollBuffer.copyFrom(0, samplesFromIndexToEnd, preRollBuffer, 0, 0, preRollBufferIndex);
                    preRollPendingSamples = preRollSamples; // Track size of buffered data
                    recordedSamples = 0; // Will count samples after pre-roll is written

                    DBG("  Pre-roll copied: " + juce::String(preRollSamples) + " samples");
                }
                else
                {
                    preRollPendingSamples = 0;
                    recordedSamples = 0;
                    preRollPending = false;
                    DBG("  WARNING: No pre-roll buffer!");
                }

                // Queue file creation asynchronously
                juce::MessageManager::callAsync([this]()
                {
                    startRecordingToFile();
                    statusLabel.setText("Recording (triggered)...", juce::dontSendNotification);
                });
            }
        }

        // Handle recording
        if (recording)
        {
            if (activeWriter.load() != nullptr)
            {
                // Write pending pre-roll first (once file is ready)
                if (preRollPending)
                {
                    const float* channelData[1] = { orderedPreRollBuffer.getReadPointer(0) };

                    activeWriter.load()->write(channelData, preRollPendingSamples);
                    DBG("Track " + juce::String(channelNumber) + " wrote pre-roll: " + 
                        juce::String(preRollPendingSamples) + " samples (" + 
                        juce::String(preRollPendingSamples / currentSampleRate, 3) + "s)");

                    preRollPending = false; // Mark as written
                    preRollPendingSamples = 0;
                }

                // Write current samples
                const float* channelData[1] = { samples };
                activeWriter.load()->write(channelData, numSamples);

                recordedSamples += numSamples;
            }
            else
            {
                // File creation still pending - extend the ordered pre-roll buffer!
                // Shift buffer left and append new samples to end
                int currentSize = preRollPendingSamples;
                int newSize = currentSize + numSamples;

                // Ensure buffer is large enough (grow if needed)
                if (orderedPreRollBuffer.getNumSamples() < newSize)
                {
                    orderedPreRollBuffer.setSize(1, newSize + 48000, true, true); // Add 1s headroom
                }

                // Append new samples to end of buffer
                for (int i = 0; i < numSamples; ++i)
                {
                    orderedPreRollBuffer.setSample(0, currentSize + i, samples[i]);
                }

                preRollPendingSamples = newSize;

                DBG("Track " + juce::String(channelNumber) + " buffering samples (writer not ready): " + 
                    juce::String(preRollPendingSamples) + " total samples buffered");
            }

            // Check for silence to auto-stop (use simple RMS threshold)
            auto threshold = thresholdSlider.getValue();
            if (rms < threshold * 0.5f) // Hysteresis - stop at half threshold
            {
                // First time detecting silence - mark where it started
                if (silenceCounter == 0)
                    silenceStartSample = recordedSamples;

                silenceCounter++;

                if (silenceCounter > silenceThreshold)
                {
                    // Silence detected - stop recording (queue to message thread!)
                    // Report duration UP TO when silence started (not including silent tail)
                    auto durationWithSilence = recordedSamples / currentSampleRate;
                    auto durationTrimmed = silenceStartSample / currentSampleRate;

                    DBG("Track " + juce::String(channelNumber) + " SILENCE DETECTED:");
                    DBG("  Total recorded: " + juce::String(durationWithSilence, 2) + "s");
                    DBG("  Trimmed duration: " + juce::String(durationTrimmed, 2) + "s");
                    DBG("  Silence trimmed: " + juce::String(durationWithSilence - durationTrimmed, 2) + "s");

                    recording = false;
                    waitingForTrigger = true;
                    silenceCounter = 0;
                    silenceStartSample = 0;
                    preRollPending = false;
                    preRollPendingSamples = 0; // Reset buffer counter

                    // Start cooldown period to prevent immediate re-trigger
                    cooldownCounter = cooldownThreshold;

                    // Clear sound detector to prevent immediate re-trigger
                    soundDetector.clear();

                    // Stop file and update UI on message thread (NOT audio thread!)
                    juce::MessageManager::callAsync([this, durationTrimmed]()
                    {
                        stopRecordingToFile();  // Safe: on message thread now
                        statusLabel.setText("Captured " + juce::String(durationTrimmed, 2) + "s - cooldown...", 
                                           juce::dontSendNotification);
                    });
                }
            }
            else
            {
                silenceCounter = 0; // Reset silence counter
                silenceStartSample = 0; // Reset silence marker
            }
        }
    }
    // Manual recording mode
    else if (recording && activeWriter.load() != nullptr)
    {
        // Write samples to file (non-blocking FIFO)
        const float* channelData[1] = { samples };
        activeWriter.load()->write(channelData, numSamples);
        recordedSamples += numSamples;
    }
}

void Track::microphoneStarted(double sampleRate, int blockSize)
{
    juce::ScopedLock lock(recordingLock);
    currentSampleRate = sampleRate;

    // Configure sound detector for this sample rate
    soundDetector.setSamplingRate(sampleRate);
    soundDetector.setDefaultThreshold((float)thresholdSlider.getValue());

    // Calculate silence threshold based on actual buffer size and sample rate
    silenceThreshold = static_cast<int>((silenceDuration * sampleRate) / blockSize);

    // Calculate cooldown threshold (0.5 seconds to prevent rapid re-triggering)
    cooldownThreshold = static_cast<int>((0.5f * sampleRate) / blockSize);

    DBG("Track " + juce::String(channelNumber) + ":");
    DBG("  Silence threshold: " + juce::String(silenceThreshold) + 
        " callbacks (" + juce::String(silenceDuration, 1) + "s)");
    DBG("  Cooldown threshold: " + juce::String(cooldownThreshold) + " callbacks (0.5s)");
    DBG("  Detection window: " + juce::String(soundDetector.getDetectionWindow(), 3) + "s");
    DBG("  Crossings threshold: " + juce::String(soundDetector.getCrossingsThreshold()));

    // Update spectrogram with sample rate for frequency range calculation
    spectrogram.setSampleRate(sampleRate);

    // Initialize pre-roll buffer
    int bufferSize = static_cast<int>(currentSampleRate * preRollDuration);
    preRollBuffer.setSize(1, bufferSize);
    preRollBuffer.clear();

    // Allocate ordered buffer larger for file creation delays
    orderedPreRollBuffer.setSize(1, bufferSize + static_cast<int>(currentSampleRate));
    preRollBufferIndex = 0;

    juce::MessageManager::callAsync([this]()
    {
        statusLabel.setText("Ready (" + juce::String(currentSampleRate / 1000.0, 1) + " kHz)", 
                           juce::dontSendNotification);
    });
}

void Track::microphoneStopped()
{
    juce::ScopedLock lock(recordingLock);

    if (recording)
    {
        recording = false;
        juce::MessageManager::callAsync([this]()
        {
            recordButton.setToggleState(false, juce::dontSendNotification);
            recordButton.setButtonText("Record");
            recordButton.setColour(juce::TextButton::buttonColourId, 
                                   getLookAndFeel().findColour(juce::TextButton::buttonColourId));
            statusLabel.setText("Audio device stopped", juce::dontSendNotification);
        });
    }
}

void Track::microphoneError(const juce::String& errorMessage)
{
    DBG("Track " + juce::String(channelNumber) + " received error: " + errorMessage);

    juce::ScopedLock lock(recordingLock);

    // Stop recording if active
    if (recording || armed)
    {
        recording = false;
        armed = false;
        waitingForTrigger = false;

        juce::MessageManager::callAsync([this, errorMessage]()
        {
            recordButton.setToggleState(false, juce::dontSendNotification);
            recordButton.setButtonText("Record");
            recordButton.setColour(juce::TextButton::buttonColourId, 
                                   getLookAndFeel().findColour(juce::TextButton::buttonColourId));

            armButton.setToggleState(false, juce::dontSendNotification);
            armButton.setColour(juce::TextButton::buttonColourId, 
                               getLookAndFeel().findColour(juce::TextButton::buttonColourId));

            statusLabel.setText("ERROR: " + errorMessage, juce::dontSendNotification);
            statusLabel.setColour(juce::Label::textColourId, juce::Colours::red);

            // Flash the status label
            juce::Timer::callAfterDelay(3000, [this]()
            {
                statusLabel.setColour(juce::Label::textColourId, 
                                     getLookAndFeel().findColour(juce::Label::textColourId));
                statusLabel.setText("Ready", juce::dontSendNotification);
            });
        });
    }
}

void Track::saveRecordingToFile()
{
    if (recordedSamples == 0 || currentSampleRate <= 0.0)
        return;

    if (!recordingFolder.exists())
    {
        DBG("Recording folder not set - cannot save");
        return;
    }

    // Get current time
    auto now = juce::Time::getCurrentTime();

    // Create folder structure: <Output>/TrackName/Day/Hour/
    auto dayFolder = now.formatted("%Y%m%d");  // YYMMDD format
    auto hourFolder = now.formatted("%H");      // HH format (00-23)

    auto saveFolder = recordingFolder
        .getChildFile(trackName)
        .getChildFile(dayFolder)
        .getChildFile(hourFolder);

    saveFolder.createDirectory();

    // Create filename: TrackName_YYMMDD_HHMMSS.wav
    auto timestamp = now.formatted("%Y%m%d_%H%M%S");
    auto filename = trackName + "_" + timestamp + ".wav";
    auto outputFile = saveFolder.getChildFile(filename);

    // Create temporary buffer with only recorded samples
    juce::AudioBuffer<float> tempBuffer(1, recordedSamples);
    tempBuffer.copyFrom(0, 0, recordedBuffer, 0, 0, recordedSamples);

    // Save as WAV file
    outputFile.deleteFile(); // Delete if exists

    if (auto fileStream = outputFile.createOutputStream())
    {
        juce::WavAudioFormat wavFormat;

        if (auto writer = wavFormat.createWriterFor(fileStream.get(), 
                                                     currentSampleRate,
                                                     tempBuffer.getNumChannels(),
                                                     24, // 24-bit
                                                     {},
                                                     0))
        {
            fileStream.release(); // Writer now owns the stream

            writer->writeFromAudioSampleBuffer(tempBuffer, 0, tempBuffer.getNumSamples());
            delete writer;

            DBG("Saved recording: " + outputFile.getFullPathName());

            juce::MessageManager::callAsync([this, filename]()
            {
                statusLabel.setText("Saved: " + filename, juce::dontSendNotification);
            });
        }
        else
        {
            DBG("Failed to create WAV writer");
        }
    }
    else
    {
        DBG("Failed to create output stream for: " + outputFile.getFullPathName());
    }
}

void Track::startRecordingToFile()
{
    if (currentSampleRate <= 0.0)
        return;

    if (!recordingFolder.exists())
    {
        DBG("Recording folder not set - cannot start recording");
        return;
    }

    // Get current time
    auto now = juce::Time::getCurrentTime();

    // Create folder structure: <Output>/TrackName/Day/Hour/
    auto dayFolder = now.formatted("%Y%m%d");
    auto hourFolder = now.formatted("%H");

    auto saveFolder = recordingFolder
        .getChildFile(trackName)
        .getChildFile(dayFolder)
        .getChildFile(hourFolder);

    saveFolder.createDirectory();

    // Create filename: TrackName_YYMMDD_HHMMSS.wav
    auto timestamp = now.formatted("%Y%m%d_%H%M%S");
    auto filename = trackName + "_" + timestamp + ".wav";
    auto outputFile = saveFolder.getChildFile(filename);

    // Delete if exists
    outputFile.deleteFile();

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

            // Create threaded writer with as much buffer space as our preroll buffer
            threadedWriter.reset(new juce::AudioFormatWriter::ThreadedWriter(writer, backgroundThread, currentSampleRate * 10));

            // Activate the writer
            const juce::ScopedLock sl(writerLock);
            activeWriter = threadedWriter.get();

            DBG("Started recording to: " + outputFile.getFullPathName());
        }
        else
        {
            DBG("Failed to create WAV writer");
        }
    }
    else
    {
        DBG("Failed to create output stream for: " + outputFile.getFullPathName());
    }
}

void Track::stopRecordingToFile()
{
    // Clear the active writer pointer (audio thread will stop writing)
    {
        const juce::ScopedLock sl(writerLock);
        activeWriter = nullptr;
    }

    // Now delete the writer (flushes remaining data to disk on background thread)
    threadedWriter.reset();

    DBG("Stopped recording");
}
