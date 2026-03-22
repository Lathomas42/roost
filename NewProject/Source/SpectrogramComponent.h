/*
  ==============================================================================

    SpectrogramComponent.h
    Created: 28 Feb 2026 12:00:00pm
    Author:  Latho

  ==============================================================================
*/

#pragma once
#include <JuceHeader.h>

class SpectrogramComponent : public juce::Component, private juce::Timer
{
public:
	SpectrogramComponent()
	{
		setOpaque(true);
		startTimerHz(60); // 60 FPS refresh rate
	}

	~SpectrogramComponent() override
	{
		stopTimer();
	}

	void paint(juce::Graphics& g) override
	{
		g.fillAll(juce::Colours::black);

		const juce::ScopedLock lock(pathCreationLock);

		// Draw the spectrogram image
		if (spectrogramImage.isValid())
		{
			g.drawImage(spectrogramImage, getLocalBounds().toFloat());
		}

		// Draw amplitude waveform overlay
		auto width = getWidth();
		auto height = getHeight();

		if (!amplitudeHistory.empty())
		{
			juce::Path amplitudePath;
			bool first = true;

			for (size_t i = 0; i < amplitudeHistory.size(); ++i)
			{
				auto x = width - amplitudeHistory.size() + i;
				auto amplitude = amplitudeHistory[i];
				auto y = height - (amplitude * height); // 0.0 = bottom, 1.0 = top

				if (first)
				{
					amplitudePath.startNewSubPath((float)x, (float)y);
					first = false;
				}
				else
				{
					amplitudePath.lineTo((float)x, (float)y);
				}
			}

			g.setColour(juce::Colours::lime.withAlpha(0.8f));
			g.strokePath(amplitudePath, juce::PathStrokeType(1.5f));
		}

		// Draw threshold line
		if (amplitudeThreshold > 0.0f)
		{
			auto thresholdY = height - (amplitudeThreshold * height);
			g.setColour(juce::Colours::red.withAlpha(0.6f));
			g.drawLine(0.0f, (float)thresholdY, (float)width, (float)thresholdY, 2.0f);

			// Draw threshold label
			g.setColour(juce::Colours::red);
			g.setFont(10.0f);
			g.drawText(juce::String(amplitudeThreshold, 2), width - 50, thresholdY - 15, 45, 12, juce::Justification::right);
		}

		// Draw frequency labels
		g.setColour(juce::Colours::white);
		g.setFont(10.0f);

		g.drawText("8 kHz", 2, 2, 50, 12, juce::Justification::left);
		g.drawText("500 Hz", 2, height - 14, 60, 12, juce::Justification::left);
	}

	void pushNextSampleIntoFifo(float sample) noexcept
	{
		// Track amplitude
		auto absSample = std::abs(sample);
		if (absSample > currentAmplitude)
			currentAmplitude = absSample;

		if (fifoIndex == fftSize)
		{
			if (!nextFFTBlockReady)
			{
				juce::zeromem(fftData, sizeof(fftData));
				std::memcpy(fftData, fifo, sizeof(fifo));
				nextFFTBlockReady = true;

				// Store amplitude for this FFT block
				pushAmplitudeToHistory(currentAmplitude);
				currentAmplitude = 0.0f;
			}

			fifoIndex = 0;
		}

		fifo[fifoIndex++] = sample;
	}

	void setAmplitudeThreshold(float threshold)
	{
		amplitudeThreshold = juce::jlimit(0.0f, 1.0f, threshold);
	}

	float getAmplitudeThreshold() const
	{
		return amplitudeThreshold;
	}

	float getCurrentAmplitude() const
	{
		return !amplitudeHistory.empty() ? amplitudeHistory.back() : 0.0f;
	}

	void setSampleRate(double newSampleRate)
	{
		sampleRate = newSampleRate;
		updateFrequencyBins();
	}

	void drawNextFrameOfSpectrogram()
	{
		const juce::ScopedLock lock(pathCreationLock);



		// Perform FFT
		// Don't skip FFT blocks when stretching time
		if (++decimationCounter >= decimationFactor)
		{
			forwardFFT.performFrequencyOnlyForwardTransform(fftData);
			decimationCounter = 0;
		}

		// Get bounds
		auto width = getWidth();
		auto height = getHeight();

		if (width == 0 || height == 0)
			return;

		// Create or recreate image if needed
		if (!spectrogramImage.isValid() || spectrogramImage.getWidth() != width || spectrogramImage.getHeight() != height)
		{
			spectrogramImage = juce::Image(juce::Image::RGB, width, height, true);
		}

		// Shift image left by timeStretch pixels (each FFT gets this many pixels)
		spectrogramImage.moveImageSection(0, 0, timeStretch, 0, width - timeStretch, height);

		// Calculate and draw ALL new columns (fill the gap created by timeStretch)
		auto maxLevel = juce::FloatVectorOperations::findMinAndMax(fftData + minBin, maxBin - minBin);

		for (int y = 0; y < height; ++y)
		{
			// Map y position to FFT bin (500 Hz to 8000 Hz range)
			// Invert y so high frequencies are at top
			auto invertedY = height - 1 - y;
			auto proportion = (float)invertedY / (float)height;

			// Apply logarithmic scaling for better frequency perception
			auto logProportion = std::exp(std::log(proportion) * 0.5f);

			// Map to our frequency range
			auto fftDataIndex = minBin + (int)(logProportion * (maxBin - minBin));
			fftDataIndex = juce::jlimit(minBin, maxBin - 1, fftDataIndex);

			auto level = juce::jmap(fftData[fftDataIndex], 0.0f, juce::jmax(maxLevel.getEnd(), 1e-5f), 0.0f, 1.0f);
			auto colour = juce::Colour::fromHSV(level * 0.7f, 0.9f, level, 1.0f);

			// Fill all columns for this FFT block (stretch in time)
			for (int x = 0; x < timeStretch; ++x)
			{
				spectrogramImage.setPixelAt(width - 1 - x, y, colour);
			}
		}
	}

