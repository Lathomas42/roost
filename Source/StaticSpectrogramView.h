/*
  ==============================================================================

    StaticSpectrogramView.h
    Author:  Latho

    Renders a single, non-scrolling spectrogram image for one recorded WAV
    file - the review counterpart to the live scrolling SpectrogramComponent.
    Unlike the live view (which normalizes and colours each column
    independently as it streams in, since it can't see the future), this
    renders the whole clip at once, so it uses a proper dB-scaled magnitude
    and one global brightness reference across the whole file - quiet
    background stays dark and only real signal lights up, rather than every
    column (including near-silence) being independently stretched to full
    contrast.

  ==============================================================================
*/

#pragma once
#include <JuceHeader.h>
#include "SpectrogramColourRamp.h"

class StaticSpectrogramView : public juce::Component
{
public:
    StaticSpectrogramView() = default;

    void setFile(const juce::File& file)
    {
        currentFile = file;
        rebuildImage();
    }

    void clear()
    {
        currentFile = juce::File();
        image = juce::Image();
        repaint();
    }

    void resized() override
    {
        rebuildImage();
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colours::black);

        if (image.isValid())
        {
            g.drawImage(image, getLocalBounds().toFloat());
        }
        else
        {
            g.setColour(juce::Colours::grey);
            g.setFont(13.0f);
            g.drawText(currentFile.existsAsFile() ? "Could not render this file" : "Select a detection to preview",
                       getLocalBounds(), juce::Justification::centred);
        }

        if (image.isValid())
        {
            g.setColour(juce::Colours::white);
            g.setFont(10.0f);
            g.drawText("8 kHz", 2, 2, 50, 12, juce::Justification::left);
            g.drawText("500 Hz", 2, getHeight() - 14, 60, 12, juce::Justification::left);
        }
    }

private:
    static constexpr float minMagnitude = 1.0e-9f;
    static constexpr float silenceDb = -180.0f;

    // Matches SpectrogramComponent::magnitudeToDb - see the note there. `x + 1e-9f`
    // yields -inf for zero and NaN for anything negative, and NaN survives jlimit
    // to paint the top (near-white) end of the ramp.
    static float magnitudeToDb(float magnitude) noexcept
    {
        if (!std::isfinite(magnitude) || magnitude <= minMagnitude)
            return silenceDb;
        return 20.0f * std::log10(magnitude);
    }

    void rebuildImage()
    {
        auto width = getWidth();
        auto height = getHeight();

        if (width <= 0 || height <= 0 || !currentFile.existsAsFile())
        {
            image = juce::Image();
            repaint();
            return;
        }

        juce::AudioFormatManager formatManager;
        formatManager.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader(formatManager.createReaderFor(currentFile));

        if (reader == nullptr || reader->lengthInSamples <= 0)
        {
            image = juce::Image();
            repaint();
            return;
        }

        // Safety cap (5 minutes) - review clips are seconds long; this just
        // guards against ever trying to load something unexpectedly huge.
        const int numSamples = (int)juce::jmin<juce::int64>(reader->lengthInSamples,
                                                              (juce::int64)(reader->sampleRate * 60.0 * 5));

        juce::AudioBuffer<float> buffer(1, numSamples);
        reader->read(&buffer, 0, numSamples, 0, true, false);
        const float* data = buffer.getReadPointer(0);
        double sampleRate = reader->sampleRate;

        // Matches the live SpectrogramComponent's frequency resolution (2048-point
        // FFT), plus a Hann window to cut spectral leakage/smearing that a bare
        // rectangular window produces.
        constexpr int fftOrder = 11;
        constexpr int fftSize = 1 << fftOrder;
        juce::dsp::FFT fft(fftOrder);
        juce::dsp::WindowingFunction<float> window(fftSize, juce::dsp::WindowingFunction<float>::hann);
        std::vector<float> fftData((size_t)(2 * fftSize), 0.0f);

        double frequencyPerBin = sampleRate / (double)fftSize;
        int minBin = juce::jlimit(0, fftSize / 2, (int)(500.0 / frequencyPerBin));
        int maxBin = juce::jlimit(minBin + 1, fftSize / 2, (int)(8000.0 / frequencyPerBin));
        int numBins = maxBin - minBin;

        // Pass 1: compute dB magnitude for every column/bin up front, so pass 2
        // can normalize against one global peak instead of per-column (which is
        // what made quiet background render as noisy static - every column,
        // even near-silent ones, got independently stretched to full contrast).
        std::vector<float> dbValues((size_t)width * (size_t)numBins, -120.0f);
        float globalMaxDb = -120.0f;

        for (int x = 0; x < width; ++x)
        {
            int startSample = (int)((juce::int64)x * numSamples / juce::jmax(1, width));
            int available = juce::jmin(fftSize, numSamples - startSample);
            if (available <= 0)
                break;

            std::fill(fftData.begin(), fftData.end(), 0.0f);
            std::memcpy(fftData.data(), data + startSample, sizeof(float) * (size_t)available);
            window.multiplyWithWindowingTable(fftData.data(), (size_t)fftSize);

            fft.performFrequencyOnlyForwardTransform(fftData.data());

            for (int b = 0; b < numBins; ++b)
            {
                float magnitude = fftData[(size_t)(minBin + b)];
                float db = magnitudeToDb(magnitude);
                dbValues[(size_t)x * (size_t)numBins + (size_t)b] = db;
                globalMaxDb = juce::jmax(globalMaxDb, db);
            }
        }

        // Everything within dynamicRangeDb of the loudest moment in the clip
        // gets some colour; anything quieter fades to black.
        constexpr float dynamicRangeDb = 70.0f;

        // A digitally silent (or near-silent) clip puts every bin at the dB floor,
        // which would make floorDb lower still and stretch that flat nothing across
        // the entire ramp - rendering the clip solid pale-yellow rather than black.
        if (!std::isfinite(globalMaxDb) || globalMaxDb <= silenceDb + dynamicRangeDb)
        {
            image = juce::Image(juce::Image::RGB, width, height, true);
            image.clear(image.getBounds(), juce::Colours::black);
            repaint();
            return;
        }

        float floorDb = globalMaxDb - dynamicRangeDb;
        const juce::ColourGradient& ramp = getSpectrogramColourRamp();

        image = juce::Image(juce::Image::RGB, width, height, true);
        image.clear(image.getBounds(), juce::Colours::black);

        for (int x = 0; x < width; ++x)
        {
            for (int y = 0; y < height; ++y)
            {
                int invertedY = height - 1 - y;
                float proportion = (float)invertedY / (float)height;
                float logProportion = std::exp(std::log(juce::jmax(proportion, 1.0e-6f)) * 0.5f);

                int binIndex = juce::jlimit(0, numBins - 1, (int)(logProportion * (numBins - 1)));
                float db = dbValues[(size_t)x * (size_t)numBins + (size_t)binIndex];
                float level = (db - floorDb) / dynamicRangeDb;
                if (!std::isfinite(level))
                    level = 0.0f;
                level = juce::jlimit(0.0f, 1.0f, level);

                image.setPixelAt(x, y, ramp.getColourAtPosition((double)level));
            }
        }

        repaint();
    }

    juce::File currentFile;
    juce::Image image;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(StaticSpectrogramView)
};
