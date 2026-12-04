#include "MainComponent.h"

//==============================================================================
MainComponent::MainComponent(const juce::File& initialConfig)
{
	// Get settings file location
	auto appDataDir = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
		.getChildFile("Roost");

	defaultSettingsFile = appDataDir.getChildFile("settings.xml");
	settingsFile = initialConfig.existsAsFile() ? initialConfig : defaultSettingsFile;

	// Set up a persistent log file so unattended runs leave a record even in
	// release builds (where DBG output is compiled out).
	auto logFolder = appDataDir.getChildFile("logs");
	logFolder.createDirectory();
	// Keep a rolling ~1 MB of history (trims the start of the file on startup).
	fileLogger.reset(new juce::FileLogger(logFolder.getChildFile("Roost.log"),
										  "Roost session started", 1024 * 1024));
	juce::Logger::setCurrentLogger(fileLogger.get());

	// Initialize with support for up to 64 channels, but don't force them all on yet
	deviceManager.initialise(64, 0, nullptr, true);

	deviceManager.addAudioCallback(&microphone);

	if (auto* device = deviceManager.getCurrentAudioDevice())
	{
		juce::Logger::writeToLog("Audio device: " + device->getName()
								 + " (" + device->getTypeName() + "), "
								 + juce::String(device->getInputChannelNames().size()) + " input channels");
	}

	addAndMakeVisible(audioSettingsButton);
	audioSettingsButton.onClick = [this]() { showAudioSettings(); };

	addAndMakeVisible(detectorDefaultsButton);
	detectorDefaultsButton.onClick = [this]() { showDetectorDefaults(); };

	addAndMakeVisible(addTrackButton);
	addTrackButton.onClick = [this]() { addTrack(); };

	addAndMakeVisible(recordingFolderButton);
	recordingFolderButton.onClick = [this]() { showRecordingFolderDialog(); };

	addAndMakeVisible(armAllButton);
	armAllButton.onClick = [this]() { armAll(); };

	addAndMakeVisible(disarmAllButton);
	disarmAllButton.onClick = [this]() { disarmAll(); };

	addAndMakeVisible(stopAllButton);
	stopAllButton.onClick = [this]() { stopAll(); };

	addAndMakeVisible(saveConfigButton);
	saveConfigButton.setTooltip("Save this window's audio device, recording folder and tracks to a config "
	                            "file. From then on changes are saved there instead of to the default settings.");
	saveConfigButton.onClick = [this]() { showSaveConfigDialog(); };

	addAndMakeVisible(loadConfigButton);
	loadConfigButton.setTooltip("Replace this window's audio device, recording folder and tracks with a saved config. "
	                            "Tip: a shortcut to Roost.exe with the config's path after it opens straight into it.");
	loadConfigButton.onClick = [this]() { showLoadConfigDialog(); };

	addAndMakeVisible(configLabel);
	configLabel.setJustificationType(juce::Justification::centredRight);
	configLabel.setColour(juce::Label::textColourId, juce::Colours::grey);

	addAndMakeVisible(recordingFolderLabel);
	recordingFolderLabel.setJustificationType(juce::Justification::centredLeft);

	addAndMakeVisible(audioStatusLabel);
	audioStatusLabel.setJustificationType(juce::Justification::centredLeft);

	addAndMakeVisible(tracksViewport);
	tracksViewport.setViewedComponent(&tracksContainer, false);

	setSize (900, 640);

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
	updateConfigLabel();

	// Start audio health / disk monitoring (check every 1 second)
	startTimer(1000);
}

MainComponent::~MainComponent()
{
	// Save settings before closing
	saveSettings();

	deviceManager.removeAudioCallback(&microphone);
	deviceManager.closeAudioDevice();

	juce::Logger::setCurrentLogger(nullptr);
	fileLogger.reset();
}

