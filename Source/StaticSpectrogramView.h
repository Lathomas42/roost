/*
  ==============================================================================

    StaticSpectrogramView.h
    Author:  Latho

    Renders a single, non-scrolling spectrogram image for one recorded WAV
    file - the review counterpart to the live scrolling SpectrogramComponent.
    Same frequency mapping/colour scheme (500Hz-8kHz, log-scaled, HSV colour)
    for visual consistency with the live view, but computed once over the
    whole file rather than streamed in real time.

  ==============================================================================
*/

#pragma once
#include <JuceHeader.h>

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

        constexpr int fftOrder = 10;
        constexpr int fftSize = 1 << fftOrder;
        juce::dsp::FFT fft(fftOrder);
        std::vector<float> fftData(2 * fftSize, 0.0f);

        double frequencyPerBin = sampleRate / (double)fftSize;
        int minBin = juce::jlimit(0, fftSize / 2, (int)(500.0 / frequencyPerBin));
        int maxBin = juce::jlimit(minBin + 1, fftSize / 2, (int)(8000.0 / frequencyPerBin));

        image = juce::Image(juce::Image::RGB, width, height, true);
        image.clear(image.getBounds(), juce::Colours::black);

        for (int x = 0; x < width; ++x)
        {
            int startSample = (int)((juce::int64)x * numSamples / juce::jmax(1, width));
            int available = juce::jmin(fftSize, numSamples - startSample);
            if (available <= 0)
                break;

            std::fill(fftData.begin(), fftData.end(), 0.0f);
            std::memcpy(fftData.data(), data + startSample, sizeof(float) * (size_t)available);

            fft.performFrequencyOnlyForwardTransform(fftData.data());

            auto maxLevel = juce::FloatVectorOperations::findMinAndMax(fftData.data() + minBin, maxBin - minBin);

            for (int y = 0; y < height; ++y)
            {
                int invertedY = height - 1 - y;
                float proportion = (float)invertedY / (float)height;
                float logProportion = std::exp(std::log(juce::jmax(proportion, 1.0e-6f)) * 0.5f);

                int fftDataIndex = minBin + (int)(logProportion * (maxBin - minBin));
                fftDataIndex = juce::jlimit(minBin, maxBin - 1, fftDataIndex);

                float level = juce::jmap(fftData[(size_t)fftDataIndex], 0.0f,
                                          juce::jmax(maxLevel.getEnd(), 1e-5f), 0.0f, 1.0f);
                auto colour = juce::Colour::fromHSV(level * 0.7f, 0.9f, level, 1.0f);
                image.setPixelAt(x, y, colour);
            }
        }

        repaint();
    }

    juce::File currentFile;
    juce::Image image;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(StaticSpectrogramView)
};
