/*
  ==============================================================================

    SongDetector.h
    Created: 9 Aug 2026
    Author:  Latho

    Syllable-onset song detector - the replacement for SoundDetector's
    threshold-crossing counter.

    The crossing counter conflated two questions into one number, and answered
    neither reliably:

        (a) is there song-band energy?      - a LEVEL question
        (b) is it rhythmic at song tempo?   - a TIMING question

    Counting crossings of a moving threshold answers (b) using the machinery of
    (a), so the measurement destroys the thing it measures: with the shipped
    50 ms envelope release a FIXED threshold produces literally zero crossings
    on perfectly rhythmic input, and the crossings actually observed in the
    field came mostly from the adaptive threshold sweeping up through a roughly
    flat envelope rather than from the envelope crossing a line.

    This detector separates the two:

        LEVEL GATE   absolute, per-box, adapts to the background noise floor.
                     Answers "is a bout happening". LATCHED for the duration of
                     a bout so the decision boundary never moves mid-song.

        ONSET FINDER relative and therefore level-INVARIANT: a syllable is a
                     RISE in dB above the trailing local minimum. A 15 dB rise
                     reads the same at -60 dBFS as at -20 dBFS, so a quiet
                     distant bird and a loud close one need no retuning, and it
                     does not matter where the gate happens to sit.

    Signal path, per frame (~2.9 ms of audio):

        raw -> band-pass -> mean square -> dB -> rise above trailing min
            -> onset (with refractory + minimum syllable duration)
            -> >= minSyllables onsets inside a 1 s window -> bout

    A bout ends when no onset has occurred for boutGapSeconds - not when the
    envelope goes quiet - so a whole bout, inter-motif gaps included, lands in
    one file instead of being chopped at every gap.

    Real-time safe: fixed-size storage, no allocation and no locks in
    processBuffer(). Per-frame work is O(kMaxOnsets), done once per ~2.9 ms
    rather than per sample, so this is cheaper than the detector it replaces.

    Parameter defaults were chosen by sweeping 1,620 real captures; only
    snrMarginDb and minSyllables measurably changed the outcome, so everything
    else below is a compile-time constant on purpose.

  ==============================================================================
*/

#pragma once
#include <JuceHeader.h>

class SongDetector
{
public:
    //==========================================================================
    // The only two parameters that measurably changed the outcome across a
    // 1,620-clip sweep. Everything else is a constant below.
    static constexpr float DEFAULT_SNR_MARGIN_DB = 12.0f;  // gate = noise floor + this
    static constexpr int   DEFAULT_MIN_SYLLABLES = 4;      // onsets needed inside the window
    static constexpr float DEFAULT_BOUT_GAP = 0.7f;        // s without an onset that ends a bout

    static constexpr float MIN_SNR_MARGIN_DB = 3.0f;
    static constexpr float MAX_SNR_MARGIN_DB = 30.0f;

    // Band-pass edges - matches the band drawn on the spectrogram.
    static constexpr float DEFAULT_LOW_CUT = 500.0f;
    static constexpr float DEFAULT_HIGH_CUT = 8000.0f;

    //==========================================================================
    // Fixed constants. Each was swept independently over the corpus and moved
    // the keep rate by at most a few points across its whole useful range, so
    // exposing them would be handing the user a knob that does nothing.
    static constexpr float kRiseDb = 6.0f;              // dB above trailing min = a syllable
    static constexpr float kWindowSeconds = 1.0f;       // rhythm is judged over this
    static constexpr float kTrailSeconds = 0.060f;      // trailing-minimum lookback
    static constexpr float kRefractorySeconds = 0.030f; // one syllable can't count twice

    // A syllable must SUSTAIN above the gate for this long. This is what
    // separates a real syllable from a beak click, and it is the one constant
    // here with a genuinely narrow valid band: measured against hand-checked
    // clips, anything in 21-25 ms classifies every probe correctly - below 21 ms
    // a burst of clicks reads as a run of syllables, above 25 ms the fastest
    // singers (46 ms inter-onset) start being rejected. 23 ms is the centre.
    static constexpr float kMinSyllableSeconds = 0.023f;
    static constexpr float kDutyLow = 0.10f;            // below: isolated impulses
    static constexpr float kDutyHigh = 0.95f;           // above: continuous noise (fan, water)

    // Noise floor = minimum over kNoiseSubBlocks x kNoiseSubBlockSeconds.
    // A minimum-tracker (rather than an average) cannot be dragged up by song,
    // which is what made the old adaptive threshold a feedback loop on its own
    // input. Song always leaves gaps; it would have to exceed the whole window
    // with no gap at all to move this.
    static constexpr float kNoiseSubBlockSeconds = 0.75f;
    static constexpr int   kNoiseSubBlocks = 8;         // -> 6 s of history

