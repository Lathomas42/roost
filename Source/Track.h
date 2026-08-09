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
#include "SongDetector.h"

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
    // Every one that touches the detector takes recordingLock first: the audio
    // thread reads soundDetector mid-block, and setDetectionWindow() actually
    // frees and reallocates its ring buffer. Same precedent as setPreRollDuration().
    void setThresholdValue(float value)
    {
        juce::ScopedLock lock(recordingLock);
        thresholdSlider.setValue(value, juce::dontSendNotification);
        soundDetector.setDefaultThreshold(value);
        spectrogram.setAmplitudeThreshold(value);
    }
    void setPreRollValue(float value)
    {
        preRollSlider.setValue(value, juce::dontSendNotification);
        // The slider isn't the source of truth for pre-roll - recreatePreRollBuffers()
        // sizes from the preRollDuration member - so the value has to be applied too,
        // or a persisted setting is silently ignored. setPreRollDuration() does the
        // locking and the resize; before audio starts the resize no-ops and
        // microphoneStarted() redoes it with the real sample rate.
        setPreRollDuration(value);
    }
    void setDetectionWindowValue(float value)
    {
        juce::ScopedLock lock(recordingLock);
        detectionWindowSlider.setValue(value, juce::dontSendNotification);
        soundDetector.setDetectionWindow(value);
    }
    void setCrossingsThresholdValue(int value)
    {
        juce::ScopedLock lock(recordingLock);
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
        juce::ScopedLock lock(recordingLock);
        adaptiveButton.setToggleState(value, juce::dontSendNotification);
        soundDetector.setAdaptiveEnabled(value);
    }

    //==========================================================================
    // Syllable detector (SongDetector) - the proposed replacement for the
    // crossing counter. BOTH detectors always run on every block; this only
    // selects which one is allowed to arm a recording. That way the two can be
    // compared on identical live audio (see the A/B counters in the status line
    // and the log) instead of having to be swapped and re-run.
    bool getUseSongDetector() const { return detectorSelector.getSelectedId() == 2; }
    void setUseSongDetectorValue(bool value)
    {
        detectorSelector.setSelectedId(value ? 2 : 1, juce::dontSendNotification);
        useSongDetector.store(value, std::memory_order_relaxed);
    }
    float getSnrMargin() const { return (float)snrMarginSlider.getValue(); }
    void setSnrMarginValue(float value)
    {
        juce::ScopedLock lock(recordingLock);
        snrMarginSlider.setValue(value, juce::dontSendNotification);
        songDetector.setSnrMarginDb(value);
    }
    int getMinSyllables() const { return (int)minSyllablesSlider.getValue(); }
    void setMinSyllablesValue(int value)
    {
        juce::ScopedLock lock(recordingLock);
        minSyllablesSlider.setValue(value, juce::dontSendNotification);
        songDetector.setMinSyllables(value);
    }
    float getBoutGap() const { return (float)boutGapSlider.getValue(); }
    void setBoutGapValue(float value)
    {
        juce::ScopedLock lock(recordingLock);
        boutGapSlider.setValue(value, juce::dontSendNotification);
        songDetector.setBoutGap(value);
    }
    // Total syllables a bout must accumulate before it is committed to a file.
    // Measured on 2.4 min of real no-song audio at 24 dB SNR margin: false bouts
    // are short and sparse (median 0.27 s, 5 syllables) where song bouts run
    // 0.5-5.8 s and 4-56 syllables. Requiring 8 removed 77% of false bouts;
    // 10 removed 89%. Both cost the sparsest real song in the sample, which
    // only ever reached 4 syllables - hence a slider, not a constant.
    int getMinBoutSyllables() const { return (int)minBoutSyllablesSlider.getValue(); }
    void setMinBoutSyllablesValue(int value)
    {
        juce::ScopedLock lock(recordingLock);
        minBoutSyllablesSlider.setValue(value, juce::dontSendNotification);
        minBoutSyllables = value;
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
    // Copy the most recent `wantSamples` of the pre-roll ring into
    // orderedPreRollBuffer in chronological order. `wantSamples` is larger than
    // the user's pre-roll when the syllable detector fires, because that
    // detector needs several syllables of evidence and so confirms a bout up to
    // a second AFTER it began - see SongDetector::getBoutStartDelaySamples().
    void snapshotPreRoll(int wantSamples);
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

    // Syllable-detector controls. Only two parameters measurably changed the
    // outcome across a 1,620-clip sweep of real captures, so only two are
    // exposed; everything else in SongDetector is a constant on purpose.
    juce::Label detectorLabel{ {}, "Detector:" };
    juce::ComboBox detectorSelector;
    juce::Label snrMarginLabel{ {}, "SNR margin:" };
    juce::Slider snrMarginSlider;
    juce::Label minSyllablesLabel{ {}, "Min syll.:" };
    juce::Slider minSyllablesSlider;
    juce::Label boutGapLabel{ {}, "Bout gap:" };
    juce::Slider boutGapSlider;
    juce::Label minBoutSyllablesLabel{ {}, "Bout syll.:" };
    juce::Slider minBoutSyllablesSlider;

    // Collapsible detector-settings panel
    bool settingsExpanded = false;
    juce::TextButton settingsToggleButton{ "Show Settings" };
    juce::Label settingsSummaryLabel;  // one-line summary shown in place of the sliders when collapsed
    static constexpr int expandedHeight = 365;   // two extra rows for the syllable-detector controls
    static constexpr int collapsedHeight = 200;

    LevelMeter levelMeter;
    SpectrogramComponent spectrogram;
    SoundDetector soundDetector;
    SongDetector songDetector;

    // A/B tally - how often each detector would have committed a capture over
    // this session. Both run continuously regardless of which one is selected,
    // so this is a like-for-like count on identical audio.
    int crossingsDetectorFires = 0;
    int syllableDetectorFires = 0;

    int recordedSamples = 0;
    double currentSampleRate = 0.0;
    int currentBlockSize = 0;

    int capturesCount = 0;

    // Ring buffer for pre-roll capture
    juce::AudioBuffer<float> preRollBuffer;
    juce::AudioBuffer<float> orderedPreRollBuffer; // Pre-allocated for reordering pre-roll
    int preRollBufferIndex = 0;
    // How much of the pre-roll ring holds audio from THIS waiting period. The
    // ring is not cleared between captures, so without this a long pre-roll plus
    // a short cooldown would splice audio from before the previous capture onto
    // the front of the next one.
    int preRollValidSamples = 0;
    float preRollDuration = 0.5f; // 500ms default
    // Mirror of detectorSelector, readable from the audio thread (a ComboBox is
    // message-thread-only).
    std::atomic<bool> useSongDetector{ false };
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

    // Syllable-detector confirmation. The crossing counter's gate accumulates
    // "detector fired" time; the syllable detector fires once per bout, so for
    // it the equivalent is time spent with the bout still alive, plus the
    // syllable count the bout has reached. See audioDataReceived().
    int minBoutSyllables = 10;
    int candidateSyllables = 0;           // high-water mark of getSyllablesThisBout()
    int maxCandidateSamples = 0;          // hard cap on a syllable-detector candidate

    // A real song bout can run for several seconds before it accumulates enough
    // syllables to commit, and every one of those seconds has to be held in the
    // bounded candidate buffer. This is the cap, and what that buffer is sized
    // from - generous, because the bout ending is the normal way a candidate is
    // abandoned, not this.
    static constexpr double maxCandidateSeconds = 10.0;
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
