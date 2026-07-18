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
    void setConfirmDuration(float seconds);  // live change while running - locks and resizes buffers
    void setRecordingFolder(const juce::File& folder) { recordingFolder = folder; }

    // Set by the owner (MainComponent) so the track can ask to be removed.
    std::function<void()> onRemoveRequested;

    void toggleRecording();
    void toggleArmed();
    void setArmed(bool shouldArm);   // for "Arm all / Disarm all"
    void stopEverything();           // for "Stop all"
    bool isRecording() const { return recording; }
    bool isArmed() const { return armed; }

    // Collapsible detector-settings panel - collapsed by default so a page of
    // many tracks isn't dominated by sliders you rarely touch. Collapsing
    // changes the track's preferred height, so callers should relayout their
    // container (see onHeightChanged) whenever this changes.
    bool getSettingsExpanded() const { return settingsExpanded; }
    void setSettingsExpanded(bool expanded);
    int getPreferredHeight() const { return settingsExpanded ? expandedHeight : collapsedHeight; }

    // Called whenever getPreferredHeight() changes (i.e. on expand/collapse) so
    // the owner (MainComponent) knows to relayout the track list.
    std::function<void()> onHeightChanged;

    // Settings getters for persistence
    juce::String getTrackName() const { return trackName; }
    void setTrackName(const juce::String& name) { trackName = name; trackNameEditor.setText(name, juce::dontSendNotification); }
    float getThreshold() const { return (float)thresholdSlider.getValue(); }
    float getPreRollDuration() const { return preRollDuration; }
    float getDetectionWindow() const { return (float)detectionWindowSlider.getValue(); }
    int getCrossingsThreshold() const { return (int)crossingsSlider.getValue(); }
    float getSilenceDuration() const { return (float)silenceSlider.getValue(); }
    float getConfirmDuration() const { return (float)confirmSlider.getValue(); }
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
    void setConfirmValue(float value)
    {
        confirmSlider.setValue(value, juce::dontSendNotification);
        confirmDuration = value;
        updateConfirmThresholds();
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
    void updateConfirmThresholds(); // recompute confirm sample counts from confirmDuration/seconds
    void recreatePreRollBuffers();  // (re)allocate pre-roll buffers for the current sample rate
    void updateSettingsSummary();   // refresh the one-line summary shown when collapsed
    void noteCaptureComplete();     // bump capture counter + label (message thread only)

    Microphone& microphone;
    int channelNumber;
    bool recording = false;
    bool armed = false;
    bool waitingForTrigger = false;
    // Between waitingForTrigger and recording: the detector has fired at least
    // once, but hasn't yet sustained long enough (confirmDuration) to commit to
    // an actual file. See audioDataReceived() and updateConfirmThresholds().
    bool candidate = false;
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
    juce::Label confirmLabel{ {}, "Confirm:" };
    juce::Slider confirmSlider;
    juce::Label silenceLabel{ {}, "Silence:" };
    juce::Slider silenceSlider;
    juce::ToggleButton adaptiveButton{ "Adaptive thr." };

    // Collapsible detector-settings panel
    bool settingsExpanded = false;
    juce::TextButton settingsToggleButton{ "Show Settings" };
    juce::Label settingsSummaryLabel;  // one-line summary shown in place of the sliders when collapsed
    static constexpr int expandedHeight = 300;
    static constexpr int collapsedHeight = 200;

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

    // Confirmation gate: require the detector to keep firing for a sustained
    // amount of time before actually committing to a file. Without this, a
    // single qualifying detection window (default 100ms) was enough to save a
    // clip - which is why brief non-song bursts (calls, hops, cage noise) were
    // getting saved as short files. 0s reproduces the old instant-commit
    // behaviour, for comparison/rollback.
    float confirmDuration = 0.25f;        // seconds of accumulated *active* time required
    int confirmActiveSamplesNeeded = 0;   // computed from confirmDuration * sampleRate
    int confirmPatienceSamples = 0;       // give up (abandon, no file) if this much time
                                           // elapses since the candidate started without
                                           // reaching confirmActiveSamplesNeeded
    int candidateActiveSamples = 0;       // accumulated "detector fired" samples this episode
    int candidateElapsedSamples = 0;      // total samples elapsed since candidate onset
    static constexpr float confirmPatienceMultiplier = 4.0f; // patience = confirmDuration * this...
    static constexpr float confirmPatienceMinSeconds = 1.0f; // ...but never less than this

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