    // Target frame length. Everything downstream is expressed in frames, so the
    // detector behaves identically at any sample rate.
    //
    // 2.9 ms rather than something coarser because the minimum-syllable test
    // above needs the resolution: at ~5.8 ms frames, "23 ms syllable" and "10 ms
    // click" are 4 frames vs 2, and no threshold in between separates the
    // fastest real syllables from the longest clicks - the whole decision fell
    // inside one frame of quantisation. Halving the frame resolved it.
    static constexpr float kTargetFrameSeconds = 1.0f / 344.0f;  // ~2.91 ms

    //==========================================================================
    SongDetector() = default;
    ~SongDetector() = default;

    // Configuration (message thread; callers must serialise against the audio
    // thread the same way Track does for SoundDetector).
    void setSamplingRate(double sampleRate);
    void setSnrMarginDb(float db);
    void setMinSyllables(int syllables);
    void setBoutGap(float seconds);
    void setBandpass(float lowHz, float highHz);
    void setBandpassEnabled(bool enabled) { bandpassEnabled = enabled; }

    float getSnrMarginDb() const { return snrMarginDb; }
    int   getMinSyllables() const { return minSyllables; }
    float getBoutGap() const { return boutGapSeconds; }
    // Samples per analysis frame. Offline callers feed the detector one hop at a
    // time so the per-frame diagnostics below can be sampled at full resolution
    // instead of once per arbitrary block (see SongAnalysis).
    int   getHopSamples() const { return hopSamples; }

    //==========================================================================
    // Audio thread.
    bool processBuffer(const float* samples, int numSamples);

    // Edge: true once per bout, when the bout is first confirmed.
    bool consumeDetection();
    bool isDetected() const { return detected.load(std::memory_order_acquire); }

    // Level: true for the whole bout. This is what should drive "keep
    // recording" - it ends on onset silence, not envelope silence.
    bool isBoutActive() const { return boutActive; }

    //==========================================================================
    // How far back the confirmed bout actually started. The rhythm test needs
    // several syllables of evidence, so a bout is confirmed up to kWindowSeconds
    // AFTER its first syllable. Track uses this to back-date the capture so the
    // start of the bout isn't clipped off the front of the file.
    int getBoutStartDelaySamples() const { return boutStartDelaySamples; }

    // Worst-case value of the above - used to size the pre-roll ring so the
    // back-dating never has to reach for audio that has already been discarded.
    float getMaxDecisionLatencySeconds() const { return kWindowSeconds; }

    //==========================================================================
    // Diagnostics / display (audio thread writes, UI reads; approximate reads
    // are fine here - these only drive the spectrogram overlay and labels).
    float getNoiseFloorDb() const { return noiseFloorDb; }
    float getGateDb() const { return activeGateDb; }
    float getFrameDb() const { return currentFrameDb; }
    float getRiseDb() const { return currentRiseDb; }
    int   getOnsetsInWindow() const { return onsetsInWindow; }
    int   getSyllablesThisBout() const { return syllablesThisBout; }
    // Two whole-run totals that survive bouts ending, for offline analysis of a
    // recording (see the History tab). getSyllablesThisBout() cannot be used for
    // that - it resets to zero the moment a bout ends.
    //
    //   total    every onset committed since clear(), bout or not. The
    //            biological readout: how much the bird sang in this clip.
    //   maxBout  the largest single bout. THIS is the number Track's
    //            minBoutSyllables gate compares against, so it is the one to
    //            calibrate that control against - the two are not the same, and a
    //            clip of scattered onsets can have a high total but a low maxBout.
    int   getTotalSyllables() const { return totalSyllables; }
    int   getMaxBoutSyllables() const { return maxBoutSyllables; }
    float getDutyCycle() const { return currentDuty; }
    float getLastIoiMs() const { return lastIoiMs; }

    // Linear-amplitude equivalents, so SpectrogramComponent's existing
    // envelope/threshold overlay works unchanged against this detector.
    float getEnvelopeValue() const { return dbToLinear(currentFrameDb); }
    float getEffectiveThreshold() const { return dbToLinear(activeGateDb); }

    void clear();
    void reset() { clear(); }

private:
    static constexpr float kSilenceDb = -120.0f;

