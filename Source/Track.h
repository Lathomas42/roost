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
#include "SongDetector.h"
#include "DetectorDefaultsPanel.h"

class Track : public juce::Component, public MicrophoneListener
{
public:
    using DetectorSettings = DetectorDefaultsPanel::Values;

    Track(Microphone& mic, int channelNum);
    ~Track() override;

    void paint(juce::Graphics& g) override;
    void resized() override;

    int getChannelNumber() const { return channelNumber; }
    void setChannelNumber(int newChannel);
    void setChannelSpeed(int speed);
    void setRecordingFolder(const juce::File& folder) { recordingFolder = folder; }

    // Set by the owner (MainComponent) so the track can ask to be removed.
    std::function<void()> onRemoveRequested;

    void toggleRecording();
    void toggleArmed();
    void setArmed(bool shouldArm);   // for "Arm all / Disarm all"
    void stopEverything();           // for "Stop all"

    // Manual trigger: start a recording now on an armed track, exactly as if its
    // detector had fired (pre-roll in front, followers record too), and hold it
    // open until switched off. The recording is always kept. Does nothing on a
    // track that isn't armed or that follows another track.
    void setManualTrigger(bool on);
    bool getManualTrigger() const { return manualTrigger.load(); }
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
    int getSpectrogramSpeed() const { return spectrogramSpeedSelector.getSelectedId(); }
    void setSpectrogramSpeed(int speed) { spectrogramSpeedSelector.setSelectedId(speed, juce::dontSendNotification); }

    // Everything that decides what this box records, as one set (see
    // DetectorDefaultsPanel::Values). The setter updates the controls and pushes
    // into the detector under recordingLock, so it works before or after audio
    // has started.
    DetectorSettings getDetectorSettings() const;
    void setDetectorSettings(const DetectorSettings& s);

    //==========================================================================
    // Trigger source: this track's own detector (empty name), or another track
    // it follows. A follower records whenever its leader records - same start,
    // pre-roll included, same end - and keeps or discards its file with the
    // leader's verdict, e.g. an accelerometer channel following the mic.
    // Both have to be armed. Followers can themselves be followed.
    juce::String getTriggerSource() const { return triggerSource; }
    void setTriggerSource(const juce::String& leaderName);   // message thread
    bool isFollowing() const { return triggerSource.isNotEmpty(); }

    // The leader resolved from getTriggerSource() by the owner (MainComponent),
    // or nullptr. Takes recordingLock, so once it returns the audio thread no
    // longer reads the old leader - call with nullptr before deleting a leader.
    void setLeader(Track* newLeader);
    Track* getLeader() const { return leader.load(); }

    // Names offered in the Trigger menu (the other tracks), refreshed by the owner.
    void setTriggerChoices(const juce::StringArray& otherTrackNames);

    std::function<void()> onTriggerSourceChanged;              // owner re-resolves leaders
    std::function<void(const juce::String& oldName)> onNameChanged;  // owner renames followers' source

    void audioDataReceived(int channelNum, const float* samples, int numSamples) override;
    void microphoneStarted(double sampleRate, int blockSize) override;
    void microphoneStopped() override;
    void microphoneError(const juce::String& errorMessage) override;

    // secondsAlreadyBuffered: audio the file will start with that was recorded
    // before this call (a triggered capture's pre-roll), so the file is named
    // and indexed by its first sample.
    void startRecordingToFile(double secondsAlreadyBuffered = 0.0);
    void stopRecordingToFile();

private:
    void applyDetectorSettings();   // push the controls' values into the detector + display
    void recreatePreRollBuffers();  // (re)allocate pre-roll buffers for the current sample rate
    // Copy the most recent `wantSamples` of the pre-roll ring into
    // orderedPreRollBuffer in chronological order. `wantSamples` reaches past
    // the user's pre-roll by however long the detector took to recognise the
    // song - see SongDetector::getSongStartDelaySamples().
    void snapshotPreRoll(int wantSamples);
    void updateSettingsSummary();   // refresh the one-line summary shown when collapsed
    // Message thread, once a triggered capture has ended: closes the file, then
    // either indexes it in songs.csv or deletes it for having too little song.
    void finishCapture(bool keep, double durationSeconds, double songSeconds, double preRollSeconds,
                       bool incomplete, bool manual);
    CaptureMode getCaptureMode() const;
    void updateTriggerUi();   // enable/disable detector controls, summary, menu selection

    // Audio thread, under recordingLock. followDetector/followLeader/loseLeader
    // decide when a capture starts and ends; the rest is shared by all three.
    struct CaptureEnd
    {
        bool keep = false, incomplete = false, manual = false;
        double duration = 0.0, song = 0.0, pre = 0.0;
    };
    void followDetector(const float* samples, int numSamples);
    void followLeader(Track& lead, const float* samples, int numSamples);
    void loseLeader(const float* samples, int numSamples);
    void beginCapture(int wantSamples, int songSoFarSamples, bool manualStart = false);  // snapshot pre-roll, open file
    void writeCaptureBlock(const float* samples, int numSamples);
    CaptureEnd endCapture(bool keep, double songSeconds);      // also tells followers
    void postFinish(const CaptureEnd& e);                      // finishCapture on the message thread

