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
        // Hop scales with the sample rate so a frame is always ~2.9 ms and every
        // frame count downstream (and therefore every fixed-size buffer here)
        // stays the same regardless of device rate.
        hopSamples = juce::jlimit(16, 8192, (int)std::lround(samplingRate * kTargetFrameSeconds));
        frameSeconds = (float)(hopSamples / samplingRate);
    }

    recomputeFrameCounts();
    updateFilters();
    clear();
}

void SongDetector::setSnrMarginDb(float db)
{
    snrMarginDb = juce::jlimit(MIN_SNR_MARGIN_DB, MAX_SNR_MARGIN_DB, db);
}

void SongDetector::setMinSyllables(int syllables)
{
    // Upper bound keeps the window's onset ring from being the binding
    // constraint rather than the parameter itself.
    minSyllables = juce::jlimit(2, kMaxOnsets / 2, syllables);
}

void SongDetector::setBoutGap(float seconds)
{
    boutGapSeconds = juce::jlimit(0.1f, 5.0f, seconds);
    recomputeFrameCounts();
}

void SongDetector::setBandpass(float lowHz, float highHz)
{
    lowCutHz = lowHz;
    highCutHz = highHz;
    updateFilters();
}

void SongDetector::recomputeFrameCounts()
{
    if (frameSeconds <= 0.0f)
        return;

    auto toFrames = [this](float seconds, int lo, int hi)
    {
        return juce::jlimit(lo, hi, (int)std::lround(seconds / frameSeconds));
    };

    windowFrames        = toFrames(kWindowSeconds,        1, kMaxWindowFrames);
    trailFrames         = toFrames(kTrailSeconds,         1, kMaxTrailFrames);
    refractoryFrames    = toFrames(kRefractorySeconds,    1, kMaxWindowFrames);
    minSyllableFrames   = toFrames(kMinSyllableSeconds,   1, kMaxWindowFrames);
    boutGapFrames       = toFrames(boutGapSeconds,        1, 1 << 20);
    noiseSubBlockFrames = toFrames(kNoiseSubBlockSeconds, 1, 1 << 20);
}

void SongDetector::updateFilters()
{
    if (samplingRate <= 0.0)
        return;

    const float fs = (float)samplingRate;
    const float Q = 0.70710678f; // Butterworth
    const float nyquist = fs * 0.5f;

    float lo = juce::jlimit(20.0f, nyquist * 0.99f, lowCutHz);
    float hi = juce::jlimit(lo + 1.0f, nyquist * 0.99f, highCutHz);

    // High-pass (RBJ cookbook)
    {
        float w0 = juce::MathConstants<float>::twoPi * lo / fs;
        float cosw0 = std::cos(w0), sinw0 = std::sin(w0);
        float alpha = sinw0 / (2.0f * Q);
        float a0 = 1.0f + alpha;

        highPass.b0 = ((1.0f + cosw0) * 0.5f) / a0;
        highPass.b1 = (-(1.0f + cosw0)) / a0;
        highPass.b2 = ((1.0f + cosw0) * 0.5f) / a0;
        highPass.a1 = (-2.0f * cosw0) / a0;
        highPass.a2 = (1.0f - alpha) / a0;
    }

    // Low-pass (RBJ cookbook)
    {
        float w0 = juce::MathConstants<float>::twoPi * hi / fs;
        float cosw0 = std::cos(w0), sinw0 = std::sin(w0);
        float alpha = sinw0 / (2.0f * Q);
        float a0 = 1.0f + alpha;

        lowPass.b0 = ((1.0f - cosw0) * 0.5f) / a0;
        lowPass.b1 = (1.0f - cosw0) / a0;
        lowPass.b2 = ((1.0f - cosw0) * 0.5f) / a0;
        lowPass.a1 = (-2.0f * cosw0) / a0;
        lowPass.a2 = (1.0f - alpha) / a0;
    }

    highPass.reset();
    lowPass.reset();
}

