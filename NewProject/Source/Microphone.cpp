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
    auto startTime = juce::Time::getHighResolutionTicks();

    for (int i = 0; i < numOutputChannels; ++i)
        if (outputChannelData[i] != nullptr)
            juce::FloatVectorOperations::clear(outputChannelData[i], numSamples);

    // Increment watchdog counter to detect frozen audio
    callbackCounter.fetch_add(1, std::memory_order_relaxed);
    lastCallbackTime = juce::Time::getCurrentTime();

    // Make a local copy of listeners to minimize lock time and prevent deadlock
    std::vector<ListenerInfo> localListeners;
    {
        juce::ScopedLock lock(listenerLock);
        localListeners = listeners;
    }
    // Lock is now released before processing listeners

    for (const auto& listenerInfo : localListeners)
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

    // Log if callback took too long (more than 50% of buffer time)
    auto endTime = juce::Time::getHighResolutionTicks();
    auto elapsedMs = juce::Time::highResolutionTicksToSeconds(endTime - startTime) * 1000.0;
    auto bufferTimeMs = (numSamples / currentSampleRate) * 1000.0;

    if (elapsedMs > bufferTimeMs * 0.5)
    {
        DBG("!!! SLOW AUDIO CALLBACK !!!");
        DBG("  Callback time: " + juce::String(elapsedMs, 2) + " ms");
        DBG("  Buffer time: " + juce::String(bufferTimeMs, 2) + " ms");
        DBG("  Listeners: " + juce::String((int)localListeners.size()));
    }
}

void Microphone::audioDeviceAboutToStart(juce::AudioIODevice* device)
{
    numActiveChannels = device->getActiveInputChannels().countNumberOfSetBits();
    currentSampleRate = device->getCurrentSampleRate();
    currentBlockSize = device->getCurrentBufferSizeSamples();

    // Reset watchdog counters
    callbackCounter = 0;
    lastCallbackCount = 0;
    lastCallbackTime = juce::Time::getCurrentTime();

    DBG("Audio device starting:");
    DBG("  Device: " + device->getName());
    DBG("  Sample Rate: " + juce::String(currentSampleRate));
    DBG("  Buffer Size: " + juce::String(currentBlockSize));
    DBG("  Active Channels: " + juce::String(numActiveChannels));

    juce::ScopedLock lock(listenerLock);

    for (const auto& listenerInfo : listeners)
    {
        try
        {
            listenerInfo.listener->microphoneStarted(currentSampleRate, currentBlockSize);
        }
        catch (const std::exception& e)
        {
            DBG("Exception in microphoneStarted: " + juce::String(e.what()));
        }
    }
}

void Microphone::audioDeviceStopped()
{
    auto timeSinceLastCallback = juce::Time::getCurrentTime() - lastCallbackTime;

    DBG("!!! AUDIO DEVICE STOPPED !!!");
    DBG("  Total callbacks received: " + juce::String((int)callbackCounter.load()));
    DBG("  Time since last callback: " + juce::String(timeSinceLastCallback.inMilliseconds()) + " ms");
    DBG("  Time: " + juce::Time::getCurrentTime().toString(true, true));

    juce::ScopedLock lock(listenerLock);

    for (const auto& listenerInfo : listeners)
    {
        try
        {
            listenerInfo.listener->microphoneStopped();
        }
        catch (const std::exception& e)
        {
            DBG("Exception in microphoneStopped: " + juce::String(e.what()));
        }
    }

    numActiveChannels = 0;
    currentSampleRate = 0.0;
    currentBlockSize = 0;
    callbackCounter = 0;
}

void Microphone::audioDeviceError(const juce::String& errorMessage)
{
    DBG("!!! AUDIO DEVICE ERROR CALLBACK !!!");
    DBG("Error: " + errorMessage);
    DBG("Time: " + juce::Time::getCurrentTime().toString(true, true));
    DBG("Callbacks received: " + juce::String((int)callbackCounter.load()));
    DBG("This means ASIO driver reported an error before dying");

    juce::ScopedLock lock(listenerLock);

    for (const auto& listenerInfo : listeners)
    {
        try
        {
            listenerInfo.listener->microphoneError(errorMessage);
        }
        catch (const std::exception& e)
        {
            DBG("Exception in microphoneError: " + juce::String(e.what()));
        }
    }
}

void Microphone::checkForFrozenAudio()
{
    auto currentCount = callbackCounter.load();
    auto previousCount = lastCallbackCount.load();

    // If count hasn't changed, audio might be frozen
    if (currentCount == previousCount && previousCount > 0)
    {
        auto timeSinceLastCallback = juce::Time::getCurrentTime() - lastCallbackTime;

        if (timeSinceLastCallback.inSeconds() > 5.0)
        {
            DBG("!!! WARNING: Audio callbacks may be frozen !!!");
            DBG("  Last callback: " + juce::String(timeSinceLastCallback.inSeconds()) + " seconds ago");
            DBG("  Callback count: " + juce::String((int)currentCount));

            // Notify listeners
            juce::ScopedLock lock(listenerLock);
            for (const auto& listenerInfo : listeners)
            {
                try
                {
                    listenerInfo.listener->microphoneError("Audio callbacks appear to be frozen");
                }
                catch (const std::exception& e)
                {
                    DBG("Exception notifying frozen audio: " + juce::String(e.what()));
                }
            }
        }
    }

    lastCallbackCount = currentCount;
}
