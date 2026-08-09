#pragma once

#include <JuceHeader.h>
#include "Microphone.h"
#include "Track.h"
#include "SoundDetector.h"
#include "SongDetector.h"
#include "DetectorDefaultsPanel.h"

//==============================================================================
/*
	This component lives inside our window, and this is where you should put all
	your controls and content.
*/
class MainComponent  : public juce::Component, private juce::Timer
{
public:
	//==============================================================================
	MainComponent();
	~MainComponent() override;

	//==============================================================================
	void paint (juce::Graphics& g) override;
	void resized() override;

	void saveSettings();
	void loadSettings();

	// Read by HistoryComponent (a sibling tab) to know where to scan for
	// past detections - deliberately the only thing History depends on here,
	// so it stays decoupled from the live Track objects and their lifetime.
	juce::File getRecordingFolder() const { return recordingFolder; }

private:
	void addTrack();
	void removeTrack(Track* track);
	void showAudioSettings();
	void showDetectorDefaults();
	void showRecordingFolderDialog();
	void armAll();
	void disarmAll();
	void stopAll();
	void timerCallback() override;
	void checkAudioHealth();
	void checkDiskSpace();
	void setAudioStatus(const juce::String& message, juce::Colour colour);

	//==============================================================================
	juce::AudioDeviceManager deviceManager;
	Microphone microphone;

	juce::TextButton audioSettingsButton{ "Audio Settings" };
	juce::TextButton detectorDefaultsButton{ "Detector Defaults..." };
	juce::TextButton addTrackButton{ "Add Track" };
	juce::TextButton recordingFolderButton{ "Set Recording Folder" };
	juce::TextButton armAllButton{ "Arm All" };
	juce::TextButton disarmAllButton{ "Disarm All" };
	juce::TextButton stopAllButton{ "Stop All" };
	juce::Label recordingFolderLabel{ {}, "No folder set" };
	juce::Label audioStatusLabel{ {}, "" };

	juce::File recordingFolder;

	// Shared template for detector settings: seeds newly added tracks, and can
	// be pushed into every existing track via the "Apply to All Tracks" button
	// in the Detector Defaults dialog. Persisted across restarts.
	DetectorDefaultsPanel::Values detectorDefaults;

	juce::OwnedArray<Track> tracks;
	juce::Viewport tracksViewport;
	juce::Component tracksContainer;

	juce::File settingsFile;

	// Persistent log file (so unattended runs leave a record even in release builds)
	std::unique_ptr<juce::FileLogger> fileLogger;

	// Audio watchdog
	std::atomic<int64_t> lastCallbackCount{ 0 };
	int audioRestartAttempts = 0;
	int watchdogTicksSinceRestart = 0;
	static constexpr int maxRestartAttempts = 3;
	static constexpr int backoffTicks = 30;   // after max attempts, retry ~every 30s instead of giving up

	// Disk-space guard
	int diskCheckCounter = 0;
	bool lowDiskWarned = false;
	static constexpr int64_t lowDiskThresholdBytes = 2LL * 1024 * 1024 * 1024; // 2 GB

	// Each track reports its own preferred height (Track::getPreferredHeight()),
	// which changes when its detector-settings panel is expanded/collapsed.

	JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};
