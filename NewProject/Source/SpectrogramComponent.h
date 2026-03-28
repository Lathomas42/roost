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

		// Draw the spectrogram image (no lock needed - only timer writes to it)
		if (spectrogramImage.isValid())
		{
			g.drawImage(spectrogramImage, getLocalBounds().toFloat());
		}

		// Draw amplitude waveform overlay
		auto width = getWidth();
		auto height = getHeight();

		// Read from lock-free buffer
		int readPos = amplitudeReadPos.load(std::memory_order_acquire);
		int writePos = amplitudeWritePos.load(std::memory_order_acquire);
		int available = (writePos - readPos + maxAmplitudeHistory) % maxAmplitudeHistory;

		if (available > 0)
		{
			juce::Path amplitudePath;
			bool first = true;

			int startX = width - available;
			for (int i = 0; i < available; ++i)
			{
				int bufferIndex = (readPos + i) % maxAmplitudeHistory;
				float amplitude = amplitudeBuffer[bufferIndex].load(std::memory_order_relaxed);

				auto x = startX + i;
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
		float threshold = amplitudeThreshold.load(std::memory_order_relaxed);
		if (threshold > 0.0f)
		{
			auto thresholdY = height - (threshold * height);
			g.setColour(juce::Colours::red.withAlpha(0.6f));
			g.drawLine(0.0f, (float)thresholdY, (float)width, (float)thresholdY, 2.0f);

			// Draw threshold label
			g.setColour(juce::Colours::red);
			g.setFont(10.0f);
			g.drawText(juce::String(threshold, 2), width - 50, thresholdY - 15, 45, 12, juce::Justification::right);
		}

		// Draw frequency labels
		g.setColour(juce::Colours::white);
		g.setFont(10.0f);

		g.drawText("8 kHz", 2, 2, 50, 12, juce::Justification::left);
		g.drawText("500 Hz", 2, height - 14, 60, 12, juce::Justification::left);
	}

	void pushNextSampleIntoFifo(float sample) noexcept
	{
		// Track amplitude (lock-free, no allocations)
		auto absSample = std::abs(sample);

		// Simple atomic max - only update if greater (no spin loop!)
		float currentMax = currentAmplitudeMax.load(std::memory_order_relaxed);
		if (absSample > currentMax)
		{
			// Try once to update - if it fails, another thread updated it, which is fine
			currentAmplitudeMax.compare_exchange_weak(currentMax, absSample, std::memory_order_relaxed);
		}

		if (fifoIndex == fftSize)
		{
			bool expected = false;
			if (nextFFTBlockReady.compare_exchange_strong(expected, true, std::memory_order_release))
			{
				juce::zeromem(fftData, sizeof(fftData));
				std::memcpy(fftData, fifo, sizeof(fifo));

				// Store amplitude for this FFT block (lock-free)
				float amplitudeToStore = currentAmplitudeMax.exchange(0.0f, std::memory_order_relaxed);

				// Push to lock-free ring buffer
				int writePos = amplitudeWritePos.load(std::memory_order_relaxed);
				int nextWritePos = (writePos + 1) % maxAmplitudeHistory;

				// Check if buffer is full
				int readPos = amplitudeReadPos.load(std::memory_order_acquire);
				if (nextWritePos != readPos)
				{
					amplitudeBuffer[writePos].store(amplitudeToStore, std::memory_order_relaxed);
					amplitudeWritePos.store(nextWritePos, std::memory_order_release);
				}
			}

			fifoIndex = 0;
		}

		fifo[fifoIndex++] = sample;
	}

	void setAmplitudeThreshold(float threshold)
	{
		amplitudeThreshold.store(juce::jlimit(0.0f, 1.0f, threshold), std::memory_order_relaxed);
	}

	float getAmplitudeThreshold() const
	{
		return amplitudeThreshold.load(std::memory_order_relaxed);
	}

	float getCurrentAmplitude() const
	{
		int writePos = amplitudeWritePos.load(std::memory_order_acquire);
		if (writePos == 0)
			return 0.0f;

		int lastPos = (writePos - 1 + maxAmplitudeHistory) % maxAmplitudeHistory;
		return amplitudeBuffer[lastPos].load(std::memory_order_relaxed);
	}

	void setSampleRate(double newSampleRate)
	{
		sampleRate = newSampleRate;
		updateFrequencyBins();
	}

	void drawNextFrameOfSpectrogram()
	{
		// No lock needed - only called from timer thread

		// Perform FFT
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

		// Shift image left by timeStretch pixels
		int stretch = currentTimeStretch.load(std::memory_order_relaxed);
		spectrogramImage.moveImageSection(0, 0, stretch, 0, width - stretch, height);

		// Calculate and draw new columns
		auto maxLevel = juce::FloatVectorOperations::findMinAndMax(fftData + minBin, maxBin - minBin);

		for (int y = 0; y < height; ++y)
		{
			// Map y position to FFT bin (500 Hz to 8000 Hz range)
			auto invertedY = height - 1 - y;
			auto proportion = (float)invertedY / (float)height;

			// Apply logarithmic scaling
			auto logProportion = std::exp(std::log(proportion) * 0.5f);

			// Map to frequency range
			auto fftDataIndex = minBin + (int)(logProportion * (maxBin - minBin));
			fftDataIndex = juce::jlimit(minBin, maxBin - 1, fftDataIndex);

			auto level = juce::jmap(fftData[fftDataIndex], 0.0f, juce::jmax(maxLevel.getEnd(), 1e-5f), 0.0f, 1.0f);
			auto colour = juce::Colour::fromHSV(level * 0.7f, 0.9f, level, 1.0f);

			// Fill columns for time stretch
			for (int x = 0; x < stretch; ++x)
			{
				spectrogramImage.setPixelAt(width - 1 - x, y, colour);
			}
		}

		// Advance read position to keep amplitude history in sync
		int readPos = amplitudeReadPos.load(std::memory_order_acquire);
		int writePos = amplitudeWritePos.load(std::memory_order_acquire);
		int available = (writePos - readPos + maxAmplitudeHistory) % maxAmplitudeHistory;

		// Keep only what fits on screen
		if (available > width)
		{
			int toRemove = available - width;
			amplitudeReadPos.store((readPos + toRemove) % maxAmplitudeHistory, std::memory_order_release);
		}
	}

	void setScrollSpeed(int speed)
	{
		setTimeStretch(speed);
	}

	void setTimeStretch(int pixelsPerFFT)
	{
		currentTimeStretch.store(juce::jlimit(1, 5, pixelsPerFFT), std::memory_order_relaxed);
		decimationFactor = 1; // Process every FFT block
	}

	void setDecimation(int factor)
	{
		decimationFactor = juce::jlimit(1, 10, factor);
	}

	void reset()
	{
		// Called from UI thread - safe to modify state
		juce::zeromem(fifo, sizeof(fifo));
		juce::zeromem(fftData, sizeof(fftData));
		fifoIndex = 0;
		nextFFTBlockReady.store(false, std::memory_order_release);
		decimationCounter = 0;
		currentAmplitudeMax.store(0.0f, std::memory_order_relaxed);

		// Reset amplitude buffer
		amplitudeReadPos.store(0, std::memory_order_release);
		amplitudeWritePos.store(0, std::memory_order_release);

		// Clear the spectrogram image
		if (spectrogramImage.isValid())
		{
			spectrogramImage.clear(spectrogramImage.getBounds(), juce::Colours::black);
		}
	}

private:
	void timerCallback() override
	{
		bool expected = true;
		if (nextFFTBlockReady.compare_exchange_strong(expected, false, std::memory_order_acquire))
		{
			drawNextFrameOfSpectrogram();
			repaint();
		}
	}

	void updateFrequencyBins()
	{
		if (sampleRate > 0.0)
		{
			auto frequencyPerBin = sampleRate / (double)fftSize;

			minBin = (int)(minFrequency / frequencyPerBin);
			maxBin = (int)(maxFrequency / frequencyPerBin);

			minBin = juce::jlimit(0, fftSize / 2, minBin);
			maxBin = juce::jlimit(minBin + 1, fftSize / 2, maxBin);
		}
	}

	static constexpr auto fftOrder = 11;
	static constexpr auto fftSize = 1 << fftOrder;
	static constexpr double minFrequency = 500.0;
	static constexpr double maxFrequency = 8000.0;
	static constexpr int maxAmplitudeHistory = 4096; // Ring buffer size

	juce::dsp::FFT forwardFFT{ fftOrder };
	juce::Image spectrogramImage;

	float fifo[fftSize]{};
	float fftData[2 * fftSize]{};
	int fifoIndex = 0;
	std::atomic<bool> nextFFTBlockReady{ false };

	std::atomic<int> currentTimeStretch{ 1 };
	int decimationFactor = 1;
	int decimationCounter = 0;

	double sampleRate = 48000.0;
	int minBin = 0;
	int maxBin = fftSize / 2;

	// Lock-free amplitude tracking using ring buffer
	std::array<std::atomic<float>, maxAmplitudeHistory> amplitudeBuffer;
	std::atomic<int> amplitudeWritePos{ 0 };
	std::atomic<int> amplitudeReadPos{ 0 };
	std::atomic<float> currentAmplitudeMax{ 0.0f };
	std::atomic<float> amplitudeThreshold{ 0.0f };

	JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SpectrogramComponent)
};
