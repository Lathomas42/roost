#pragma once

#include <JuceHeader.h>
#include "Microphone.h"
#include "Track.h"
#include "SoundDetector.h"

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

private:
	void addTrack();
	void removeTrack(int index);
	void showAudioSettings();
	void showRecordingFolderDialog();
	void timerCallback() override;
	void checkAudioHealth();

	//==============================================================================
	juce::AudioDeviceManager deviceManager;
	Microphone microphone;

	juce::TextButton audioSettingsButton{ "Audio Settings" };
	juce::TextButton addTrackButton{ "Add Track" };
	juce::TextButton recordingFolderButton{ "Set Recording Folder" };
	juce::Label recordingFolderLabel{ {}, "No folder set" };

	juce::File recordingFolder;

	juce::OwnedArray<Track> tracks;
	juce::Viewport tracksViewport;
	juce::Component tracksContainer;

	juce::File settingsFile;

	// Audio watchdog
	std::atomic<int64_t> lastCallbackCount{ 0 };
	int audioRestartAttempts = 0;
	static constexpr int maxRestartAttempts = 3;

	JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};
