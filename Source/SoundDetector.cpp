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
    , currentThreshold(defaultThreshold)
{
}

void SoundDetector::setSamplingRate(double sampleRate)
{
    samplingRate = sampleRate;
    updateRingBufferSize();

    // Recalculate envelope coefficients for new sample rate
    setAttackTime(attackTimeMs);
    setReleaseTime(releaseTimeMs);

    updateFilters();
    updateNoiseCoeffs();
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

void SoundDetector::setBandpass(float lowHz, float highHz)
{
    lowCutHz = lowHz;
    highCutHz = highHz;
    if (samplingRate > 0.0)
        updateFilters();
}

void SoundDetector::setAdaptiveEnabled(bool enabled)
{
    adaptiveThreshold = enabled;
    if (!enabled)
        noiseFloor = 0.0f;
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

void SoundDetector::updateNoiseCoeffs()
{
    if (samplingRate > 0.0)
    {
        float riseSamples = (noiseRiseMs / 1000.0f) * static_cast<float>(samplingRate);
        float fallSamples = (noiseFallMs / 1000.0f) * static_cast<float>(samplingRate);
        noiseRiseCoeff = 1.0f - std::exp(-1.0f / riseSamples);
        noiseFallCoeff = 1.0f - std::exp(-1.0f / fallSamples);
    }
}

void SoundDetector::updateFilters()
{
    if (samplingRate <= 0.0)
        return;

    const float fs = static_cast<float>(samplingRate);
    const float Q = 0.70710678f; // Butterworth

    // Clamp cutoffs to a sane range for this sample rate
    const float nyquist = fs * 0.5f;
    float lo = juce::jlimit(20.0f, nyquist * 0.99f, lowCutHz);
    float hi = juce::jlimit(lo + 1.0f, nyquist * 0.99f, highCutHz);

    // High-pass (RBJ cookbook)
    {
        float w0 = juce::MathConstants<float>::twoPi * lo / fs;
        float cosw0 = std::cos(w0);
        float sinw0 = std::sin(w0);
        float alpha = sinw0 / (2.0f * Q);
        float a0 = 1.0f + alpha;

        highPass.b0 = ((1.0f + cosw0) * 0.5f) / a0;
        highPass.b1 = (-(1.0f + cosw0)) / a0;
        highPass.b2 = ((1.0f + cosw0) * 0.5f) / a0;
        highPass.a1 = (-2.0f * cosw0) / a0;
        highPass.a2 = (1.0f - alpha) / a0;
    }

    // Low-pass (RBJ cookbook)
    {
        float w0 = juce::MathConstants<float>::twoPi * hi / fs;
        float cosw0 = std::cos(w0);
        float sinw0 = std::sin(w0);
        float alpha = sinw0 / (2.0f * Q);
        float a0 = 1.0f + alpha;

        lowPass.b0 = ((1.0f - cosw0) * 0.5f) / a0;
        lowPass.b1 = (1.0f - cosw0) / a0;
        lowPass.b2 = ((1.0f - cosw0) * 0.5f) / a0;
        lowPass.a1 = (-2.0f * cosw0) / a0;
        lowPass.a2 = (1.0f - alpha) / a0;
    }

    highPass.reset();
    lowPass.reset();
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

        // Band-pass: keep only energy in the song band before detecting
        if (bandpassEnabled)
        {
            sample = highPass.process(sample);
            sample = lowPass.process(sample);
        }

        float rectified = std::abs(sample);

        // Envelope follower: fast attack, slow release
        if (rectified > envelopeValue)
            envelopeValue += attackCoeff * (rectified - envelopeValue);   // Fast rise
        else
            envelopeValue += releaseCoeff * (rectified - envelopeValue);  // Slow decay

        // Track the running background level (slow rise, faster fall) so the
        // trigger threshold can adapt to each box's noise floor.
        if (adaptiveThreshold)
        {
            if (envelopeValue > noiseFloor)
                noiseFloor += noiseRiseCoeff * (envelopeValue - noiseFloor);
            else
                noiseFloor += noiseFallCoeff * (envelopeValue - noiseFloor);

            currentThreshold = juce::jmax(defaultThreshold, noiseFloor * adaptiveMultiplier);
        }
        else
        {
            currentThreshold = defaultThreshold;
        }

        // Check envelope crossing (not raw audio!)
        bool aboveThreshold = (envelopeValue > currentThreshold);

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
    currentCrossings += newCrossings;
    int totalCrossings = currentCrossings;

    // Every time we fill the detection window, recalculate from scratch to avoid drift
    samplesProcessed += numSamples;
    if (samplesProcessed >= ringBufferSize)
    {
        // Recalculate crossings from scratch
        totalCrossings = countThresholdCrossings();
        currentCrossings = totalCrossings;
        samplesProcessed = 0;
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
        float env = ringBuffer.getSample(0, readPos);

        bool aboveThreshold = (env > currentThreshold);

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
    currentCrossings = 0;
    samplesProcessed = 0;
    envelopeValue = 0.0f; // Reset envelope
    noiseFloor = 0.0f;    // Reset adaptive floor
    currentThreshold = defaultThreshold;
    highPass.reset();
    lowPass.reset();
    lastRejectedCrossings = 0; // Reset debug tracking
}

void SoundDetector::reset()
{
    clear();
}