//==============================================================================
bool SongDetector::processBuffer(const float* samples, int numSamples)
{
    if (hopSamples <= 0 || samples == nullptr)
        return false;

    bool firedThisBuffer = false;
    const bool wasActive = boutActive;

    for (int i = 0; i < numSamples; ++i)
    {
        float s = samples[i];

        if (bandpassEnabled)
        {
            s = highPass.process(s);
            s = lowPass.process(s);
        }

        frameSumSquares += (double)s * (double)s;

        if (++frameSampleCount >= hopSamples)
        {
            const float meanSquare = (float)(frameSumSquares / (double)frameSampleCount);
            frameSumSquares = 0.0;
            frameSampleCount = 0;

            const bool wasActiveBefore = boutActive;
            processFrame(meanSquare);

            if (!wasActiveBefore && boutActive)
                firedThisBuffer = true;
        }
    }

    if (firedThisBuffer)
        detected.store(true, std::memory_order_release);

    return boutActive && !wasActive;
}

void SongDetector::processFrame(float meanSquare)
{
    // 10*log10(meanSquare) == 20*log10(rms); the epsilon floors digital silence
    // rather than producing -inf.
    const float db = 10.0f * std::log10(meanSquare + 1.0e-12f);
    currentFrameDb = db;

    // ---- trailing minimum over the last trailFrames -------------------------
    trailRing[trailPos] = db;
    trailPos = (trailPos + 1) % trailFrames;
    if (trailFilled < trailFrames)
        ++trailFilled;

    float trailMin = db;
    for (int i = 0; i < trailFilled; ++i)
        trailMin = juce::jmin(trailMin, trailRing[i]);

    const float rise = db - trailMin;
    currentRiseDb = rise;

    // ---- noise floor: minimum over kNoiseSubBlocks sub-blocks ---------------
    // Frozen while a bout is running. A minimum tracker can't be dragged up by
    // song that leaves gaps, but a bout longer than the whole 6 s history could
    // still fill every sub-block, so the freeze closes that door outright. This
    // is the structural fix for the old detector's feedback loop.
    if (!boutActive)
    {
        if (framesInSubBlock == 0)
            subBlockMin = db;
        else
            subBlockMin = juce::jmin(subBlockMin, db);

        if (++framesInSubBlock >= noiseSubBlockFrames)
        {
            subBlockMins[subBlockPos] = subBlockMin;
            subBlockPos = (subBlockPos + 1) % kNoiseSubBlocks;
            if (subBlockFilled < kNoiseSubBlocks)
                ++subBlockFilled;

            framesInSubBlock = 0;

            float m = subBlockMins[0];
            for (int i = 1; i < subBlockFilled; ++i)
                m = juce::jmin(m, subBlockMins[i]);
            noiseFloorDb = m;
            noiseFloorSeeded = true;
        }
        else if (!noiseFloorSeeded)
        {
            // Before the first sub-block completes, track the running minimum so
            // the detector is usable within the first ~0.75 s instead of sitting
            // at -120 dB (which would gate everything through).
            noiseFloorDb = subBlockMin;
        }
    }

    // ---- gate ---------------------------------------------------------------
    // Latched for the duration of a bout: the decision boundary must not move
    // while the thing being measured is happening.
    const float freeGateDb = noiseFloorDb + snrMarginDb;
    activeGateDb = boutActive ? latchedGateDb : freeGateDb;

    const bool above = db > activeGateDb;

    // ---- duty cycle over the window ----------------------------------------
    if (aboveFilled == windowFrames)
        aboveCount -= aboveRing[abovePos];
    else
        ++aboveFilled;

    aboveRing[abovePos] = above ? 1 : 0;
    aboveCount += above ? 1 : 0;
    abovePos = (abovePos + 1) % windowFrames;
    currentDuty = aboveFilled > 0 ? (float)aboveCount / (float)aboveFilled : 0.0f;

    // ---- onset detection ----------------------------------------------------
    // A syllable is a RISE, not a level. Committed only after it has sustained
    // above the gate for kMinSyllableSeconds, which is what separates a syllable
    // (30-150 ms) from a beak click (<10 ms).
    if (onsetPending)
    {
        if (above)
        {
            if (++pendingAboveFrames >= minSyllableFrames)
            {
                commitOnset(pendingFrame);
                onsetPending = false;
            }
        }
        else
        {
            onsetPending = false;   // didn't sustain - not a syllable
        }
    }
    else if (riseArmed && above && rise >= kRiseDb
             && (frameIndex - lastOnsetFrame) >= refractoryFrames)
    {
        onsetPending = true;
        pendingFrame = frameIndex;
        pendingAboveFrames = 1;
        riseArmed = false;
    }

    // Hysteresis on the rise itself, so one slow attack doesn't re-arm and
    // register repeatedly on its way up.
    if (rise < kRiseDb * 0.5f)
        riseArmed = true;

    evaluateWindow();

    ++frameIndex;
}

