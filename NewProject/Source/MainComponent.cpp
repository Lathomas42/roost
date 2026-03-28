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

	addAndMakeVisible(recordingFolderButton);
	recordingFolderButton.onClick = [this]() { showRecordingFolderDialog(); };

	addAndMakeVisible(recordingFolderLabel);
	recordingFolderLabel.setJustificationType(juce::Justification::centredLeft);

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

	// Start audio health monitoring (check every 1 second)
	startTimer(1000);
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
	track->setSize(760, 260);  // Increased height for extra detector controls row
	track->setRecordingFolder(recordingFolder);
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
	audioSettingsButton.setBounds(topBar.removeFromLeft(130).reduced(5));
	addTrackButton.setBounds(topBar.removeFromLeft(100).reduced(5));
	recordingFolderButton.setBounds(topBar.removeFromLeft(150).reduced(5));
	recordingFolderLabel.setBounds(topBar.reduced(5));

	tracksViewport.setBounds(bounds);

	int totalHeight = 0;
	for (auto* track : tracks)
	{
		track->setBounds(0, totalHeight, tracksViewport.getWidth() - 20, 260);  // Increased height for detector controls
		totalHeight += 265;  // 260 + 5px spacing
	}
	tracksContainer.setSize(tracksViewport.getWidth() - 20, totalHeight);
}

void MainComponent::showRecordingFolderDialog()
{
	auto chooser = std::make_shared<juce::FileChooser>("Select Recording Output Folder",
														recordingFolder.exists() ? recordingFolder : juce::File::getSpecialLocation(juce::File::userDocumentsDirectory));

	auto flags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories;

	chooser->launchAsync(flags, [this, chooser](const juce::FileChooser& fc)
	{
		auto result = fc.getResult();

		if (result != juce::File{})
		{
			recordingFolder = result;
			recordingFolderLabel.setText(recordingFolder.getFullPathName(), juce::dontSendNotification);

			// Update all tracks with new folder
			for (auto* track : tracks)
				track->setRecordingFolder(recordingFolder);

			// Save settings immediately
			saveSettings();

			DBG("Recording folder set to: " + recordingFolder.getFullPathName());
		}
	});
}

