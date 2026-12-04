#pragma once

#include <JuceHeader.h>
#include "Microphone.h"
#include "Track.h"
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
	// initialConfig: a config file to open instead of the default settings.xml
	// (from the command line, e.g. a shortcut per audio device).
	explicit MainComponent(const juce::File& initialConfig = {});
	~MainComponent() override;

	//==============================================================================
	void paint (juce::Graphics& g) override;
	void resized() override;

	// Save/load the active config - settings.xml in AppData unless a config file
	// was opened or saved, in which case that file. Two instances on different
	// audio devices each keep their own file instead of overwriting one another.
	void saveSettings();
	void loadSettings();

	// Replaces everything (device, folder, defaults, tracks) with `file` and makes
	// it the active config. The current config is saved first.
	void loadConfig(const juce::File& file);

	// Name shown in the window title: the config file's name, or empty for the
	// default settings.xml. onConfigChanged fires whenever it changes.
	juce::String getConfigName() const { return settingsFile == defaultSettingsFile ? juce::String() : settingsFile.getFileNameWithoutExtension(); }
	std::function<void()> onConfigChanged;

	static constexpr const char* configExtension = ".roost";

	// Read by HistoryComponent (a sibling tab) to know where to scan for
	// past detections. History stays decoupled from the live Track objects and
	// their lifetime: it only ever asks for these two values.
	juce::File getRecordingFolder() const { return recordingFolder; }

	// Detector settings of the live track recording into <folder>/<boxName>,
	// or the shared defaults when no such track exists (removed or renamed).
	// History analyses a box's clips with these, so what it shows is what that
	// box's detector would decide - no separate setting to keep in step.
	DetectorDefaultsPanel::Values getDetectorSettingsFor(const juce::String& boxName) const
	{
		for (auto* track : tracks)
			if (track->getTrackName() == boxName)
				return track->getDetectorSettings();
		return detectorDefaults;
	}

private:
	void addTrack();
	void removeTrack(Track* track);
	void wireTrack(Track* track);          // owner callbacks for a new track
	// Rebuild every track's Trigger menu and point each follower at its leader
	// (by name). Run after any add, remove, rename or trigger change.
	void refreshTriggers();
	void detachFollowersFrom(Track* track); // before deleting `track`
	void showAudioSettings();
	void showDetectorDefaults();
	void showRecordingFolderDialog();
	void showSaveConfigDialog();
	void showLoadConfigDialog();
	void updateConfigLabel();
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
	juce::TextButton saveConfigButton{ "Save Config As..." };
	juce::TextButton loadConfigButton{ "Load Config..." };
	juce::Label configLabel;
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

	juce::File defaultSettingsFile;   // AppData/Roost/settings.xml
	juce::File settingsFile;          // the active config: defaultSettingsFile or a .roost file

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
