/*
  ==============================================================================

    SongAnalysis.h
    Created: 10 Aug 2026
    Author:  Latho

    Offline replay of SongDetector over a recorded file, capturing the per-column
    signals the live detector works from: the bird/non-bird ratio, whether each
    column was song-like, the song fraction it built from them, and where it
    considered song to be on - plus the verdict Track would reach on a capture
    holding this much song.

    Deliberately drives the REAL detector rather than reimplementing its maths.
    The file is fed in hop-sized blocks so the diagnostics can be sampled once per
    spectrogram column, the finest granularity the detector has. Anything shown
    to the user from this is therefore exactly what the detector saw - a
    reimplementation would be free to drift from it.

  ==============================================================================
*/

#pragma once
#include <JuceHeader.h>
#include <vector>
#include "SongDetector.h"
#include "DetectorDefaultsPanel.h"

struct SongAnalysis
{
    std::vector<float> fraction;        // share of the window song-like, per column
    std::vector<float> ratio;           // bird / non-bird mean power per bin
    std::vector<juce::uint8> songLike;  // 1 where the column passed both tests
    std::vector<juce::uint8> inSong;    // 1 while the detector called song

    double frameSeconds = 0.0;
    double durationSeconds = 0.0;
    DetectorDefaultsPanel::Values settings;   // what it was analysed with
    float songFraction = SongDetector::SONG_MODE_FRACTION;

    double songSeconds = 0.0;   // what Track compares against min song

    bool isValid() const { return !fraction.empty(); }
    bool wouldKeep() const { return songSeconds >= settings.minSongSeconds; }

    // A short string identifying the settings that change the result, for
    // caching analyses per box configuration.
    static juce::String keyFor(const DetectorDefaultsPanel::Values& s)
    {
        return juce::String((int)s.captureMode) + "/" + juce::String(s.ratioThreshold, 2) + "/"
               + juce::String(s.snrMargin, 1) + "/" + juce::String(s.minSongSeconds, 2);
    }

    // Safe to call from a background thread - touches nothing shared.
    static SongAnalysis fromFile(const juce::File& file, const DetectorDefaultsPanel::Values& settings)
    {
        SongAnalysis a;
        a.settings = settings;
        a.songFraction = SongDetector::songFractionFor(settings.captureMode);

        juce::AudioFormatManager formatManager;
        formatManager.registerBasicFormats();

        std::unique_ptr<juce::AudioFormatReader> reader(formatManager.createReaderFor(file));
        if (reader == nullptr || reader->sampleRate <= 0.0 || reader->lengthInSamples <= 0)
            return a;

        SongDetector detector;
        detector.setSamplingRate(reader->sampleRate);
        detector.setCaptureMode(settings.captureMode);
        detector.setRatioThreshold(settings.ratioThreshold);
        detector.setSnrMarginDb(settings.snrMargin);

        const int hop = detector.getHopSamples();
        if (hop <= 0)
            return a;

        // Same safety cap as the spectrogram render - review clips are seconds
        // long; this only guards against something unexpectedly huge.
        const juce::int64 total = juce::jmin(reader->lengthInSamples,
                                              (juce::int64)(reader->sampleRate * 60.0 * 5));

        a.frameSeconds = hop / reader->sampleRate;
        a.durationSeconds = reader->lengthInSamples / reader->sampleRate;

        const size_t numFrames = (size_t)(total / hop);
        a.fraction.reserve(numFrames);
        a.ratio.reserve(numFrames);
        a.songLike.reserve(numFrames);
        a.inSong.reserve(numFrames);

        juce::AudioBuffer<float> block(1, hop);

        for (juce::int64 pos = 0; pos + hop <= total; pos += hop)
        {
            reader->read(&block, 0, hop, pos, true, false);

            // One hop per call, so each of these reads back a single column's
            // state rather than whatever the last column of a larger block was.
            detector.processBuffer(block.getReadPointer(0), hop);

            a.fraction.push_back(detector.getFraction());
            a.ratio.push_back(detector.getRatio());
            a.songLike.push_back(detector.isColumnSongLike() ? 1 : 0);
            a.inSong.push_back(detector.isSongActive() ? 1 : 0);
        }

        a.songSeconds = detector.getSongSeconds();
        return a;
    }
};
