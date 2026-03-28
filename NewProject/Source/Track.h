/*
  ==============================================================================

    Track.h
    Created: 28 Feb 2026 11:30:00am
    Author:  Latho

  ==============================================================================
*/

#pragma once
#include <JuceHeader.h>
#include "Microphone.h"
#include "SpectrogramComponent.h"
#include "LevelMeter.h"
#include "SoundDetector.h"

class Track : public juce::Component, public MicrophoneListener
{
public:
    Track(Microphone& mic, int channelNum);
    ~Track() override;

    void paint(juce::Graphics& g) override;
    void resized() override;

	int getChannelNumber() const { return channelNumber; }
	void setChannelNumber(int newChannel);
	void setChannelSpeed(int speed);
	void setAmplitudeThreshold(float threshold);
	void setPreRollDuration(float seconds);
	void setRecordingFolder(const juce::File& folder) { recordingFolder = folder; }

	void toggleRecording();
	void toggleArmed();
	bool isRecording() const { return recording; }
	bool isArmed() const { return armed; }

	// Settings getters for persistence
	juce::String getTrackName() const { return trackName; }
	void setTrackName(const juce::String& name) { trackName = name; trackNameEditor.setText(name, juce::dontSendNotification); }
	float getThreshold() const { return (float)thresholdSlider.getValue(); }
	float getPreRollDuration() const { return preRollDuration; }
	float getDetectionWindow() const { return (float)detectionWindowSlider.getValue(); }
	int getCrossingsThreshold() const { return (int)crossingsSlider.getValue(); }
	int getSpectrogramSpeed() const { return spectrogramSpeedSelector.getSelectedId(); }
	void setSpectrogramSpeed(int speed) { spectrogramSpeedSelector.setSelectedId(speed, juce::dontSendNotification); }
	void setThresholdValue(float value) { thresholdSlider.setValue(value, juce::dontSendNotification); }
	void setPreRollValue(float value) { preRollSlider.setValue(value, juce::dontSendNotification); }
	void setDetectionWindowValue(float value) { detectionWindowSlider.setValue(value, juce::dontSendNotification); }
	void setCrossingsThresholdValue(int value) { crossingsSlider.setValue(value, juce::dontSendNotification); }

	void audioDataReceived(int channelNum, const float* samples, int numSamples) override;
	void microphoneStarted(double sampleRate, int blockSize) override;
	void microphoneStopped() override;
	void microphoneError(const juce::String& errorMessage) override;

	void saveRecordingToFile();
	void startRecordingToFile();
	void stopRecordingToFile();

private:
	Microphone& microphone;
	int channelNumber;
	bool recording = false;
	bool armed = false;
	bool waitingForTrigger = false;
	juce::String trackName = "Track";
	juce::File recordingFolder;

	juce::Label trackNameLabel{ {}, "Name:" };
	juce::TextEditor trackNameEditor;
	juce::ComboBox channelSelector;
	juce::ComboBox spectrogramSpeedSelector;
	juce::TextButton recordButton{ "Record" };
	juce::TextButton armButton{ "Arm" };
	juce::Label channelLabel{ {}, "Channel:" };
	juce::Label statusLabel{ {}, "Ready" };
	juce::Label thresholdLabel{ {}, "Threshold:" };
	juce::Slider thresholdSlider;
	juce::Label preRollLabel{ {}, "Pre-roll:" };
	juce::Slider preRollSlider;
	juce::Label detectionWindowLabel{ {}, "Det. Window:" };
	juce::Slider detectionWindowSlider;
	juce::Label crossingsLabel{ {}, "Crossings:" };
	juce::Slider crossingsSlider;

	LevelMeter levelMeter;
	SpectrogramComponent spectrogram;
	SoundDetector soundDetector;

	juce::AudioBuffer<float> recordedBuffer;
	int recordedSamples = 0;
	double currentSampleRate = 0.0;

	// Ring buffer for pre-roll capture
	juce::AudioBuffer<float> preRollBuffer;
	juce::AudioBuffer<float> orderedPreRollBuffer; // Pre-allocated for reordering pre-roll
	int preRollBufferIndex = 0;
	float preRollDuration = 0.5f; // 500ms default
	bool preRollPending = false; // Flag to indicate pre-roll needs writing
	int preRollPendingSamples = 0; // How many samples in orderedPreRollBuffer to write (can grow beyond pre-roll size)
	int silenceCounter = 0;
	int silenceStartSample = 0; // Sample count when silence first detected (for trimming)
	int silenceThreshold = 50; // Calculated in microphoneStarted() based on sample rate
	static constexpr float silenceDuration = 0.3f; // Shorter silence detection (300ms instead of 2s)
	int cooldownCounter = 0; // Prevent immediate re-trigger after stopping
	int cooldownThreshold = 50; // ~0.5s cooldown period

	// Background thread for file I/O
	juce::TimeSliceThread backgroundThread{ "Track File Writer" };
	std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> threadedWriter;
	std::atomic<juce::AudioFormatWriter::ThreadedWriter*> activeWriter{ nullptr };
	juce::CriticalSection writerLock;

	juce::CriticalSection recordingLock;

	JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Track)
};
