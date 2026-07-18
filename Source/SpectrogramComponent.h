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
			int startX = width - available;

			// Detector-state shading: translucent bands behind the traces showing
			// when the detector was a candidate (fired, not yet confirmed) vs.
			// actually recording - so the confirmation gate is visible live,
			// not just inferable from the status label.
			{
				int runStart = 0;
				int runState = detectorStateBuffer[readPos].load(std::memory_order_relaxed);
				for (int i = 1; i <= available; ++i)
				{
					int state = (i < available)
						? detectorStateBuffer[(readPos + i) % maxAmplitudeHistory].load(std::memory_order_relaxed)
						: -1; // sentinel: forces the final run to flush below
					if (state != runState)
					{
						if (runState == 1)
							g.setColour(juce::Colours::yellow.withAlpha(0.18f));
						else if (runState == 2)
							g.setColour(juce::Colours::limegreen.withAlpha(0.18f));

						if (runState != 0)
							g.fillRect((float)(startX + runStart), 0.0f, (float)(i - runStart), (float)height);

						runStart = i;
						runState = state;
					}
				}
			}

			// Draws one scrolling trace from a ring buffer, in lockstep with the
			// spectrogram image and the other traces (all share readPos/available).
			auto strokeTrace = [&](auto&& sampleAt, juce::Colour colour, float thickness)
			{
				juce::Path path;
				bool first = true;
				for (int i = 0; i < available; ++i)
				{
					float value = sampleAt((readPos + i) % maxAmplitudeHistory);
					auto x = (float)(startX + i);
					auto y = (float)height - (value * (float)height); // 0.0 = bottom, 1.0 = top

					if (first) { path.startNewSubPath(x, y); first = false; }
					else path.lineTo(x, y);
				}
				g.setColour(colour);
				g.strokePath(path, juce::PathStrokeType(thickness));
			};

			// Adaptive effective threshold - the live decision boundary (moves as
			// the noise floor is tracked), drawn under the traces it gates.
			strokeTrace([this](int idx) { return effectiveThresholdBuffer[idx].load(std::memory_order_relaxed); },
						juce::Colours::orange.withAlpha(0.8f), 1.2f);

			// Detector envelope - what the (band-limited) detector actually sees,
			// as distinct from the raw broadband amplitude below.
			strokeTrace([this](int idx) { return envelopeBuffer[idx].load(std::memory_order_relaxed); },
						juce::Colours::cyan.withAlpha(0.9f), 1.5f);

			// Raw amplitude (unchanged, drawn last/on top - the original trace).
			strokeTrace([this](int idx) { return amplitudeBuffer[idx].load(std::memory_order_relaxed); },
						juce::Colours::lime.withAlpha(0.8f), 1.5f);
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

					// Sampled at the same rate/index as amplitude, so all four
					// traces stay in lockstep with no separate bookkeeping.
					envelopeBuffer[writePos].store(currentEnvelopeValue.load(std::memory_order_relaxed), std::memory_order_relaxed);
					effectiveThresholdBuffer[writePos].store(currentEffectiveThreshold.load(std::memory_order_relaxed), std::memory_order_relaxed);
					detectorStateBuffer[writePos].store(currentDetectorState.load(std::memory_order_relaxed), std::memory_order_relaxed);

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

	// Detector state: 0 = idle/waiting, 1 = candidate (detector fired, not yet
	// confirmed), 2 = confirmed/recording. Call once per audio block from
	// Track (any thread - lock-free) with the SoundDetector's own live envelope
	// and effective (adaptive) threshold, so the scrolling display can show
	// exactly what the detector is seeing, not just the raw waveform.
	void updateDetectorState(float envelopeValue, float effectiveThreshold, int state) noexcept
	{
		currentEnvelopeValue.store(envelopeValue, std::memory_order_relaxed);
		currentEffectiveThreshold.store(effectiveThreshold, std::memory_order_relaxed);
		currentDetectorState.store(state, std::memory_order_relaxed);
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
		currentEnvelopeValue.store(0.0f, std::memory_order_relaxed);
		currentEffectiveThreshold.store(0.0f, std::memory_order_relaxed);
		currentDetectorState.store(0, std::memory_order_relaxed);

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

	// Detector overlay: envelope/effective-threshold/state traces, sampled into
	// these parallel ring buffers at the same index as amplitudeBuffer (see
	// pushNextSampleIntoFifo) so all four scroll together with no extra
	// read/write-position bookkeeping.
	std::array<std::atomic<float>, maxAmplitudeHistory> envelopeBuffer;
	std::array<std::atomic<float>, maxAmplitudeHistory> effectiveThresholdBuffer;
	std::array<std::atomic<int>, maxAmplitudeHistory> detectorStateBuffer;
	std::atomic<float> currentEnvelopeValue{ 0.0f };
	std::atomic<float> currentEffectiveThreshold{ 0.0f };
	std::atomic<int> currentDetectorState{ 0 };

	JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SpectrogramComponent)
};
