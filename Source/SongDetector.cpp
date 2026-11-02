/*
  ==============================================================================

    SongDetector.cpp
    Created: 9 Aug 2026
    Author:  Latho

  ==============================================================================
*/

#include "SongDetector.h"

void SongDetector::setSamplingRate(double sampleRate)
{
    samplingRate = sampleRate;

    if (samplingRate > 0.0)
    {
        // Largest power of two inside kAnalysisSeconds: 2048 at 44.1/48 kHz (the
        // FeedbackPlease window at 40 kHz), 4096 at 96 kHz.
        int order = kMinFftOrder;
        while (order < kMaxFftOrder && (double)(1 << (order + 1)) <= samplingRate * kAnalysisSeconds)
            ++order;

        windowLength = 1 << order;
        fft = std::make_unique<juce::dsp::FFT>(order);
        fftData.assign((size_t)(2 * windowLength), 0.0f);
        ring.assign((size_t)(2 * windowLength), 0.0f);

        window.resize((size_t)windowLength);
        double s1 = 0.0, s2 = 0.0;
        for (int i = 0; i < windowLength; ++i)
        {
            const double w = 0.5 - 0.5 * std::cos(juce::MathConstants<double>::twoPi * i / windowLength);
            window[(size_t)i] = (float)w;
            s1 += w;
            s2 += w * w;
        }
        windowSum = s1;
        enbw = windowLength * s2 / (s1 * s1);

        hopSamples = juce::jlimit(1, windowLength, (int)std::lround(samplingRate * kHopSeconds));
        const double hopSeconds = hopSamples / samplingRate;
        songWindowColumns = juce::jlimit(1, kMaxSongColumns, (int)std::lround(kSongWindowSeconds / hopSeconds));
        noiseSubBlockColumns = juce::jmax(1, (int)std::lround(kNoiseSubBlockSeconds / hopSeconds));
    }

    updateBins();
    clear();
}

void SongDetector::setRatioThreshold(float ratio)
{
    ratioThreshold = juce::jlimit(MIN_RATIO_THRESHOLD, MAX_RATIO_THRESHOLD, ratio);
}

void SongDetector::setSongFraction(float fraction)
{
    songFraction = juce::jlimit(0.01f, 0.99f, fraction);
}

void SongDetector::setSnrMarginDb(float db)
{
    snrMarginDb = juce::jlimit(MIN_SNR_MARGIN_DB, MAX_SNR_MARGIN_DB, db);
}

void SongDetector::setBands(float birdLow, float birdHigh, float nonBirdCutoff)
{
    birdLowHz = juce::jmin(birdLow, birdHigh);
    birdHighHz = juce::jmax(birdLow, birdHigh);
    nonBirdCutoffHz = nonBirdCutoff;
    updateBins();
}

void SongDetector::updateBins()
{
    if (samplingRate <= 0.0 || windowLength <= 0)
        return;

    const double df = samplingRate / windowLength;
    const int nyquist = windowLength / 2;

    // The non-bird band starts at bin 1: bin 0 is DC plus window leakage of any
    // slow drift, which says nothing about what is making the sound.
    lowBin1  = juce::jlimit(1, nyquist, (int)std::floor(nonBirdCutoffHz / df));
    birdBin0 = juce::jlimit(1, nyquist, (int)std::ceil(birdLowHz / df));
    birdBin1 = juce::jlimit(birdBin0, nyquist, (int)std::floor(birdHighHz / df));
}

//==============================================================================
bool SongDetector::processBuffer(const float* samples, int numSamples)
{
    if (windowLength <= 0 || fft == nullptr || samples == nullptr)
        return false;

    const bool wasActive = songActive;
    bool startedThisBuffer = false;

    for (int i = 0; i < numSamples; ++i)
    {
        const float s = std::isfinite(samples[i]) ? samples[i] : 0.0f;
        ring[(size_t)ringHead] = s;
        ring[(size_t)(ringHead + windowLength)] = s;
        if (++ringHead == windowLength)
            ringHead = 0;
        if (ringFilled < windowLength)
            ++ringFilled;

        if (++sinceHop >= hopSamples)
        {
            sinceHop = 0;
            if (ringFilled == windowLength)
            {
                const bool before = songActive;
                computeColumn();
                if (!before && songActive)
                    startedThisBuffer = true;
            }
        }
    }

    if (startedThisBuffer)
        detected.store(true, std::memory_order_release);

    return songActive && !wasActive;
}