void SongDetector::commitOnset(int64_t frame)
{
    if (lastOnsetFrame != kNoOnset)
        lastIoiMs = (float)(frame - lastOnsetFrame) * frameSeconds * 1000.0f;

    onsetRing[onsetPos] = frame;
    onsetPos = (onsetPos + 1) % kMaxOnsets;
    if (onsetCount < kMaxOnsets)
        ++onsetCount;

    lastOnsetFrame = frame;
    ++totalSyllables;

    if (boutActive)
    {
        ++syllablesThisBout;
        maxBoutSyllables = juce::jmax(maxBoutSyllables, syllablesThisBout);
    }
}

void SongDetector::evaluateWindow()
{
    // Count onsets inside the trailing window, and find the oldest of them -
    // that is where the bout actually began, which is what the capture gets
    // back-dated to.
    const int64_t windowStart = frameIndex - windowFrames + 1;
    int inWindow = 0;
    int64_t oldest = frameIndex;

    for (int i = 0; i < onsetCount; ++i)
    {
        const int64_t f = onsetRing[i];
        if (f >= windowStart && f <= frameIndex)
        {
            ++inWindow;
            oldest = juce::jmin(oldest, f);
        }
    }

    onsetsInWindow = inWindow;

    if (!boutActive)
    {
        const bool enoughSyllables = inWindow >= minSyllables;
        const bool plausibleDuty = currentDuty >= kDutyLow && currentDuty <= kDutyHigh;

        if (enoughSyllables && plausibleDuty)
        {
            boutActive = true;
            latchedGateDb = activeGateDb;
            boutStartFrame = oldest;
            // The onsets that qualified the window count toward this bout, so the
            // high-water mark has to take them into account too - a short bout
            // that never commits another onset still reached this many.
            syllablesThisBout = inWindow;
            maxBoutSyllables = juce::jmax(maxBoutSyllables, syllablesThisBout);

            // How far back the bout began. Track uses this to reach further into
            // the pre-roll ring so the first syllables aren't clipped off.
            const int64_t delayFrames = frameIndex - oldest;
            boutStartDelaySamples = (int)juce::jlimit<int64_t>(
                0, (int64_t)kMaxWindowFrames * hopSamples, delayFrames * hopSamples);
        }
    }
    else
    {
        // A bout ends on ONSET silence, not envelope silence, so the natural
        // gaps between motifs don't chop one bout into several files.
        if (frameIndex - lastOnsetFrame > boutGapFrames)
        {
            boutActive = false;
            syllablesThisBout = 0;
        }
    }
}

//==============================================================================
bool SongDetector::consumeDetection()
{
    return detected.exchange(false, std::memory_order_acq_rel);
}

void SongDetector::clear()
{
    frameSumSquares = 0.0;
    frameSampleCount = 0;
    frameIndex = 0;

    std::fill(std::begin(trailRing), std::end(trailRing), 0.0f);
    trailPos = 0;
    trailFilled = 0;

    std::fill(std::begin(subBlockMins), std::end(subBlockMins), 0.0f);
    subBlockPos = 0;
    subBlockFilled = 0;
    subBlockMin = 0.0f;
    framesInSubBlock = 0;
    noiseFloorDb = kSilenceDb;
    noiseFloorSeeded = false;

    std::fill(std::begin(aboveRing), std::end(aboveRing), (uint8_t)0);
    abovePos = 0;
    aboveFilled = 0;
    aboveCount = 0;

    std::fill(std::begin(onsetRing), std::end(onsetRing), (int64_t)0);
    onsetPos = 0;
    onsetCount = 0;
    lastOnsetFrame = kNoOnset;

    onsetPending = false;
    pendingFrame = 0;
    pendingAboveFrames = 0;
    riseArmed = true;

    boutActive = false;
    latchedGateDb = 0.0f;
    activeGateDb = 0.0f;
    boutStartFrame = 0;
    boutStartDelaySamples = 0;
    syllablesThisBout = 0;
    totalSyllables = 0;
    maxBoutSyllables = 0;

    currentFrameDb = kSilenceDb;
    currentRiseDb = 0.0f;
    onsetsInWindow = 0;
    currentDuty = 0.0f;
    lastIoiMs = 0.0f;

    detected.store(false, std::memory_order_release);

    highPass.reset();
    lowPass.reset();
}
