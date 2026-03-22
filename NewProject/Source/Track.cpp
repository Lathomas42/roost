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
	microphone.addListener(this, channelNumber);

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
	thresholdSlider.onValueChange = [this]() { setAmplitudeThreshold((float)thresholdSlider.getValue()); };

	addAndMakeVisible(preRollLabel);

	addAndMakeVisible(preRollSlider);
	preRollSlider.setRange(0.1, 2.0, 0.1);
	preRollSlider.setValue(0.5);
	preRollSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 50, 20);
	preRollSlider.setTextValueSuffix(" s");
	preRollSlider.onValueChange = [this]() { setPreRollDuration((float)preRollSlider.getValue()); };

	addAndMakeVisible(levelMeter);

	addAndMakeVisible(spectrogram);

	addAndMakeVisible(statusLabel);
	statusLabel.setJustificationType(juce::Justification::centred);
}

Track::~Track()
{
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
	channelLabel.setBounds(topRow.removeFromLeft(60));
	channelSelector.setBounds(topRow.removeFromLeft(120));

	topRow.removeFromLeft(10);
	recordButton.setBounds(topRow.removeFromLeft(80));
	topRow.removeFromLeft(5);
	armButton.setBounds(topRow.removeFromLeft(60));

	bounds.removeFromTop(5);
	auto thresholdRow = bounds.removeFromTop(25);
	thresholdLabel.setBounds(thresholdRow.removeFromLeft(70));
	thresholdSlider.setBounds(thresholdRow.removeFromLeft(130));
	thresholdRow.removeFromLeft(10);
	preRollLabel.setBounds(thresholdRow.removeFromLeft(60));
	preRollSlider.setBounds(thresholdRow);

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
        preRollBufferIndex = 0;
    }
}

void Track::toggleRecording()
{
    if (recording)
    {
        // Stop recording
        juce::ScopedLock lock(recordingLock);

        recording = false;
        waitingForTrigger = false;
        recordButton.setButtonText("Record");
        recordButton.setColour(juce::TextButton::buttonColourId, 
                               getLookAndFeel().findColour(juce::TextButton::buttonColourId));

        statusLabel.setText("Recorded " + juce::String(recordedSamples / currentSampleRate, 2) + " seconds", 
                           juce::dontSendNotification);
    }
    else
    {
        // Start manual recording (not armed mode)
        juce::ScopedLock lock(recordingLock);

        if (currentSampleRate > 0.0)
        {
            recordedBuffer.setSize(1, static_cast<int>(currentSampleRate * 300)); // 5 minutes max
            recordedBuffer.clear();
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

        // Initialize pre-roll buffer
        if (currentSampleRate > 0.0)
        {
            int bufferSize = static_cast<int>(currentSampleRate * preRollDuration);
            preRollBuffer.setSize(1, bufferSize);
            preRollBuffer.clear();
            preRollBufferIndex = 0;

            recordedBuffer.setSize(1, static_cast<int>(currentSampleRate * 300)); // 5 minutes max
        }

        statusLabel.setText("Armed - waiting for trigger...", juce::dontSendNotification);
    }
    else
    {
        // Disable armed mode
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
    // Calculate RMS level
    float sumSquares = 0.0f;
    for (int i = 0; i < numSamples; ++i)
    {
        sumSquares += samples[i] * samples[i];
    }
    float rms = std::sqrt(sumSquares / numSamples);

    // Update level meter
    levelMeter.setLevel(rms);

    // Feed samples to spectrogram
    for (int i = 0; i < numSamples; ++i)
        spectrogram.pushNextSampleIntoFifo(samples[i]);

    juce::ScopedLock lock(recordingLock);

    // Armed mode - threshold-triggered recording
    if (armed)
    {
        // Always update pre-roll buffer when armed
        if (preRollBuffer.getNumSamples() > 0)
        {
            for (int i = 0; i < numSamples; ++i)
            {
                preRollBuffer.setSample(0, preRollBufferIndex, samples[i]);
                preRollBufferIndex = (preRollBufferIndex + 1) % preRollBuffer.getNumSamples();
            }
        }

        auto threshold = thresholdSlider.getValue();

        if (waitingForTrigger && rms > threshold)
        {
            // Threshold crossed - start recording!
            recording = true;
            waitingForTrigger = false;
            recordedSamples = 0;
            silenceCounter = 0;

            // Copy pre-roll buffer to start of recording
            if (preRollBuffer.getNumSamples() > 0)
            {
                int preRollSamples = preRollBuffer.getNumSamples();

                // Copy from ring buffer position to end
                int samplesFromIndexToEnd = preRollSamples - preRollBufferIndex;
                recordedBuffer.copyFrom(0, 0, preRollBuffer, 0, preRollBufferIndex, samplesFromIndexToEnd);

                // Copy from start to ring buffer position
                recordedBuffer.copyFrom(0, samplesFromIndexToEnd, preRollBuffer, 0, 0, preRollBufferIndex);

                recordedSamples = preRollSamples;
            }

            juce::MessageManager::callAsync([this]()
            {
                statusLabel.setText("Recording (triggered)...", juce::dontSendNotification);
            });
        }

        if (recording)
        {
            // Currently recording - append samples
            if (recordedSamples + numSamples < recordedBuffer.getNumSamples())
            {
                recordedBuffer.copyFrom(0, recordedSamples, samples, numSamples);
                recordedSamples += numSamples;
            }

            // Check for silence to auto-stop
            if (rms < threshold * 0.5f) // Hysteresis - stop at half threshold
            {
                silenceCounter++;

                if (silenceCounter > silenceThreshold)
                {
                    // Silence detected - stop and prepare for next trigger
                    recording = false;
                    waitingForTrigger = true;
                    silenceCounter = 0;

                    auto duration = recordedSamples / currentSampleRate;

                    juce::MessageManager::callAsync([this, duration]()
                    {
                        statusLabel.setText("Captured " + juce::String(duration, 2) + "s - waiting for trigger...", 
                                           juce::dontSendNotification);
                    });
                }
            }
            else
            {
                silenceCounter = 0; // Reset silence counter
            }
        }
    }
    // Manual recording mode
    else if (recording && recordedSamples + numSamples < recordedBuffer.getNumSamples())
    {
        recordedBuffer.copyFrom(0, recordedSamples, samples, numSamples);
        recordedSamples += numSamples;
    }
}

void Track::microphoneStarted(double sampleRate, int blockSize)
{
    juce::ScopedLock lock(recordingLock);
    currentSampleRate = sampleRate;

    // Update spectrogram with sample rate for frequency range calculation
    spectrogram.setSampleRate(sampleRate);

    // Initialize pre-roll buffer
    int bufferSize = static_cast<int>(currentSampleRate * preRollDuration);
    preRollBuffer.setSize(1, bufferSize);
    preRollBuffer.clear();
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
