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

    // Set by the owner (MainComponent) so the track can ask to be removed.
    std::function<void()> onRemoveRequested;

    void toggleRecording();
    void toggleArmed();
    void setArmed(bool shouldArm);   // for "Arm all / Disarm all"
    void stopEverything();           // for "Stop all"
    bool isRecording() const { return recording; }
    bool isArmed() const { return armed; }

    // Settings getters for persistence
    juce::String getTrackName() const { return trackName; }
    void setTrackName(const juce::String& name) { trackName = name; trackNameEditor.setText(name, juce::dontSendNotification); }
    float getThreshold() const { return (float)thresholdSlider.getValue(); }
    float getPreRollDuration() const { return preRollDuration; }
    float getDetectionWindow() const { return (float)detectionWindowSlider.getValue(); }
    int getCrossingsThreshold() const { return (int)crossingsSlider.getValue(); }
    float getSilenceDuration() const { return (float)silenceSlider.getValue(); }
    bool getAdaptiveEnabled() const { return adaptiveButton.getToggleState(); }
    int getSpectrogramSpeed() const { return spectrogramSpeedSelector.getSelectedId(); }
    void setSpectrogramSpeed(int speed) { spectrogramSpeedSelector.setSelectedId(speed, juce::dontSendNotification); }
    // These setters push straight into the detector/display as well as the slider,
    // so persisted values take effect even when loaded after audio has started
    // (setValue with dontSendNotification would otherwise skip the onChange handlers).
    void setThresholdValue(float value)
    {
        thresholdSlider.setValue(value, juce::dontSendNotification);
        soundDetector.setDefaultThreshold(value);
        spectrogram.setAmplitudeThreshold(value);
    }
    void setPreRollValue(float value) { preRollSlider.setValue(value, juce::dontSendNotification); }
    void setDetectionWindowValue(float value)
    {
        detectionWindowSlider.setValue(value, juce::dontSendNotification);
        soundDetector.setDetectionWindow(value);
    }
    void setCrossingsThresholdValue(int value)
    {
        crossingsSlider.setValue(value, juce::dontSendNotification);
        soundDetector.setCrossingsThreshold(value);
    }
    void setSilenceValue(float value)
    {
        silenceSlider.setValue(value, juce::dontSendNotification);
        silenceDuration = value;
        updateSilenceThreshold();
    }
    void setAdaptiveEnabledValue(bool value)
    {
        adaptiveButton.setToggleState(value, juce::dontSendNotification);
        soundDetector.setAdaptiveEnabled(value);
    }

    void audioDataReceived(int channelNum, const float* samples, int numSamples) override;
    void microphoneStarted(double sampleRate, int blockSize) override;
    void microphoneStopped() override;
    void microphoneError(const juce::String& errorMessage) override;

    void startRecordingToFile();
    void stopRecordingToFile();

private:
    void applyDetectorSettings();   // push all slider/toggle values into the detector + display
    void updateSilenceThreshold();  // recompute silence callback count from seconds
    void recreatePreRollBuffers();  // (re)allocate pre-roll buffers for the current sample rate
    void noteCaptureComplete();     // bump capture counter + label (message thread only)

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
    juce::TextButton removeButton{ "X" };
    juce::Label channelLabel{ {}, "Channel:" };
    juce::Label statusLabel{ {}, "Ready" };
    juce::Label capturesLabel{ {}, "Captured: 0" };
    juce::Label thresholdLabel{ {}, "Threshold:" };
    juce::Slider thresholdSlider;
    juce::Label preRollLabel{ {}, "Pre-roll:" };
    juce::Slider preRollSlider;
    juce::Label detectionWindowLabel{ {}, "Det. Window:" };
    juce::Slider detectionWindowSlider;
    juce::Label crossingsLabel{ {}, "Crossings:" };
    juce::Slider crossingsSlider;
    juce::Label silenceLabel{ {}, "Silence:" };
    juce::Slider silenceSlider;
    juce::ToggleButton adaptiveButton{ "Adaptive thr." };

    LevelMeter levelMeter;
    SpectrogramComponent spectrogram;
    SoundDetector soundDetector;

    int recordedSamples = 0;
    double currentSampleRate = 0.0;
    int currentBlockSize = 0;

    int capturesCount = 0;

    // Ring buffer for pre-roll capture
    juce::AudioBuffer<float> preRollBuffer;
    juce::AudioBuffer<float> orderedPreRollBuffer; // Pre-allocated for reordering pre-roll
    int preRollBufferIndex = 0;
    float preRollDuration = 0.5f; // 500ms default
    bool preRollPending = false;  // Flag to indicate pre-roll needs writing
    int preRollPendingSamples = 0; // How many samples in orderedPreRollBuffer to write
    bool overrunReported = false;  // avoid spamming when the pre-file buffer fills
    int silenceCounter = 0;
    int silenceStartSample = 0;   // Sample count when silence first detected (for trimming)
    int silenceThreshold = 50;    // Callbacks of silence before auto-stop (from silenceDuration)
    float silenceDuration = 0.3f; // Seconds of silence that ends a capture (user-adjustable)
    int cooldownCounter = 0;      // Prevent immediate re-trigger after stopping
    int cooldownThreshold = 50;   // ~0.5s cooldown period

    // Seconds of headroom reserved in orderedPreRollBuffer for file-creation latency.
    // Bounds the buffer so the audio thread never has to allocate.
    static constexpr double preFileHeadroomSeconds = 2.0;

    // Background thread for file I/O
    juce::TimeSliceThread backgroundThread{ "Track File Writer" };
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> threadedWriter;
    std::atomic<juce::AudioFormatWriter::ThreadedWriter*> activeWriter{ nullptr };
    juce::CriticalSection writerLock;

    juce::CriticalSection recordingLock;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Track)
};
