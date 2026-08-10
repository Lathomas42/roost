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
#include <algorithm>
#include <memory>
#include <vector>
#include "SpectrogramColourRamp.h"
#include "SongAnalysis.h"

class StaticSpectrogramView : public juce::Component
{
public:
    StaticSpectrogramView() = default;

    void setFile(const juce::File& file)
    {
        currentFile = file;
        rebuildImage();
    }

    // Detector trace for the clip currently shown. Optional: with no analysis the
    // view is just the spectrogram it always was. Shared rather than copied
    // because HistoryComponent caches these and they are not small.
    void setAnalysis(std::shared_ptr<const SongAnalysis> a)
    {
        const bool hadPanel = !getTracePanelArea().isEmpty();
        analysis = std::move(a);

        // Gaining or losing the trace panel changes the spectrogram's height, so
        // the image has to be rebuilt at the new size rather than stretched.
        if (hadPanel != !getTracePanelArea().isEmpty())
            rebuildImage();
        else
            repaint();
    }

    void clear()
    {
        currentFile = juce::File();
        image = juce::Image();
        analysis.reset();
        repaint();
    }

    void resized() override
    {
        rebuildImage();
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colours::black);

        auto specArea = getSpectrogramArea();

        if (image.isValid())
        {
            g.drawImage(image, specArea.toFloat());
        }
        else
        {
            g.setColour(juce::Colours::grey);
            g.setFont(13.0f);
            g.drawText(currentFile.existsAsFile() ? "Could not render this file" : "Select a detection to preview",
                       getLocalBounds(), juce::Justification::centred);
            return;
        }

        g.setColour(juce::Colours::white);
        g.setFont(10.0f);
        g.drawText("8 kHz", specArea.getX() + 2, specArea.getY() + 2, 50, 12, juce::Justification::left);
        g.drawText("500 Hz", specArea.getX() + 2, specArea.getBottom() - 14, 60, 12, juce::Justification::left);

        drawDetectorPanel(g);
    }

