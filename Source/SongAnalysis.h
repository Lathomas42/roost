/*
  ==============================================================================

    SongAnalysis.h
    Created: 10 Aug 2026
    Author:  Latho

    Offline replay of SongDetector over a recorded file, capturing the per-frame
    signals the live detector works from: band energy, the noise floor it tracked,
    the gate that floor implies, where it committed syllable onsets, and where it
    considered a bout to be running.

    Deliberately drives the REAL detector rather than reimplementing its maths.
    The file is fed in hop-sized blocks so the diagnostics can be sampled once per
    frame, which is the finest granularity the detector has. Anything shown to the
    user from this is therefore exactly what the detector saw - a reimplementation
    would be free to drift from it, and this analysis is what the minBoutSyllables
    control gets calibrated against.

  ==============================================================================
*/

#pragma once
#include <JuceHeader.h>
#include <vector>
#include "SongDetector.h"

struct SongAnalysis
{
    std::vector<float> frameDb;      // band energy per frame
    std::vector<float> gateDb;       // noise floor + SNR margin, as it evolved
    std::vector<float> noiseFloorDb; // the tracked floor itself
    std::vector<juce::uint8> inBout; // 1 while the detector considered a bout live
    std::vector<int> onsetFrames;    // frames where a syllable was committed

    double frameSeconds = 0.0;
    double durationSeconds = 0.0;
    float snrMarginDb = SongDetector::DEFAULT_SNR_MARGIN_DB;

    int maxBoutSyllables = 0;   // what Track's minBoutSyllables gate compares against
    int totalSyllables = 0;     // every onset in the clip, bout or not

    bool isValid() const { return !frameDb.empty(); }

    // Safe to call from a background thread - touches nothing shared.
    static SongAnalysis fromFile(const juce::File& file, float snrMarginDb)
    {
        SongAnalysis a;
        a.snrMarginDb = snrMarginDb;

        juce::AudioFormatManager formatManager;
        formatManager.registerBasicFormats();

        std::unique_ptr<juce::AudioFormatReader> reader(formatManager.createReaderFor(file));
        if (reader == nullptr || reader->sampleRate <= 0.0 || reader->lengthInSamples <= 0)
            return a;

        SongDetector detector;
        detector.setSamplingRate(reader->sampleRate);
        detector.setSnrMarginDb(snrMarginDb);

        const int hop = detector.getHopSamples();
        if (hop <= 0)
            return a;

        // Same safety cap as the spectrogram render - review clips are seconds
        // long; this only guards against something unexpectedly huge.
        const juce::int64 total = juce::jmin(reader->lengthInSamples,
                                              (juce::int64)(reader->sampleRate * 60.0 * 5));

        a.frameSeconds = hop / reader->sampleRate;
        a.durationSeconds = reader->lengthInSamples / reader->sampleRate;

        const int numFrames = (int)(total / hop);
        a.frameDb.reserve((size_t)numFrames);
        a.gateDb.reserve((size_t)numFrames);
        a.noiseFloorDb.reserve((size_t)numFrames);
        a.inBout.reserve((size_t)numFrames);

        juce::AudioBuffer<float> block(1, hop);
        int lastTotal = 0;

        for (juce::int64 pos = 0; pos + hop <= total; pos += hop)
        {
            reader->read(&block, 0, hop, pos, true, false);

            // One hop per call, so each of these reads back a single frame's
            // state rather than whatever the last frame of a larger block was.
            detector.processBuffer(block.getReadPointer(0), hop);

            a.frameDb.push_back(detector.getFrameDb());
            a.gateDb.push_back(detector.getGateDb());
            a.noiseFloorDb.push_back(detector.getNoiseFloorDb());
            a.inBout.push_back(detector.isBoutActive() ? 1 : 0);

            const int now = detector.getTotalSyllables();
            if (now > lastTotal)
            {
                a.onsetFrames.push_back((int)a.frameDb.size() - 1);
                lastTotal = now;
            }
        }

        a.maxBoutSyllables = detector.getMaxBoutSyllables();
        a.totalSyllables = detector.getTotalSyllables();
        return a;
    }
};