    // "no onset yet" sentinel. Deliberately NOT INT64_MIN: the refractory and
    // bout-gap tests both evaluate (frameIndex - lastOnsetFrame), which would
    // overflow - undefined behaviour - against INT64_MIN. This is far enough in
    // the past to never compare as recent (2^40 frames is over a century at
    // ~2.9 ms) while leaving the subtraction nowhere near the range limit.
    static constexpr int64_t kNoOnset = -(1LL << 40);
    static float dbToLinear(float db) noexcept
    {
        return db <= kSilenceDb ? 0.0f : std::pow(10.0f, db * 0.05f);
    }

    void recomputeFrameCounts();
    void processFrame(float meanSquare);
    void commitOnset(int64_t frame);
    void evaluateWindow();

    // Second-order (biquad) filter in transposed direct form II - real-time safe.
    struct Biquad
    {
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
        float z1 = 0.0f, z2 = 0.0f;

        inline float process(float x) noexcept
        {
            float y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }

        void reset() noexcept { z1 = 0.0f; z2 = 0.0f; }
    };

    void updateFilters();

    //==========================================================================
    // Fixed-size storage. Sized for the worst case at any supported sample rate
    // (the hop scales with the sample rate, so frame counts stay put).
    // The hop scales with the sample rate (see setSamplingRate), so these frame
    // counts are the same at 44.1 kHz and 192 kHz - they only depend on the
    // ~2.9 ms target frame.
    static constexpr int kMaxWindowFrames = 512;   // kWindowSeconds is ~344 frames
    static constexpr int kMaxTrailFrames = 64;     // kTrailSeconds is ~21 frames
    static constexpr int kMaxOnsets = 64;          // refractory caps a 1 s window at ~34,
                                                    // so an in-window onset can never be
                                                    // overwritten before it is counted

    double samplingRate = 0.0;
    int hopSamples = 0;
    float frameSeconds = kTargetFrameSeconds;

    // Parameters
    float snrMarginDb = DEFAULT_SNR_MARGIN_DB;
    int   minSyllables = DEFAULT_MIN_SYLLABLES;
    float boutGapSeconds = DEFAULT_BOUT_GAP;

    // Derived frame counts
    int windowFrames = 1;
    int trailFrames = 1;
    int refractoryFrames = 1;
    int minSyllableFrames = 1;
    int boutGapFrames = 1;
    int noiseSubBlockFrames = 1;

    // Band-pass
    bool bandpassEnabled = true;
    float lowCutHz = DEFAULT_LOW_CUT;
    float highCutHz = DEFAULT_HIGH_CUT;
    Biquad highPass, lowPass;

    // Frame accumulator
    double frameSumSquares = 0.0;
    int frameSampleCount = 0;
    int64_t frameIndex = 0;

    // Trailing-minimum ring
    float trailRing[kMaxTrailFrames] = {};
    int trailPos = 0;
    int trailFilled = 0;

    // Noise floor (minimum tracker)
    float subBlockMins[kNoiseSubBlocks] = {};
    int subBlockPos = 0;
    int subBlockFilled = 0;
    float subBlockMin = 0.0f;
    int framesInSubBlock = 0;
    float noiseFloorDb = kSilenceDb;
    bool noiseFloorSeeded = false;

    // Above-gate ring, for the duty cycle over the window
    uint8_t aboveRing[kMaxWindowFrames] = {};
    int abovePos = 0;
    int aboveFilled = 0;
    int aboveCount = 0;

    // Onset ring (absolute frame indices)
    int64_t onsetRing[kMaxOnsets] = {};
    int onsetPos = 0;
    int onsetCount = 0;
    int64_t lastOnsetFrame = kNoOnset;

    // Pending onset: an onset is only committed once it has SUSTAINED above the
    // gate for kMinSyllableSeconds. A streaming detector can't look forward, so
    // the candidate is held and confirmed retroactively - which is also why a
    // burst of beak clicks no longer registers as a run of syllables.
    bool onsetPending = false;
    int64_t pendingFrame = 0;
    int pendingAboveFrames = 0;
    bool riseArmed = true;

    // Bout state
    bool boutActive = false;
    float latchedGateDb = 0.0f;
    float activeGateDb = 0.0f;
    int64_t boutStartFrame = 0;
    int boutStartDelaySamples = 0;
    int syllablesThisBout = 0;
    int totalSyllables = 0;
    int maxBoutSyllables = 0;

    // Diagnostics
    float currentFrameDb = kSilenceDb;
    float currentRiseDb = 0.0f;
    int   onsetsInWindow = 0;
    float currentDuty = 0.0f;
    float lastIoiMs = 0.0f;

    std::atomic<bool> detected{ false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SongDetector)
};
