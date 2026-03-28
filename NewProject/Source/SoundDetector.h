/*
  ==============================================================================

    SoundDetector.h
    Created: 23 Mar 2026
    Author:  Latho

  ==============================================================================
*/

#pragma once
#include <JuceHeader.h>

class SoundDetector
{
public:
    // Default parameters
    static constexpr float DEFAULT_DETECTION_WINDOW = 0.1f;      // 100ms window
    static constexpr float DEFAULT_THRESHOLD = 0.1f;             // 10% amplitude
    static constexpr int DEFAULT_CROSSINGS_THRESHOLD = 3;        // 3 envelope crossings (much fewer than raw audio!)

    SoundDetector(float detectionWindow = DEFAULT_DETECTION_WINDOW,
                  float defaultThreshold = DEFAULT_THRESHOLD,
                  int crossingsThreshold = DEFAULT_CROSSINGS_THRESHOLD);

    ~SoundDetector() = default;

    // Configuration
    void setSamplingRate(double sampleRate);
    void setDetectionWindow(float seconds);
    void setDefaultThreshold(float threshold);
    void setCrossingsThreshold(int crossings);
    
    float getDetectionWindow() const { return detectionWindow; }
    float getDefaultThreshold() const { return defaultThreshold; }
    int getCrossingsThreshold() const { return crossingsThreshold; }

    // Envelope follower parameters (controls smoothing)
    void setAttackTime(float milliseconds);   // How fast envelope rises (1-50ms)
    void setReleaseTime(float milliseconds);  // How fast envelope falls (10-200ms)

    // Process audio data (real-time safe after initialization)
    bool processBuffer(const float* samples, int numSamples);

    // Check if detection occurred (doesn't consume the detection)
    bool isDetected() const { return detected; }
    
    // Consume the detection flag
    bool consumeDetection();

    // Reset state
    void clear();
    void reset();

private:
    void updateRingBufferSize();
    int countThresholdCrossings() const;

    float detectionWindow;
    float defaultThreshold;
    int crossingsThreshold;
    double samplingRate = 0.0;

    // Ring buffer for envelope values (not raw audio!)
    juce::AudioBuffer<float> ringBuffer;
    int ringBufferWritePos = 0;
    int ringBufferSize = 0;
    bool ringBufferFilled = false;

    // Envelope follower state
    float envelopeValue = 0.0f;
    float attackCoeff = 0.99f;   // Fast rise (computed from attackTimeMs)
    float releaseCoeff = 0.995f; // Slower decay (computed from releaseTimeMs)
    float attackTimeMs = 5.0f;   // 5ms attack time (fast for transients)
    float releaseTimeMs = 50.0f; // 50ms release time (smooth for bird songs)

    // Incremental crossing counter (avoid scanning entire buffer every callback)
    std::atomic<int> currentCrossings{ 0 };
    std::atomic<int> samplesProcessed{ 0 };

    // Detection state
    std::atomic<bool> detected{ false };
    bool previousAboveThreshold = false;

    // Debug: Track last rejection (avoid spam)
    int lastRejectedCrossings = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SoundDetector)
};