void SongDetector::computeColumn()
{
    // Oldest sample first: the valid window ends just before ringHead.
    const float* w = &ring[(size_t)ringHead];

    double mean = 0.0;
    for (int i = 0; i < windowLength; ++i)
        mean += w[i];
    mean /= windowLength;

    for (int i = 0; i < windowLength; ++i)
        fftData[(size_t)i] = (float)((w[i] - mean) * window[(size_t)i]);
    std::fill(fftData.begin() + windowLength, fftData.end(), 0.0f);

    fft->performFrequencyOnlyForwardTransform(fftData.data(), true);

    // Single-sided power per bin, Vrms^2 for a sine centred on the bin (the same
    // scaling as FeedbackPlease, so band RMS = sqrt(sum / ENBW)).
    const double norm = 2.0 / (windowSum * windowSum);
    double low = 0.0, bird = 0.0;
    for (int k = 1; k <= lowBin1; ++k)
        low += (double)fftData[(size_t)k] * fftData[(size_t)k];
    for (int k = birdBin0; k <= birdBin1; ++k)
        bird += (double)fftData[(size_t)k] * fftData[(size_t)k];
    low *= norm;
    bird *= norm;

    const double lowMean = low / lowBin1;
    const double birdMean = bird / (birdBin1 - birdBin0 + 1);
    currentRatio = (float)(birdMean / juce::jmax(lowMean, 1.0e-30));

    const float birdDb = (float)(10.0 * std::log10(bird / enbw + 1.0e-12));
    currentBirdDb = birdDb;

    // ---- noise floor: minimum over kNoiseSubBlocks sub-blocks ---------------
    // Frozen while song is on, so a long bout can't fill every sub-block and
    // raise the gate over itself.
    if (!songActive)
    {
        subBlockMin = columnsInSubBlock == 0 ? birdDb : juce::jmin(subBlockMin, birdDb);

        if (++columnsInSubBlock >= noiseSubBlockColumns)
        {
            subBlockMins[subBlockPos] = subBlockMin;
            subBlockPos = (subBlockPos + 1) % kNoiseSubBlocks;
            if (subBlockFilled < kNoiseSubBlocks)
                ++subBlockFilled;
            columnsInSubBlock = 0;

            float m = subBlockMins[0];
            for (int i = 1; i < subBlockFilled; ++i)
                m = juce::jmin(m, subBlockMins[i]);
            noiseFloorDb = m;
            noiseFloorSeeded = true;
        }
        else if (!noiseFloorSeeded)
        {
            // Usable within the first sub-block instead of gating nothing.
            noiseFloorDb = subBlockMin;
        }
    }

    activeGateDb = noiseFloorDb + snrMarginDb;
    columnSongLike = currentRatio > ratioThreshold && birdDb > activeGateDb;

    // ---- box kernel, evaluated at the newest column -------------------------
    songLikeCount -= songLikeRing[songLikePos];
    songLikeRing[songLikePos] = columnSongLike ? 1 : 0;
    songLikeCount += songLikeRing[songLikePos];
    songLikePos = (songLikePos + 1) % songWindowColumns;
    currentFraction = (float)songLikeCount / (float)songWindowColumns;

    const bool wasActive = songActive;
    songActive = currentFraction > songFraction;

    if (songActive)
        ++songColumns;

    if (songActive && !wasActive)
    {
        // Oldest song-like column still in the window. songLikePos is now the
        // oldest slot; age counts back from the newest column (age 0).
        int age = 0;
        for (int i = 0; i < songWindowColumns; ++i)
        {
            if (songLikeRing[(songLikePos + i) % songWindowColumns] != 0)
            {
                age = songWindowColumns - 1 - i;
                break;
            }
        }
        songStartDelaySamples = age * hopSamples + windowLength;
    }
}

//==============================================================================
bool SongDetector::consumeDetection()
{
    return detected.exchange(false, std::memory_order_acq_rel);
}

void SongDetector::clear()
{
    std::fill(ring.begin(), ring.end(), 0.0f);
    ringHead = 0;
    ringFilled = 0;
    sinceHop = 0;

    std::fill(std::begin(subBlockMins), std::end(subBlockMins), 0.0f);
    subBlockPos = 0;
    subBlockFilled = 0;
    subBlockMin = 0.0f;
    columnsInSubBlock = 0;
    noiseFloorDb = kSilenceDb;
    noiseFloorSeeded = false;

    std::fill(std::begin(songLikeRing), std::end(songLikeRing), (uint8_t)0);
    songLikePos = 0;
    songLikeCount = 0;

    songActive = false;
    songStartDelaySamples = 0;
    songColumns = 0;

    currentRatio = 0.0f;
    currentBirdDb = kSilenceDb;
    activeGateDb = 0.0f;
    columnSongLike = false;
    currentFraction = 0.0f;

    detected.store(false, std::memory_order_release);
}
