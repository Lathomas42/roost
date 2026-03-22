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

	void toggleRecording();
	void toggleArmed();
	bool isRecording() const { return recording; }
	bool isArmed() const { return armed; }

	// Settings getters for persistence
	float getThreshold() const { return (float)thresholdSlider.getValue(); }
	float getPreRollDuration() const { return preRollDuration; }
	int getSpectrogramSpeed() const { return spectrogramSpeedSelector.getSelectedId(); }
	void setSpectrogramSpeed(int speed) { spectrogramSpeedSelector.setSelectedId(speed, juce::dontSendNotification); }
	void setThresholdValue(float value) { thresholdSlider.setValue(value, juce::dontSendNotification); }
	void setPreRollValue(float value) { preRollSlider.setValue(value, juce::dontSendNotification); }

    void audioDataReceived(int channelNum, const float* samples, int numSamples) override;
    void microphoneStarted(double sampleRate, int blockSize) override;
    void microphoneStopped() override;

private:
	Microphone& microphone;
	int channelNumber;
	bool recording = false;
	bool armed = false;
	bool waitingForTrigger = false;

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

	LevelMeter levelMeter;
	SpectrogramComponent spectrogram;

	juce::AudioBuffer<float> recordedBuffer;
	int recordedSamples = 0;
	double currentSampleRate = 0.0;

	// Ring buffer for pre-roll capture
	juce::AudioBuffer<float> preRollBuffer;
	int preRollBufferIndex = 0;
	float preRollDuration = 0.5f; // 500ms default
	int silenceCounter = 0;
	static constexpr int silenceThreshold = 50; // ~2 seconds at 48kHz/512 buffer

	juce::CriticalSection recordingLock;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Track)
};
