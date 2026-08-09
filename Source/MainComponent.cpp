#include "MainComponent.h"

//==============================================================================
MainComponent::MainComponent()
{
	// Get settings file location
	auto appDataDir = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
		.getChildFile("Roost");

	settingsFile = appDataDir.getChildFile("settings.xml");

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
	track->onRemoveRequested = [this, track]() { removeTrack(track); };
	track->onHeightChanged = [this]() { resized(); };

	// Seed from the shared detector-defaults template so new boxes start
	// already-tuned instead of at hardcoded factory defaults.
	track->setThresholdValue(detectorDefaults.threshold);
	track->setPreRollValue(detectorDefaults.preRoll);
	track->setDetectionWindowValue(detectorDefaults.detectionWindow);
	track->setCrossingsThresholdValue(detectorDefaults.crossingsThreshold);
	track->setConfirmValue(detectorDefaults.confirmDuration);
	track->setSilenceValue(detectorDefaults.silenceDuration);
	track->setAdaptiveEnabledValue(detectorDefaults.adaptive);

	track->setSize(760, track->getPreferredHeight());
	track->setRecordingFolder(recordingFolder);
	tracks.add(track);
	tracksContainer.addAndMakeVisible(track);
	resized();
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
			tracks.remove(index); // OwnedArray deletes it (dtor detaches mic listener)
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

		// Push into every existing track. Use the "live" setters for pre-roll
		// and confirm duration specifically - those two need to lock and resize
		// buffers sized for the current sample rate, which only the live
		// setters (not the XML-load-time "Value" setters) do.
		for (auto* track : tracks)
		{
			track->setThresholdValue(v.threshold);
			track->setPreRollDuration(v.preRoll);
			track->setDetectionWindowValue(v.detectionWindow);
			track->setCrossingsThresholdValue(v.crossingsThreshold);
			track->setConfirmDuration(v.confirmDuration);
			track->setSilenceValue(v.silenceDuration);
			track->setAdaptiveEnabledValue(v.adaptive);
		}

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

	// Second row: folder + audio status
	auto infoBar = bounds.removeFromTop(24);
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
	defaultsElement->setAttribute("threshold", detectorDefaults.threshold);
	defaultsElement->setAttribute("preRoll", detectorDefaults.preRoll);
	defaultsElement->setAttribute("detectionWindow", detectorDefaults.detectionWindow);
	defaultsElement->setAttribute("crossingsThreshold", detectorDefaults.crossingsThreshold);
	defaultsElement->setAttribute("confirmDuration", detectorDefaults.confirmDuration);
	defaultsElement->setAttribute("silenceDuration", detectorDefaults.silenceDuration);
	defaultsElement->setAttribute("adaptive", detectorDefaults.adaptive);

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
		trackElement->setAttribute("silenceDuration", track->getSilenceDuration());
		trackElement->setAttribute("confirmDuration", track->getConfirmDuration());
		trackElement->setAttribute("adaptive", track->getAdaptiveEnabled());
		trackElement->setAttribute("settingsExpanded", track->getSettingsExpanded());
		trackElement->setAttribute("useSongDetector", track->getUseSongDetector());
		trackElement->setAttribute("snrMargin", track->getSnrMargin());
		trackElement->setAttribute("minSyllables", track->getMinSyllables());
		trackElement->setAttribute("boutGap", track->getBoutGap());
		trackElement->setAttribute("minBoutSyllables", track->getMinBoutSyllables());
	}

	// Create directory if needed
	settingsFile.getParentDirectory().createDirectory();

	// Save to file
	if (!xml->writeTo(settingsFile))
		juce::Logger::writeToLog("Failed to save settings to " + settingsFile.getFullPathName());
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
	{
		detectorDefaults.threshold = (float)defaultsElement->getDoubleAttribute("threshold", 0.1);
		detectorDefaults.preRoll = (float)defaultsElement->getDoubleAttribute("preRoll", 0.5);
		detectorDefaults.detectionWindow = (float)defaultsElement->getDoubleAttribute("detectionWindow", SoundDetector::DEFAULT_DETECTION_WINDOW);
		detectorDefaults.crossingsThreshold = defaultsElement->getIntAttribute("crossingsThreshold", SoundDetector::DEFAULT_CROSSINGS_THRESHOLD);
		detectorDefaults.confirmDuration = (float)defaultsElement->getDoubleAttribute("confirmDuration", 0.25);
		detectorDefaults.silenceDuration = (float)defaultsElement->getDoubleAttribute("silenceDuration", 0.3);
		detectorDefaults.adaptive = defaultsElement->getBoolAttribute("adaptive", true);
	}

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
			track->onRemoveRequested = [this, track]() { removeTrack(track); };
			track->onHeightChanged = [this]() { resized(); };

			// Restore settings
			track->setTrackName(trackElement->getStringAttribute("name", "Track " + juce::String(tracks.size() + 1)));
			track->setThresholdValue((float)trackElement->getDoubleAttribute("threshold", 0.1));
			track->setPreRollValue((float)trackElement->getDoubleAttribute("preRoll", 0.5));
			track->setSpectrogramSpeed(trackElement->getIntAttribute("spectrogramSpeed", 2));
			track->setDetectionWindowValue((float)trackElement->getDoubleAttribute("detectionWindow", SoundDetector::DEFAULT_DETECTION_WINDOW));
			track->setCrossingsThresholdValue(trackElement->getIntAttribute("crossingsThreshold", SoundDetector::DEFAULT_CROSSINGS_THRESHOLD));
			track->setSilenceValue((float)trackElement->getDoubleAttribute("silenceDuration", 0.3));
			track->setConfirmValue((float)trackElement->getDoubleAttribute("confirmDuration", 0.25));
			track->setAdaptiveEnabledValue(trackElement->getBoolAttribute("adaptive", true));
			track->setSnrMarginValue((float)trackElement->getDoubleAttribute("snrMargin", SongDetector::DEFAULT_SNR_MARGIN_DB));
			track->setMinSyllablesValue(trackElement->getIntAttribute("minSyllables", SongDetector::DEFAULT_MIN_SYLLABLES));
			track->setBoutGapValue((float)trackElement->getDoubleAttribute("boutGap", SongDetector::DEFAULT_BOUT_GAP));
			track->setMinBoutSyllablesValue(trackElement->getIntAttribute("minBoutSyllables", 10));
			// Default false: an existing rig keeps the detector it was running
			// until the A/B is deliberately switched over.
			track->setUseSongDetectorValue(trackElement->getBoolAttribute("useSongDetector", false));
			track->setSettingsExpanded(trackElement->getBoolAttribute("settingsExpanded", false));
			track->setRecordingFolder(recordingFolder);
			track->setSize(760, track->getPreferredHeight());

			tracks.add(track);
			tracksContainer.addAndMakeVisible(track);
		}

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