void MainComponent::saveSettings()
{
	auto xml = std::make_unique<juce::XmlElement>("JUCERecorderSettings");

	// Save audio device settings
	if (auto deviceState = deviceManager.createStateXml())
	{
		xml->addChildElement(deviceState.release());
	}

	// Save recording folder
	if (recordingFolder.exists())
	{
		xml->setAttribute("recordingFolder", recordingFolder.getFullPathName());
	}

	// Save tracks
	auto* tracksElement = xml->createNewChildElement("Tracks");
	tracksElement->setAttribute("count", tracks.size());

	for (int i = 0; i < tracks.size(); ++i)
	{
		auto* track = tracks[i];
		auto* trackElement = tracksElement->createNewChildElement("Track");

		trackElement->setAttribute("name", track->getTrackName());
		trackElement->setAttribute("channelNumber", track->getChannelNumber());
		trackElement->setAttribute("threshold", track->getThreshold());
		trackElement->setAttribute("preRoll", track->getPreRollDuration());
		trackElement->setAttribute("spectrogramSpeed", track->getSpectrogramSpeed());
		trackElement->setAttribute("detectionWindow", track->getDetectionWindow());
		trackElement->setAttribute("crossingsThreshold", track->getCrossingsThreshold());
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

	// Load recording folder
	auto folderPath = xml->getStringAttribute("recordingFolder");
	if (folderPath.isNotEmpty())
	{
		recordingFolder = juce::File(folderPath);
		if (recordingFolder.exists())
		{
			recordingFolderLabel.setText(recordingFolder.getFullPathName(), juce::dontSendNotification);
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
			track->setSize(760, 260);  // Updated height

			// Restore settings
			track->setTrackName(trackElement->getStringAttribute("name", "Track " + juce::String(tracks.size() + 1)));
			track->setThresholdValue(trackElement->getDoubleAttribute("threshold", 0.1));
			track->setPreRollValue(trackElement->getDoubleAttribute("preRoll", 0.5));
			track->setSpectrogramSpeed(trackElement->getIntAttribute("spectrogramSpeed", 2));
			track->setDetectionWindowValue(trackElement->getDoubleAttribute("detectionWindow", SoundDetector::DEFAULT_DETECTION_WINDOW));
			track->setCrossingsThresholdValue(trackElement->getIntAttribute("crossingsThreshold", SoundDetector::DEFAULT_CROSSINGS_THRESHOLD));
			track->setRecordingFolder(recordingFolder);

			tracks.add(track);
			tracksContainer.addAndMakeVisible(track);
		}

		resized();
		DBG("Loaded " + juce::String(tracks.size()) + " tracks");
	}
}

void MainComponent::timerCallback()
{
	checkAudioHealth();
}

void MainComponent::checkAudioHealth()
{
	auto currentCount = microphone.getCallbackCounter();
	auto previousCount = lastCallbackCount.load(std::memory_order_relaxed);
	auto* currentDevice = deviceManager.getCurrentAudioDevice();

	// If we have an audio device but callbacks aren't increasing
	if (currentDevice != nullptr && currentCount == previousCount && previousCount > 0)
	{
		DBG("!!! AUDIO THREAD APPEARS TO BE DEAD !!!");
		DBG("  Device still exists: " + currentDevice->getName());
		DBG("  Device type: " + currentDevice->getTypeName());
		DBG("  Is device open: " + juce::String(currentDevice->isOpen() ? "YES" : "NO"));
		DBG("  Last callback count: " + juce::String((int)currentCount));
		DBG("  Restart attempts: " + juce::String(audioRestartAttempts));
		DBG("  Active tracks: " + juce::String(tracks.size()));
		DBG("  audioDeviceStopped was NEVER called - driver died silently!");

		// Try to restart audio device
		if (audioRestartAttempts < maxRestartAttempts)
		{
			audioRestartAttempts++;
			DBG("  Attempting to restart audio device...");

			// SAVE current device state before closing!
			auto savedDeviceState = deviceManager.createStateXml();
			juce::String savedDeviceType = currentDevice->getTypeName();
			juce::String savedDeviceName = currentDevice->getName();

			DBG("  Saved device: " + savedDeviceName + " (" + savedDeviceType + ")");

			// Close and reopen the audio device
			deviceManager.removeAudioCallback(&microphone);
			deviceManager.closeAudioDevice();

			// Small delay to let things settle
			juce::Thread::sleep(100);

			// Restart with SAVED settings (not nullptr!)
			auto error = deviceManager.initialise(64, 0, savedDeviceState.get(), true);
			if (error.isEmpty())
			{
				deviceManager.addAudioCallback(&microphone);
				DBG("  Audio device restarted successfully!");

				// Verify we got the same device back
				if (auto* newDevice = deviceManager.getCurrentAudioDevice())
					DBG("  Reopened: " + newDevice->getName() + " (" + newDevice->getTypeName() + ")");

				audioRestartAttempts = 0; // Reset counter on success
			}
			else
			{
				DBG("  Failed to restart audio: " + error);
				DBG("  This often means the driver is still crashed - may need manual device reset");
			}
		}
		else
		{
			DBG("  Maximum restart attempts reached - giving up");
			DBG("  Suggestion: Disconnect and reconnect the 828, or restart the application");
			stopTimer(); // Stop watchdog
		}
	}
	else if (currentCount > previousCount)
	{
		// Audio is healthy - reset restart counter
		audioRestartAttempts = 0;
	}
	else if (currentDevice == nullptr && previousCount > 0)
	{
		DBG("!!! AUDIO DEVICE DISAPPEARED !!!");
		DBG("  Last callback count: " + juce::String((int)previousCount));
	}

	lastCallbackCount.store(currentCount, std::memory_order_relaxed);
}