    Microphone& microphone;
    int channelNumber;
    bool recording = false;
    bool armed = false;
    // A song-triggered file is open (or waiting for its writer). Audio thread
    // only; the message thread learns about it through callAsync.
    bool capturing = false;
    juce::String trackName = "Track";
    juce::File recordingFolder;

    juce::Label trackNameLabel{ {}, "Name:" };
    juce::TextEditor trackNameEditor;
    juce::ComboBox channelSelector;
    juce::ComboBox spectrogramSpeedSelector;
    juce::TextButton recordButton{ "Record" };
    juce::TextButton armButton{ "Arm" };
    juce::TextButton triggerButton{ "Trigger" };   // manual trigger, see setManualTrigger()
    juce::TextButton removeButton{ "X" };
    juce::Label channelLabel{ {}, "Channel:" };
    juce::Label statusLabel{ {}, "Ready" };
    juce::Label capturesLabel{ {}, "Saved: 0" };

    juce::Label triggerLabel{ {}, "Trigger:" };
    juce::ComboBox triggerSelector;   // id 1 = own detector, then one item per other track
    juce::String triggerSource;       // leader's track name, empty = own detector

    juce::Label captureModeLabel{ {}, "Capture:" };
    juce::ComboBox captureModeSelector;
    juce::Label ratioLabel{ {}, "Bird ratio:" };
    juce::Slider ratioSlider;
    juce::Label snrMarginLabel{ {}, "Level margin:" };
    juce::Slider snrMarginSlider;
    juce::Label minSongLabel{ {}, "Min song:" };
    juce::Slider minSongSlider;
    juce::Label preRollLabel{ {}, "Pre-roll:" };
    juce::Slider preRollSlider;
    juce::Label postRollLabel{ {}, "Post-roll:" };
    juce::Slider postRollSlider;

    // Collapsible detector-settings panel
    bool settingsExpanded = false;
    juce::TextButton settingsToggleButton{ "Show Settings" };
    juce::Label settingsSummaryLabel;  // one-line summary shown in place of the sliders when collapsed
    static constexpr int expandedHeight = 330;   // three settings rows
    static constexpr int collapsedHeight = 200;

    LevelMeter levelMeter;
    SpectrogramComponent spectrogram;
    SongDetector songDetector;

    int savedCount = 0;       // triggered captures kept this session
    int discardedCount = 0;   // triggered captures deleted for too little song

    int recordedSamples = 0;  // manual recording length
    double currentSampleRate = 0.0;
    int currentBlockSize = 0;

    // Ring buffer for pre-roll capture. Written on every armed block, captures
    // included, so the next capture always finds continuous history - at worst
    // it repeats the tail of the previous file, never splices two moments together.
    juce::AudioBuffer<float> preRollBuffer;
    juce::AudioBuffer<float> orderedPreRollBuffer; // pre-roll + audio while the file is being created
    int preRollBufferIndex = 0;
    int preRollValidSamples = 0;   // how much of the ring has been written since arming
    bool preRollPending = false;   // orderedPreRollBuffer still has to go to the writer
    int preRollPendingSamples = 0; // how many samples of it
    bool overrunReported = false;  // avoid spamming when the pre-file buffer fills

    // Audio-thread copies of the settings (sliders are message-thread-only),
    // written under recordingLock by applyDetectorSettings().
    float preRollDuration = DetectorSettings::DEFAULT_PRE_ROLL;
    int postRollSamples = 0;
    int minSongSamples = 0;

    // Current capture, audio thread
    int captureSamples = 0;       // everything in the file so far, pre-roll included
    int captureSongSamples = 0;   // of which the detector called song
    int capturePreRollSamples = 0;
    int samplesSinceSong = 0;     // post-roll timer

    // Manual trigger: the button sets manualTrigger; the audio thread treats it
    // like song for as long as it is on, and keeps any capture it touched.
    std::atomic<bool> manualTrigger{ false };
    bool manualWasOn = false;     // audio thread: last block's value, for the release edge
    bool captureManual = false;   // audio thread: this capture was manually triggered

    // Bumped by the audio thread when a capture starts and by every path that
    // ends one. The queued file-open checks it, so a capture that ended before
    // the message thread got to it never opens a file - and can't replace the
    // writer of a manual recording started in between.
    std::atomic<int> captureGeneration{ 0 };

    // Following. leader is read by this track's audio callback; the published*
    // values are written by this track's audio callback and read by its
    // followers' (all on the device thread, one block apart at most).
    std::atomic<Track*> leader{ nullptr };
    int followedCaptureId = 0;                       // leader capture being mirrored
    std::atomic<int> publishedCaptureId{ 0 };        // bumped when a capture starts
    std::atomic<bool> publishedCapturing{ false };
    std::atomic<int> publishedSnapshotSamples{ 0 };  // history the current capture began with
    std::atomic<int> publishedPreRollSamples{ 0 };   // of which before the trigger
    std::atomic<int> publishedEndedId{ 0 };          // = publishedCaptureId once that capture ends
    std::atomic<bool> publishedEndedKept{ false };
    std::atomic<float> publishedEndedSongSeconds{ 0.0f };

    // Message thread: the file the current capture is writing, so finishCapture
    // can delete it, and when its first sample was recorded.
    juce::File captureFile;
    juce::Time captureStartTime;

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