private:
    // The trace panel only appears when there is an analysis to draw, so a clip
    // with none keeps the full-height spectrogram it always had.
    static constexpr int tracePanelHeight = 96;

    juce::Rectangle<int> getSpectrogramArea() const
    {
        auto b = getLocalBounds();
        if (analysis && analysis->isValid() && b.getHeight() > tracePanelHeight * 2)
            b.removeFromBottom(tracePanelHeight);
        return b;
    }

    juce::Rectangle<int> getTracePanelArea() const
    {
        auto b = getLocalBounds();
        if (analysis && analysis->isValid() && b.getHeight() > tracePanelHeight * 2)
            return b.removeFromBottom(tracePanelHeight);
        return {};
    }

    // Band energy against the gate the SNR margin implies, on a dB axis. This is
    // the view that makes the margin a decision you can see rather than a number
    // you guess: the gate is drawn through the song, so which syllables clear it
    // (and which are about to stop clearing it) is directly readable.
    void drawDetectorPanel(juce::Graphics& g)
    {
        auto area = getTracePanelArea();
        if (area.isEmpty() || analysis == nullptr || !analysis->isValid())
            return;

        const auto& a = *analysis;
        const int n = (int)a.frameDb.size();

        g.setColour(juce::Colour::fromRGB(14, 16, 22));
        g.fillRect(area);
        g.setColour(juce::Colours::darkgrey.withAlpha(0.6f));
        g.drawLine((float)area.getX(), (float)area.getY(),
                   (float)area.getRight(), (float)area.getY(), 1.0f);

        // Range from the tracked floor up to the loudest frame, with headroom, so
        // the gate always sits somewhere readable regardless of recording level.
        float lo = *std::min_element(a.noiseFloorDb.begin(), a.noiseFloorDb.end());
        float hi = *std::max_element(a.frameDb.begin(), a.frameDb.end());
        if (!std::isfinite(lo) || !std::isfinite(hi) || hi - lo < 6.0f)
        {
            lo = (std::isfinite(lo) ? lo : -90.0f);
            hi = lo + 30.0f;
        }
        lo -= 4.0f; hi += 4.0f;

        auto yFor = [&](float db)
        {
            const float t = juce::jlimit(0.0f, 1.0f, (db - lo) / (hi - lo));
            return (float)area.getBottom() - t * (float)area.getHeight();
        };
        auto xFor = [&](int frame)
        {
            return (float)area.getX() + (float)frame / (float)juce::jmax(1, n - 1)
                                          * (float)area.getWidth();
        };

        // Bout shading, on both panels - shows what would actually be recorded.
        auto spec = getSpectrogramArea();
        g.setColour(juce::Colours::limegreen.withAlpha(0.13f));
        for (int i = 0; i < n;)
        {
            if (a.inBout[(size_t)i] == 0) { ++i; continue; }
            int j = i;
            while (j < n && a.inBout[(size_t)j] != 0) ++j;
            const float x0 = xFor(i), x1 = xFor(j - 1);
            g.fillRect(x0, (float)area.getY(), juce::jmax(1.0f, x1 - x0), (float)area.getHeight());
            g.fillRect(x0, (float)spec.getY(), juce::jmax(1.0f, x1 - x0), (float)spec.getHeight());
            i = j;
        }

        auto stroke = [&](const std::vector<float>& v, juce::Colour c, float thickness)
        {
            juce::Path p;
            for (int i = 0; i < n; ++i)
            {
                const float x = xFor(i), y = yFor(v[(size_t)i]);
                if (i == 0) p.startNewSubPath(x, y); else p.lineTo(x, y);
            }
            g.setColour(c);
            g.strokePath(p, juce::PathStrokeType(thickness));
        };

        stroke(a.frameDb, juce::Colour::fromRGB(77, 208, 225), 1.0f);            // energy
        stroke(a.noiseFloorDb, juce::Colours::grey.withAlpha(0.7f), 0.9f);       // tracked floor
        stroke(a.gateDb, juce::Colour::fromRGB(255, 183, 77), 1.6f);            // the gate

        // Syllable onsets, ticked on both panels so they can be matched against
        // the harmonic stacks above.
        g.setColour(juce::Colour::fromRGB(105, 240, 174).withAlpha(0.85f));
        for (int f : a.onsetFrames)
        {
            const float x = xFor(f);
            g.drawLine(x, (float)area.getY(), x, (float)area.getBottom(), 1.0f);
            g.drawLine(x, (float)spec.getBottom() - 8.0f, x, (float)spec.getBottom(), 1.4f);
        }

        g.setFont(10.0f);
        g.setColour(juce::Colour::fromRGB(255, 183, 77));
        g.drawText("gate = floor + " + juce::String(a.snrMarginDb, 0) + " dB",
                   area.getX() + 4, area.getY() + 2, 170, 12, juce::Justification::left);

        g.setColour(juce::Colour::fromRGB(105, 240, 174));
        g.drawText(juce::String(a.maxBoutSyllables) + " syll in longest bout  ("
                   + juce::String(a.totalSyllables) + " total)",
                   area.getRight() - 210, area.getY() + 2, 206, 12, juce::Justification::right);

        g.setColour(juce::Colours::grey);
        g.drawText(juce::String(hi, 0) + " dB", area.getX() + 4, area.getY() + 14, 60, 12,
                   juce::Justification::left);
        g.drawText(juce::String(lo, 0) + " dB", area.getX() + 4, area.getBottom() - 14, 60, 12,
                   juce::Justification::left);
    }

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
        // Sized to the spectrogram area, not the whole component, so the trace
        // panel below isn't stretched into.
        auto specArea = getSpectrogramArea();
        auto width = specArea.getWidth();
        auto height = specArea.getHeight();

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
    std::shared_ptr<const SongAnalysis> analysis;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(StaticSpectrogramView)
};
