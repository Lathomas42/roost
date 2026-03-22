#pragma once

#include <JuceHeader.h>
#include "Microphone.h"
#include "Track.h"

//==============================================================================
/*
	This component lives inside our window, and this is where you should put all
	your controls and content.
*/
class MainComponent  : public juce::Component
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

	//==============================================================================
	juce::AudioDeviceManager deviceManager;
	Microphone microphone;

	juce::TextButton audioSettingsButton{ "Audio Settings" };
	juce::TextButton addTrackButton{ "Add Track" };

	juce::OwnedArray<Track> tracks;
	juce::Viewport tracksViewport;
	juce::Component tracksContainer;

	juce::File settingsFile;

	JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};