void MainComponent::addTrack()
{
	int channelNum = tracks.size();
	auto* track = new Track(microphone, channelNum);
	wireTrack(track);

	// Seed from the shared detector-defaults template so new boxes start
	// already-tuned instead of at hardcoded factory defaults.
	track->setDetectorSettings(detectorDefaults);

	track->setSize(760, track->getPreferredHeight());
	track->setRecordingFolder(recordingFolder);
	tracks.add(track);
	tracksContainer.addAndMakeVisible(track);
	refreshTriggers();
	resized();
}

void MainComponent::wireTrack(Track* track)
{
	track->onRemoveRequested = [this, track]() { removeTrack(track); };
	track->onHeightChanged = [this]() { resized(); };
	track->onTriggerSourceChanged = [this]() { refreshTriggers(); };
	track->onNameChanged = [this, track](const juce::String& oldName)
	{
		// Followers name their leader, so a rename carries them along.
		for (auto* t : tracks)
			if (t != track && t->getTriggerSource() == oldName && oldName.isNotEmpty())
				t->setTriggerSource(track->getTrackName());
		refreshTriggers();
	};
}

void MainComponent::refreshTriggers()
{
	juce::StringArray names;
	for (auto* t : tracks)
		names.add(t->getTrackName());

	for (auto* t : tracks)
	{
		juce::StringArray others(names);
		others.removeString(t->getTrackName());
		t->setTriggerChoices(others);

		Track* lead = nullptr;
		if (t->isFollowing())
			for (auto* candidate : tracks)
				if (candidate != t && candidate->getTrackName() == t->getTriggerSource())
				{
					lead = candidate;
					break;
				}
		t->setLeader(lead);
	}
}

void MainComponent::detachFollowersFrom(Track* track)
{
	// setLeader() takes each follower's recordingLock, so once this returns no
	// audio callback is still reading `track` - it can be deleted.
	for (auto* t : tracks)
		if (t->getLeader() == track)
			t->setLeader(nullptr);
}

void MainComponent::removeTrack(Track* track)
{
	if (track == nullptr)
		return;

	// Defer so we never delete the track from inside its own button callback.
	juce::MessageManager::callAsync([this, track]()
	{
		int index = tracks.indexOf(track);
		if (index >= 0)
		{
			detachFollowersFrom(track);
			tracks.remove(index); // OwnedArray deletes it (dtor detaches mic listener)
			refreshTriggers();
			resized();
			saveSettings();
		}
	});
}

void MainComponent::armAll()
{
	for (auto* track : tracks)
		track->setArmed(true);
}

void MainComponent::disarmAll()
{
	for (auto* track : tracks)
		track->setArmed(false);
}

void MainComponent::stopAll()
{
	for (auto* track : tracks)
		track->stopEverything();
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

void MainComponent::showDetectorDefaults()
{
	auto* panel = new DetectorDefaultsPanel();
	panel->setValues(detectorDefaults);
	panel->setSize(420, 300);

	panel->onApply = [this](const DetectorDefaultsPanel::Values& v)
	{
		detectorDefaults = v;

		// Push into every existing track (setDetectorSettings locks and resizes
		// whatever the new values need).
		for (auto* track : tracks)
			track->setDetectorSettings(v);

		saveSettings();
	};

	juce::DialogWindow::LaunchOptions options;
	options.content.setOwned(panel);
	options.dialogTitle = "Detector Defaults";
	options.dialogBackgroundColour = getLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId);
	options.escapeKeyTriggersCloseButton = true;
	options.useNativeTitleBar = true;
	options.resizable = false;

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

	// First row: primary controls
	auto topBar = bounds.removeFromTop(34);
	audioSettingsButton.setBounds(topBar.removeFromLeft(120).reduced(3));
	detectorDefaultsButton.setBounds(topBar.removeFromLeft(140).reduced(3));
	addTrackButton.setBounds(topBar.removeFromLeft(90).reduced(3));
	recordingFolderButton.setBounds(topBar.removeFromLeft(150).reduced(3));
	armAllButton.setBounds(topBar.removeFromLeft(80).reduced(3));
	disarmAllButton.setBounds(topBar.removeFromLeft(90).reduced(3));
	stopAllButton.setBounds(topBar.removeFromLeft(80).reduced(3));

	// Second row: folder + audio status, config controls on the right
	auto infoBar = bounds.removeFromTop(28);
	loadConfigButton.setBounds(infoBar.removeFromRight(110).reduced(3, 2));
	saveConfigButton.setBounds(infoBar.removeFromRight(130).reduced(3, 2));
	configLabel.setBounds(infoBar.removeFromRight(160).reduced(3, 0));
	recordingFolderLabel.setBounds(infoBar.removeFromLeft(infoBar.getWidth() / 2).reduced(3, 0));
	audioStatusLabel.setBounds(infoBar.reduced(3, 0));

	bounds.removeFromTop(4);
	tracksViewport.setBounds(bounds);

	int totalHeight = 0;
	for (auto* track : tracks)
	{
		int h = track->getPreferredHeight();
		track->setBounds(0, totalHeight, tracksViewport.getWidth() - 20, h);
		totalHeight += h + 5;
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

			// A fresh folder may have plenty of space again
			lowDiskWarned = false;

			// Save settings immediately
			saveSettings();

			juce::Logger::writeToLog("Recording folder set to: " + recordingFolder.getFullPathName());
		}
	});
}

