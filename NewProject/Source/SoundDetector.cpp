/*
  ==============================================================================

    SoundDetector.cpp
    Created: 23 Mar 2026
    Author:  Latho

  ==============================================================================
*/

#include "SoundDetector.h"

SoundDetector::SoundDetector(float detectionWindow, float defaultThreshold, int crossingsThreshold)
    : detectionWindow(detectionWindow)
    , defaultThreshold(defaultThreshold)
    , crossingsThreshold(crossingsThreshold)
{
}

void SoundDetector::setSamplingRate(double sampleRate)
{
    samplingRate = sampleRate;
    updateRingBufferSize();

    // Recalculate envelope coefficients for new sample rate
    setAttackTime(attackTimeMs);
    setReleaseTime(releaseTimeMs);
}

void SoundDetector::setDetectionWindow(float seconds)
{
    detectionWindow = seconds;
    if (samplingRate > 0.0)
        updateRingBufferSize();
}

void SoundDetector::setDefaultThreshold(float threshold)
{
    defaultThreshold = threshold;
}

void SoundDetector::setCrossingsThreshold(int crossings)
{
    crossingsThreshold = crossings;
}

void SoundDetector::setAttackTime(float milliseconds)
{
    attackTimeMs = milliseconds;
    if (samplingRate > 0.0)
    {
        // Calculate coefficient for exponential smoothing
        // tau = time constant, attackCoeff = exp(-1 / (tau * sampleRate))
        float tauSamples = (milliseconds / 1000.0f) * static_cast<float>(samplingRate);
        attackCoeff = 1.0f - std::exp(-1.0f / tauSamples);
    }
}

void SoundDetector::setReleaseTime(float milliseconds)
{
    releaseTimeMs = milliseconds;
    if (samplingRate > 0.0)
    {
        float tauSamples = (milliseconds / 1000.0f) * static_cast<float>(samplingRate);
        releaseCoeff = 1.0f - std::exp(-1.0f / tauSamples);
    }
}

void SoundDetector::updateRingBufferSize()
{
    int newSize = static_cast<int>(detectionWindow * samplingRate);
    if (newSize != ringBufferSize)
    {
        ringBufferSize = newSize;
        ringBuffer.setSize(1, ringBufferSize);
        clear();
    }
}

bool SoundDetector::processBuffer(const float* samples, int numSamples)
{
    if (ringBufferSize == 0)
        return false;

    int newCrossings = 0;

    // Process each sample: calculate envelope and detect crossings
    for (int i = 0; i < numSamples; ++i)
    {
        float sample = samples[i];
        float rectified = std::abs(sample);

        // Envelope follower: fast attack, slow release
        if (rectified > envelopeValue)
            envelopeValue += attackCoeff * (rectified - envelopeValue);   // Fast rise
        else
            envelopeValue += releaseCoeff * (rectified - envelopeValue);  // Slow decay

        // Check envelope crossing (not raw audio!)
        bool aboveThreshold = (envelopeValue > defaultThreshold);

        // Count crossing if state changed
        if (ringBufferFilled && aboveThreshold != previousAboveThreshold)
            newCrossings++;

        previousAboveThreshold = aboveThreshold;

        // Write envelope value to ring buffer (not raw audio!)
        ringBuffer.setSample(0, ringBufferWritePos, envelopeValue);
        ringBufferWritePos = (ringBufferWritePos + 1) % ringBufferSize;

        // Mark as filled once we've written a full buffer
        if (ringBufferWritePos == 0)
            ringBufferFilled = true;
    }

    // Only count after ring buffer is filled
    if (!ringBufferFilled)
        return false;

    // Add new crossings to counter
    int totalCrossings = currentCrossings.fetch_add(newCrossings, std::memory_order_relaxed) + newCrossings;

    // Every time we fill the detection window, recalculate from scratch to avoid drift
    int processed = samplesProcessed.fetch_add(numSamples, std::memory_order_relaxed) + numSamples;
    if (processed >= ringBufferSize)
    {
        // Recalculate crossings from scratch
        totalCrossings = countThresholdCrossings();
        currentCrossings.store(totalCrossings, std::memory_order_relaxed);
        samplesProcessed.store(0, std::memory_order_relaxed);
    }

    // Check if we've exceeded the crossings threshold
    bool nowDetected = (totalCrossings >= crossingsThreshold);

    if (nowDetected)
    {
        detected.store(true, std::memory_order_release);

        if (lastRejectedCrossings > 0)
        {
            DBG("SoundDetector: TRIGGERED with " + juce::String(totalCrossings) + " crossings!");
            lastRejectedCrossings = 0;
        }
    }
    else if (totalCrossings > 0 && totalCrossings != lastRejectedCrossings)
    {
        // Log only when crossing count changes (avoid spam)
        DBG("SoundDetector: " + juce::String(totalCrossings) + " crossings (need " + 
            juce::String(crossingsThreshold) + ") - REJECTED");
        lastRejectedCrossings = totalCrossings;
    }

    return nowDetected;
}

int SoundDetector::countThresholdCrossings() const
{
    int crossings = 0;
    bool prevAboveThreshold = false;

    // Read envelope values from ring buffer in chronological order
    // Start from current write position (oldest data) and wrap around
    for (int i = 0; i < ringBufferSize; ++i)
    {
        int readPos = (ringBufferWritePos + i) % ringBufferSize;
        float envelopeValue = ringBuffer.getSample(0, readPos);

        bool aboveThreshold = (envelopeValue > defaultThreshold);

        // Count transitions (both rising and falling edges)
        if (i > 0 && aboveThreshold != prevAboveThreshold)
            crossings++;

        prevAboveThreshold = aboveThreshold;
    }

    return crossings;
}

bool SoundDetector::consumeDetection()
{
    return detected.exchange(false, std::memory_order_acq_rel);
}

void SoundDetector::clear()
{
    ringBuffer.clear();
    ringBufferWritePos = 0;
    ringBufferFilled = false;
    detected.store(false, std::memory_order_release);
    previousAboveThreshold = false;
    currentCrossings.store(0, std::memory_order_release);
    samplesProcessed.store(0, std::memory_order_release);
    envelopeValue = 0.0f; // Reset envelope
    lastRejectedCrossings = 0; // Reset debug tracking
}

void SoundDetector::reset()
{
    clear();
}