	void setScrollSpeed(int speed)
	{
		// Legacy support - maps to time stretch
		setTimeStretch(speed);
	}

	void setTimeStretch(int pixelsPerFFT)
	{
		const juce::ScopedLock lock(pathCreationLock);

		if (timeStretch != pixelsPerFFT)
		{
			timeStretch = juce::jlimit(1, 5, pixelsPerFFT);
			// Clear amplitude history when changing stretch so it rebuilds at new rate
			amplitudeHistory.clear();
		}

		// Reduce decimation when stretching to maintain smooth appearance
		decimationFactor = 1; // Process every FFT block
	}

	void setDecimation(int factor)
	{
		decimationFactor = juce::jlimit(1, 10, factor);
	}

	void reset()
	{
		const juce::ScopedLock lock(pathCreationLock);

		// Clear all buffers and state
		juce::zeromem(fifo, sizeof(fifo));
		juce::zeromem(fftData, sizeof(fftData));
		fifoIndex = 0;
		nextFFTBlockReady = false;
		decimationCounter = 0;
		currentAmplitude = 0.0f;
		amplitudeHistory.clear();

		// Clear the spectrogram image
		if (spectrogramImage.isValid())
		{
			spectrogramImage.clear(spectrogramImage.getBounds(), juce::Colours::black);
		}
	}

private:
	void timerCallback() override
	{
		if (nextFFTBlockReady)
		{
			drawNextFrameOfSpectrogram();
			nextFFTBlockReady = false;
			repaint();
		}
	}

	void pushAmplitudeToHistory(float amplitude)
	{
		const juce::ScopedLock lock(pathCreationLock);

		// Push amplitude value multiple times to match timeStretch
		// This keeps the amplitude envelope synchronized with the spectrogram
		for (int i = 0; i < timeStretch; ++i)
		{
			amplitudeHistory.push_back(amplitude);
		}

		// Keep history size matching screen width
		auto maxSize = getWidth();
		if (maxSize > 0 && (int)amplitudeHistory.size() > maxSize)
		{
			amplitudeHistory.erase(amplitudeHistory.begin(), 
								   amplitudeHistory.begin() + (amplitudeHistory.size() - maxSize));
		}
	}

	void updateFrequencyBins()
	{
		if (sampleRate > 0.0)
		{
			// Calculate FFT bin indices for 500 Hz and 8000 Hz
			// Frequency per bin = sampleRate / fftSize
			auto frequencyPerBin = sampleRate / (double)fftSize;

			minBin = (int)(minFrequency / frequencyPerBin);
			maxBin = (int)(maxFrequency / frequencyPerBin);

			// Clamp to valid range
			minBin = juce::jlimit(0, fftSize / 2, minBin);
			maxBin = juce::jlimit(minBin + 1, fftSize / 2, maxBin);
		}
	}

	static constexpr auto fftOrder = 11;
	static constexpr auto fftSize = 1 << fftOrder;
	static constexpr double minFrequency = 500.0;
	static constexpr double maxFrequency = 8000.0;

	juce::dsp::FFT forwardFFT{ fftOrder };
	juce::Image spectrogramImage;

	float fifo[fftSize];
	float fftData[2 * fftSize];
	int fifoIndex = 0;
	bool nextFFTBlockReady = false;

	int scrollSpeed = 2;          // Legacy - now use timeStretch
	int timeStretch = 1;          // How many pixels each FFT block occupies
	int decimationFactor = 1;     // Skip this many FFT blocks before updating
	int decimationCounter = 0;

	double sampleRate = 48000.0;
	int minBin = 0;
	int maxBin = fftSize / 2;

	// Amplitude tracking
	std::vector<float> amplitudeHistory;
	float currentAmplitude = 0.0f;
	float amplitudeThreshold = 0.0f;

	juce::CriticalSection pathCreationLock;

	JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SpectrogramComponent)
};