void MainComponent::saveSettings()
{
	auto xml = std::make_unique<juce::XmlElement>("RoostSettings");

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

	// Save the shared detector-defaults template (used to seed newly added tracks)
	auto* defaultsElement = xml->createNewChildElement("DetectorDefaults");
	detectorDefaults.writeTo(*defaultsElement);

	// Save tracks
	auto* tracksElement = xml->createNewChildElement("Tracks");
	tracksElement->setAttribute("count", tracks.size());

	for (int i = 0; i < tracks.size(); ++i)
	{
		auto* track = tracks[i];
		auto* trackElement = tracksElement->createNewChildElement("Track");

		trackElement->setAttribute("name", track->getTrackName());
		trackElement->setAttribute("channelNumber", track->getChannelNumber());
		trackElement->setAttribute("spectrogramSpeed", track->getSpectrogramSpeed());
		trackElement->setAttribute("settingsExpanded", track->getSettingsExpanded());
		if (track->isFollowing())
			trackElement->setAttribute("triggerSource", track->getTriggerSource());
		track->getDetectorSettings().writeTo(*trackElement);
	}

	// Create directory if needed
	settingsFile.getParentDirectory().createDirectory();

	// Save to file
	if (!xml->writeTo(settingsFile))
		juce::Logger::writeToLog("Failed to save settings to " + settingsFile.getFullPathName());
}

void MainComponent::updateConfigLabel()
{
	const auto name = getConfigName();
	configLabel.setText(name.isEmpty() ? "Config: default" : "Config: " + name, juce::dontSendNotification);
	configLabel.setTooltip(settingsFile.getFullPathName());

	if (onConfigChanged)
		onConfigChanged();
}

void MainComponent::showSaveConfigDialog()
{
	const auto start = settingsFile != defaultSettingsFile
		? settingsFile
		: (recordingFolder.isDirectory() ? recordingFolder : juce::File::getSpecialLocation(juce::File::userDocumentsDirectory))
			  .getChildFile("Roost" + juce::String(configExtension));

	auto chooser = std::make_shared<juce::FileChooser>("Save Roost config", start, juce::String("*") + configExtension);
	auto flags = juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
	             | juce::FileBrowserComponent::warnAboutOverwriting;

	chooser->launchAsync(flags, [this, chooser](const juce::FileChooser& fc)
	{
		auto result = fc.getResult();
		if (result == juce::File{})
			return;

		if (!result.hasFileExtension(configExtension))
			result = result.withFileExtension(configExtension);

		settingsFile = result;
		saveSettings();
		updateConfigLabel();
		juce::Logger::writeToLog("Config saved to " + settingsFile.getFullPathName());
	});
}

