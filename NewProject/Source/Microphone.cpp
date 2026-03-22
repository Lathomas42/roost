/*
  ==============================================================================

    Microphone.cpp
    Created: 28 Feb 2026 11:25:45am
    Author:  Latho

  ==============================================================================
*/

#include "Microphone.h"

Microphone::Microphone()
{
}

Microphone::~Microphone()
{
}

void Microphone::addListener(MicrophoneListener* listener, int channelNumber)
{
    juce::ScopedLock lock(listenerLock);

    removeListener(listener);

    // if the microphone is already started, call microphone started on the listener
	if (numActiveChannels > 0)
    {
        listener->microphoneStarted(currentSampleRate, currentBlockSize);
    }

    listeners.push_back({listener, channelNumber});
}

void Microphone::removeListener(MicrophoneListener* listener)
{
    juce::ScopedLock lock(listenerLock);

    listeners.erase(std::remove_if(listeners.begin(), listeners.end(),
        [listener](const ListenerInfo& info) { return info.listener == listener; }),
        listeners.end());
}

void Microphone::audioDeviceIOCallbackWithContext(const float* const* inputChannelData,
    int numInputChannels,
    float* const* outputChannelData,
    int numOutputChannels,
    int numSamples,
    const juce::AudioIODeviceCallbackContext& context)
{
    for (int i = 0; i < numOutputChannels; ++i)
        if (outputChannelData[i] != nullptr)
            juce::FloatVectorOperations::clear(outputChannelData[i], numSamples);

    juce::ScopedLock lock(listenerLock);

    for (const auto& listenerInfo : listeners)
    {
        if (listenerInfo.channelNumber < numInputChannels && 
            inputChannelData[listenerInfo.channelNumber] != nullptr)
        {
            listenerInfo.listener->audioDataReceived(
                listenerInfo.channelNumber,
                inputChannelData[listenerInfo.channelNumber],
                numSamples);
        }
    }
}

void Microphone::audioDeviceAboutToStart(juce::AudioIODevice* device)
{
    numActiveChannels = device->getActiveInputChannels().countNumberOfSetBits();
    currentSampleRate = device->getCurrentSampleRate();
    currentBlockSize = device->getCurrentBufferSizeSamples();

    juce::ScopedLock lock(listenerLock);

    for (const auto& listenerInfo : listeners)
    {
        listenerInfo.listener->microphoneStarted(currentSampleRate, currentBlockSize);
    }
}

void Microphone::audioDeviceStopped()
{
    juce::ScopedLock lock(listenerLock);

    for (const auto& listenerInfo : listeners)
    {
        listenerInfo.listener->microphoneStopped();
    }

    numActiveChannels = 0;
    currentSampleRate = 0.0;
    currentBlockSize = 0;
}
