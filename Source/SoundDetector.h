/*
  ==============================================================================

    SoundDetector.h
    Created: 23 Mar 2026
    Author:  Latho

    Detects bird song by looking for rapid amplitude modulation (fast syllables
    in sequence). Signal path per sample:

        raw -> band-pass (reject out-of-band noise) -> rectify -> envelope
            -> compare against threshold -> count threshold crossings in window

    A detection fires when the number of envelope crossings inside the detection
    window reaches the crossings threshold. The threshold can optionally adapt to
    the running background noise floor so that quiet boxes trigger as reliably as
    loud ones without per-box hand tuning.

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

    // Band-pass edges - matches the song band shown on the spectrogram
    static constexpr float DEFAULT_LOW_CUT = 500.0f;             // Hz - reject low-frequency rumble/handling noise
    static constexpr float DEFAULT_HIGH_CUT = 8000.0f;           // Hz - upper edge of the song band

    // Adaptive threshold: effective threshold = max(manual threshold, noiseFloor * multiplier)
    static constexpr float DEFAULT_ADAPTIVE_MULTIPLIER = 4.0f;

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

    // Band-pass pre-filter (removes energy outside the song band before detection)
    void setBandpassEnabled(bool enabled) { bandpassEnabled = enabled; }
    void setBandpass(float lowHz, float highHz);
    bool getBandpassEnabled() const { return bandpassEnabled; }

    // Adaptive threshold tracking (relative to the running background level)
    void setAdaptiveEnabled(bool enabled);
    bool getAdaptiveEnabled() const { return adaptiveThreshold; }
    void setAdaptiveMultiplier(float multiplier) { adaptiveMultiplier = juce::jmax(1.0f, multiplier); }

    // Live values (audio thread only) - useful for display/diagnostics
    float getNoiseFloor() const { return noiseFloor; }
    float getEffectiveThreshold() const { return currentThreshold; }
    // Current smoothed envelope value. Comparing this to getEffectiveThreshold()
    // gives a band-limited, adaptively-thresholded "is there song-band energy
    // right now" signal - used by Track for offset detection so onset and
    // offset share one consistent signal instead of two unrelated ones.
    float getEnvelopeValue() const { return envelopeValue; }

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
    void updateFilters();
    void updateNoiseCoeffs();
    int countThresholdCrossings() const;

    // Second-order (biquad) filter in transposed direct form II - real-time safe.
    struct Biquad
    {
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
        float z1 = 0.0f, z2 = 0.0f;

        inline float process(float x) noexcept
        {
            float y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }

        void reset() noexcept { z1 = 0.0f; z2 = 0.0f; }
    };

    float detectionWindow;
    float defaultThreshold;
    int crossingsThreshold;
    double samplingRate = 0.0;

    // Band-pass pre-filter (high-pass then low-pass = band-pass)
    bool bandpassEnabled = true;
    float lowCutHz = DEFAULT_LOW_CUT;
    float highCutHz = DEFAULT_HIGH_CUT;
    Biquad highPass;
    Biquad lowPass;

    // Adaptive noise-floor tracking
    bool adaptiveThreshold = true;
    float adaptiveMultiplier = DEFAULT_ADAPTIVE_MULTIPLIER;
    float noiseFloor = 0.0f;
    float noiseRiseCoeff = 0.0f;   // slow rise (tracks background, ignores song transients)
    float noiseFallCoeff = 0.0f;   // faster fall (settles back to a quieter baseline)
    float noiseRiseMs = 2000.0f;
    float noiseFallMs = 300.0f;
    float currentThreshold = DEFAULT_THRESHOLD; // effective threshold last used (audio thread)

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
    int currentCrossings = 0;
    int samplesProcessed = 0;

    // Detection state (set on audio thread, consumed on audio thread)
    std::atomic<bool> detected{ false };
    bool previousAboveThreshold = false;

    // Debug: Track last rejection (avoid spam)
    int lastRejectedCrossings = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SoundDetector)
};