void MainComponent::showLoadConfigDialog()
{
	const auto start = settingsFile != defaultSettingsFile ? settingsFile.getParentDirectory()
		: (recordingFolder.isDirectory() ? recordingFolder : juce::File::getSpecialLocation(juce::File::userDocumentsDirectory));

	auto chooser = std::make_shared<juce::FileChooser>("Load Roost config", start, juce::String("*") + configExtension);
	auto flags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles;

	chooser->launchAsync(flags, [this, chooser](const juce::FileChooser& fc)
	{
		auto result = fc.getResult();
		if (result.existsAsFile())
			loadConfig(result);
	});
}

void MainComponent::loadConfig(const juce::File& file)
{
	if (!file.existsAsFile() || juce::XmlDocument::parse(file) == nullptr)
	{
		juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "Load config",
		                                       "Could not read " + file.getFullPathName());
		return;
	}

	// Keep what the current config had, then tear it all down: stopping each
	// track first so captures in progress are finished (kept or discarded)
	// rather than cut off by the track being deleted.
	saveSettings();
	for (auto* track : tracks)
		track->stopEverything();
	for (auto* track : tracks)
		track->setLeader(nullptr);
	tracks.clear();

	deviceManager.closeAudioDevice();
	detectorDefaults = {};
	recordingFolder = juce::File();
	recordingFolderLabel.setText("No folder set", juce::dontSendNotification);
	lowDiskWarned = false;

	settingsFile = file;
	loadSettings();

	// A config saved without a device still needs one open.
	if (deviceManager.getCurrentAudioDevice() == nullptr)
		deviceManager.initialise(64, 0, nullptr, true);

	resized();
	updateConfigLabel();
	juce::Logger::writeToLog("Config loaded from " + settingsFile.getFullPathName());
}

void MainComponent::loadSettings()
{
	if (!settingsFile.existsAsFile())
	{
		juce::Logger::writeToLog("No settings file found - using defaults");
		return;
	}

	auto xml = juce::XmlDocument::parse(settingsFile);

	if (xml == nullptr)
	{
		juce::Logger::writeToLog("Failed to parse settings file");
		return;
	}

	// Load audio device settings
	if (auto* deviceState = xml->getChildByName("DEVICESETUP"))
	{
		juce::String error = deviceManager.initialise(64, 0, deviceState, true, {}, nullptr);
		if (error.isNotEmpty())
			juce::Logger::writeToLog("Error loading audio device: " + error);
	}

	// Load the shared detector-defaults template
	if (auto* defaultsElement = xml->getChildByName("DetectorDefaults"))
		detectorDefaults = DetectorDefaultsPanel::Values::readFrom(*defaultsElement);

	// Load recording folder
	auto folderPath = xml->getStringAttribute("recordingFolder");
	if (folderPath.isNotEmpty())
	{
		recordingFolder = juce::File(folderPath);
		if (recordingFolder.exists())
			recordingFolderLabel.setText(recordingFolder.getFullPathName(), juce::dontSendNotification);
	}

	// Load tracks
	if (auto* tracksElement = xml->getChildByName("Tracks"))
	{
		for (auto* trackElement : tracksElement->getChildWithTagNameIterator("Track"))
		{
			int channelNum = trackElement->getIntAttribute("channelNumber", tracks.size());

			// Create track
			auto* track = new Track(microphone, channelNum);

			// Restore settings (callbacks wired afterwards, so setting the trigger
			// doesn't resolve leaders against a half-loaded list)
			track->setTrackName(trackElement->getStringAttribute("name", "Track " + juce::String(tracks.size() + 1)));
			track->setSpectrogramSpeed(trackElement->getIntAttribute("spectrogramSpeed", 2));
			track->setDetectorSettings(DetectorDefaultsPanel::Values::readFrom(*trackElement));
			track->setTriggerSource(trackElement->getStringAttribute("triggerSource"));
			wireTrack(track);
			track->setSettingsExpanded(trackElement->getBoolAttribute("settingsExpanded", false));
			track->setRecordingFolder(recordingFolder);
			track->setSize(760, track->getPreferredHeight());

			tracks.add(track);
			tracksContainer.addAndMakeVisible(track);
		}

		refreshTriggers();
		resized();
		juce::Logger::writeToLog("Loaded " + juce::String(tracks.size()) + " tracks");
	}
}

