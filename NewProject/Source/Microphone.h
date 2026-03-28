/*
  ==============================================================================

	Microphone.h
	Created: 28 Feb 2026 11:25:45am
	Author:  Latho

  ==============================================================================
*/

#pragma once
#include <JuceHeader.h>

class MicrophoneListener 
{
public:
	virtual ~MicrophoneListener() = default;

	virtual void audioDataReceived(int channelNumber, const float* data, int numSamples) = 0;
	virtual void microphoneStarted(double sampleRate, int blockSize) {}
	virtual void microphoneStopped() {}
	virtual void microphoneError(const juce::String& errorMessage) {}
};

class Microphone : public juce::AudioIODeviceCallback
{
public:
	Microphone();
	~Microphone() override;

	void addListener(MicrophoneListener* listener, int channelNumber);
	void removeListener(MicrophoneListener* listener);

	int getNumActiveChannels() const { return numActiveChannels; }
	double getSampleRate() const { return currentSampleRate; }
	int getBlockSize() const { return currentBlockSize; }
	uint64_t getCallbackCounter() const { return callbackCounter.load(std::memory_order_relaxed); }

	void audioDeviceIOCallbackWithContext(const float* const* inputChannelData,
		int numInputChannels,
		float* const* outputChannelData,
		int numOutputChannels,
		int numSamples,
		const juce::AudioIODeviceCallbackContext& context) override;

	void audioDeviceAboutToStart(juce::AudioIODevice* device) override;
	void audioDeviceStopped() override;
	void audioDeviceError(const juce::String& errorMessage) override;

private:
	struct ListenerInfo
	{
		MicrophoneListener* listener;
		int channelNumber;
	};

	std::vector<ListenerInfo> listeners;
	juce::CriticalSection listenerLock;

	int numActiveChannels = 0;
	double currentSampleRate = 0.0;
	int currentBlockSize = 0;

	// Watchdog for detecting frozen audio
	std::atomic<uint64_t> callbackCounter{ 0 };
	std::atomic<uint64_t> lastCallbackCount{ 0 };
	juce::Time lastCallbackTime;

	void checkForFrozenAudio();

	JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Microphone)
};