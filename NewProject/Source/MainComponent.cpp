#include "MainComponent.h"

//==============================================================================
MainComponent::MainComponent()
{
	// Get settings file location
	settingsFile = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
		.getChildFile("JUCERecorder")
		.getChildFile("settings.xml");

	// Initialize with support for up to 64 channels, but don't force them all on yet
	deviceManager.initialise(64, 0, nullptr, true);

	deviceManager.addAudioCallback(&microphone);

	// Debug: Check how many channels are actually available
	DBG("=== Audio Device Information ===");
	DBG("Available device types:");
	for (auto* type : deviceManager.getAvailableDeviceTypes())
	{
		DBG("  - " + type->getTypeName());
		auto inputDevices = type->getDeviceNames(true);
		for (const auto& name : inputDevices)
			DBG("    Input: " + name);
	}

	if (auto* device = deviceManager.getCurrentAudioDevice())
	{
		DBG("\nCurrent Device: " + device->getName());
		DBG("Device Type: " + device->getTypeName());

		auto inputNames = device->getInputChannelNames();
		DBG("Available input channels: " + juce::String(inputNames.size()));
		for (int i = 0; i < inputNames.size(); ++i)
			DBG("  Channel " + juce::String(i) + ": " + inputNames[i]);

		DBG("Active input channels: " + device->getActiveInputChannels().toString(2));
	}
	DBG("================================\n");

	addAndMakeVisible(audioSettingsButton);
	audioSettingsButton.onClick = [this]() { showAudioSettings(); };

	addAndMakeVisible(addTrackButton);
	addTrackButton.onClick = [this]() { addTrack(); };

	addAndMakeVisible(tracksViewport);
	tracksViewport.setViewedComponent(&tracksContainer, false);

	setSize (800, 600);

	if (juce::RuntimePermissions::isRequired (juce::RuntimePermissions::recordAudio)
		&& ! juce::RuntimePermissions::isGranted (juce::RuntimePermissions::recordAudio))
	{
		juce::RuntimePermissions::request (juce::RuntimePermissions::recordAudio,
										   [&] (bool granted) { 
											   if (granted)
												   deviceManager.initialise(64, 0, nullptr, true);
										   });
	}

	// Load saved settings
	loadSettings();
}

MainComponent::~MainComponent()
{
	// Save settings before closing
	saveSettings();

	deviceManager.removeAudioCallback(&microphone);
	deviceManager.closeAudioDevice();
}

void MainComponent::addTrack()
{
	int channelNum = tracks.size();
	auto* track = new Track(microphone, channelNum);
	track->setSize(760, 200);  // Increased height for spectrogram
	tracks.add(track);
	tracksContainer.addAndMakeVisible(track);
	resized();
}

void MainComponent::removeTrack(int index)
{
	if (index >= 0 && index < tracks.size())
	{
		tracks.remove(index);
		resized();
	}
}

void MainComponent::showAudioSettings()
{
	auto* audioSetupComp = new juce::AudioDeviceSelectorComponent(deviceManager,
																   0, 64, 0, 0, 
																   false, false, false, false);
	audioSetupComp->setSize(500, 550);

	juce::DialogWindow::LaunchOptions options;
	options.content.setOwned(audioSetupComp);
	options.dialogTitle = "Audio Settings";
	options.dialogBackgroundColour = getLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId);
	options.escapeKeyTriggersCloseButton = true;
	options.useNativeTitleBar = true;
	options.resizable = true;

	options.launchAsync();
}

//==============================================================================
void MainComponent::paint (juce::Graphics& g)
{
	g.fillAll (getLookAndFeel().findColour (juce::ResizableWindow::backgroundColourId));
}

void MainComponent::resized()
{
	auto bounds = getLocalBounds().reduced(10);

	auto topBar = bounds.removeFromTop(40);
	audioSettingsButton.setBounds(topBar.removeFromLeft(150).reduced(5));
	addTrackButton.setBounds(topBar.removeFromLeft(150).reduced(5));

	tracksViewport.setBounds(bounds);

	int totalHeight = 0;
	for (auto* track : tracks)
	{
		track->setBounds(0, totalHeight, tracksViewport.getWidth() - 20, 230);  // Increased height
		totalHeight += 235;  // 230 + 5px spacing
	}
	tracksContainer.setSize(tracksViewport.getWidth() - 20, totalHeight);
}

void MainComponent::saveSettings()
{
	auto xml = std::make_unique<juce::XmlElement>("JUCERecorderSettings");

	// Save audio device settings
	if (auto deviceState = deviceManager.createStateXml())
	{
		xml->addChildElement(deviceState.release());
	}

	// Save tracks
	auto* tracksElement = xml->createNewChildElement("Tracks");
	tracksElement->setAttribute("count", tracks.size());

	for (int i = 0; i < tracks.size(); ++i)
	{
		auto* track = tracks[i];
		auto* trackElement = tracksElement->createNewChildElement("Track");

		trackElement->setAttribute("channelNumber", track->getChannelNumber());
		trackElement->setAttribute("threshold", track->getThreshold());
		trackElement->setAttribute("preRoll", track->getPreRollDuration());
		trackElement->setAttribute("spectrogramSpeed", track->getSpectrogramSpeed());
	}

	// Create directory if needed
	settingsFile.getParentDirectory().createDirectory();

	// Save to file
	if (xml->writeTo(settingsFile))
	{
		DBG("Settings saved to: " + settingsFile.getFullPathName());
	}
	else
	{
		DBG("Failed to save settings!");
	}
}

void MainComponent::loadSettings()
{
	if (!settingsFile.existsAsFile())
	{
		DBG("No settings file found - using defaults");
		return;
	}

	auto xml = juce::XmlDocument::parse(settingsFile);

	if (xml == nullptr)
	{
		DBG("Failed to parse settings file");
		return;
	}

	DBG("Loading settings from: " + settingsFile.getFullPathName());

	// Load audio device settings
	if (auto* deviceState = xml->getChildByName("DEVICESETUP"))
	{
		juce::String error = deviceManager.initialise(64, 0, deviceState, true, {}, nullptr);
		if (error.isNotEmpty())
		{
			DBG("Error loading audio device: " + error);
		}
	}

	// Load tracks
	if (auto* tracksElement = xml->getChildByName("Tracks"))
	{
		int numTracks = tracksElement->getIntAttribute("count", 0);

		for (auto* trackElement : tracksElement->getChildWithTagNameIterator("Track"))
		{
			int channelNum = trackElement->getIntAttribute("channelNumber", tracks.size());

			// Create track
			auto* track = new Track(microphone, channelNum);
			track->setSize(760, 230);

			// Restore settings
			track->setThresholdValue(trackElement->getDoubleAttribute("threshold", 0.1));
			track->setPreRollValue(trackElement->getDoubleAttribute("preRoll", 0.5));
			track->setSpectrogramSpeed(trackElement->getIntAttribute("spectrogramSpeed", 2));

			tracks.add(track);
			tracksContainer.addAndMakeVisible(track);
		}

		resized();
		DBG("Loaded " + juce::String(tracks.size()) + " tracks");
	}
}