void MainComponent::setAudioStatus(const juce::String& message, juce::Colour colour)
{
	audioStatusLabel.setText(message, juce::dontSendNotification);
	audioStatusLabel.setColour(juce::Label::textColourId, colour);
}

void MainComponent::timerCallback()
{
	checkAudioHealth();

	// Disk space is slow-moving - only check every ~30s
	if (++diskCheckCounter >= 30)
	{
		diskCheckCounter = 0;
		checkDiskSpace();
	}
}

void MainComponent::checkDiskSpace()
{
	if (!recordingFolder.exists())
		return;

	auto freeBytes = recordingFolder.getBytesFreeOnVolume();
	if (freeBytes > 0 && freeBytes < lowDiskThresholdBytes)
	{
		auto freeMB = freeBytes / (1024 * 1024);
		if (!lowDiskWarned)
		{
			lowDiskWarned = true;
			juce::Logger::writeToLog("WARNING: low disk space - " + juce::String(freeMB) + " MB free");
		}
		setAudioStatus("LOW DISK: " + juce::String(freeMB) + " MB free", juce::Colours::orange);
	}
	else if (lowDiskWarned)
	{
		lowDiskWarned = false;
		setAudioStatus("", juce::Colours::grey);
	}
}

void MainComponent::checkAudioHealth()
{
	auto currentCount = (int64_t)microphone.getCallbackCounter();
	auto previousCount = lastCallbackCount.load(std::memory_order_relaxed);
	auto* currentDevice = deviceManager.getCurrentAudioDevice();

	// If we have an audio device but callbacks aren't increasing
	if (currentDevice != nullptr && currentCount == previousCount && previousCount > 0)
	{
		bool shouldTryRestart = false;

		if (audioRestartAttempts < maxRestartAttempts)
		{
			shouldTryRestart = true;
		}
		else if (++watchdogTicksSinceRestart >= backoffTicks)
		{
			// Keep trying on a slow cadence instead of giving up entirely - an
			// unattended rig should keep attempting to recover.
			shouldTryRestart = true;
			watchdogTicksSinceRestart = 0;
		}

		if (shouldTryRestart)
		{
			audioRestartAttempts++;
			juce::Logger::writeToLog("Audio thread appears dead (device '" + currentDevice->getName()
									 + "') - restart attempt " + juce::String(audioRestartAttempts));
			setAudioStatus("Audio stalled - attempting restart...", juce::Colours::orange);

			// Save current device state before closing
			auto savedDeviceState = deviceManager.createStateXml();

			deviceManager.removeAudioCallback(&microphone);
			deviceManager.closeAudioDevice();

			juce::Thread::sleep(100);

			auto error = deviceManager.initialise(64, 0, savedDeviceState.get(), true);
			if (error.isEmpty())
			{
				deviceManager.addAudioCallback(&microphone);
				juce::Logger::writeToLog("Audio device restarted successfully");
				setAudioStatus("Audio restarted", juce::Colours::green);
				audioRestartAttempts = 0;
				watchdogTicksSinceRestart = 0;
			}
			else
			{
				juce::Logger::writeToLog("Failed to restart audio: " + error);
				setAudioStatus("Audio restart failed - retrying", juce::Colours::red);
			}
		}
	}
	else if (currentCount > previousCount)
	{
		// Audio is healthy - reset restart counter
		if (audioRestartAttempts != 0)
			setAudioStatus("", juce::Colours::grey);
		audioRestartAttempts = 0;
		watchdogTicksSinceRestart = 0;
	}
	else if (currentDevice == nullptr && previousCount > 0)
	{
		setAudioStatus("Audio device disappeared", juce::Colours::red);
	}

	lastCallbackCount.store(currentCount, std::memory_order_relaxed);
}
