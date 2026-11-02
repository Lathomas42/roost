/*
  ==============================================================================

    SongDetector.h
    Created: 9 Aug 2026
    Author:  Latho

    Spectral-shape song detector, ported from FeedbackPlease's SongDetector
    (itself a streaming port of the LabVIEW DetectBirdSong.vi).

    The syllable-onset detector this replaces judged song on LEVEL alone (band
    energy against the noise floor, then onset rhythm), and cage noise - hops,
    wing flaps, beak wipes - has plenty of level and plenty of onsets. What it
    does not have is the SHAPE of song: those sounds put most of their energy
    below 1 kHz, song puts it above 2 kHz. So every hop, a spectrogram column
    is computed from the last ~46 ms and asks:

        ratio  = mean power per bin in the bird band   [birdLow, birdHigh]
               / mean power per bin in the non-bird band [0, nonBirdCutoff]
        level  = bird-band level in dB, against the box's own noise floor

        songLike = ratio > ratioThreshold  AND  level > floor + snrMargin

    The level test is the one addition to the FeedbackPlease detector. FP runs
    behind an NI card in a noisy rig where the low band is never empty; a quiet
    sound box with an audio interface is close to white hiss, which has a ratio
    of ~1 and would read as song-like all night. The floor is a minimum tracker,
    frozen during song, so song cannot drag the gate up after itself.

    Song is then a matter of persistence, not of any one column:

        fraction = share of the last 0.5 s of columns that were songLike
        song     = fraction > songFraction

    That one threshold is what separates the two capture modes (see
    CaptureMode). A call is a ~100 ms harmonic stack - spectrally it IS song -
    so it fills 20-30% of the window and passes at 0.2; song keeps the window
    more than half full for seconds at a time, which a run of calls almost never
    does. Track's post-roll keeps a bout with inter-motif gaps in one file.

    Defaults were set against Roost's own captures (E:\Audio\Roost, Oct 2026):
    a hand-labelled sample of 96 files (52 cage noise, 41 calls, 3 song) plus
    song and call episodes cut from 2 h of continuous Turq47 recording. With
    them, Song mode kept every song bout and no cage noise or calls; Song+calls
    kept every call not clipped by the start of its file, and 1 of 56 noise
    files. The old onset detector, on the same 98-minute recording, opened 391
    bouts where this opens 14 (2 song, 12 calls).

    FeedbackPlease's 0-1 kHz non-bird band and 3-10 kHz bird band are moved
    down here: zebra finch song has fundamentals around 500-700 Hz and noisy
    broadband syllables, and with the FP bands song read as LESS bird-like than
    calls. Cage thumps sit below 500 Hz.

    Real-time safe: all buffers (including the FFT) are allocated in
    setSamplingRate(); processBuffer() does not allocate or lock.

  ==============================================================================
*/

#pragma once
#include <JuceHeader.h>

// What a box records. Values double as ComboBox item ids and are persisted.
enum class CaptureMode : int
{
    Song = 1,           // singing only - calls and cage noise are rejected
    SongAndCalls = 2    // any vocalisation - only cage noise is rejected
};

class SongDetector
{
public:
    //==========================================================================
    // User-facing parameters.
    static constexpr float DEFAULT_RATIO_THRESHOLD = 1.0f;  // bird / non-bird mean power per bin
    static constexpr float DEFAULT_SNR_MARGIN_DB = 10.0f;   // bird-band level over the noise floor

    static constexpr float MIN_RATIO_THRESHOLD = 0.1f;
    static constexpr float MAX_RATIO_THRESHOLD = 20.0f;
    static constexpr float MIN_SNR_MARGIN_DB = 0.0f;
    static constexpr float MAX_SNR_MARGIN_DB = 30.0f;

    // Per-mode presets: the song fraction, and the seconds of detected song a
    // capture needs before Track keeps it (one call is ~0.4 s detected; a song
    // bout is 1.5 s and up).
    static constexpr float SONG_MODE_FRACTION = 0.5f;
    static constexpr float CALL_MODE_FRACTION = 0.2f;
    static constexpr float SONG_MODE_MIN_SONG_SECONDS = 1.0f;
    static constexpr float CALL_MODE_MIN_SONG_SECONDS = 0.25f;

    static float songFractionFor(CaptureMode m) { return m == CaptureMode::Song ? SONG_MODE_FRACTION : CALL_MODE_FRACTION; }
    static float defaultMinSongSecondsFor(CaptureMode m) { return m == CaptureMode::Song ? SONG_MODE_MIN_SONG_SECONDS : CALL_MODE_MIN_SONG_SECONDS; }

    // Bands (Hz). Bird band covers zebra finch harmonic stacks; the non-bird band
    // is where cage thumps, hum and handling noise live.
    static constexpr float DEFAULT_BIRD_LOW = 1500.0f;
    static constexpr float DEFAULT_BIRD_HIGH = 8000.0f;
    static constexpr float DEFAULT_NON_BIRD_CUTOFF = 500.0f;

    //==========================================================================
    // Fixed constants (FeedbackPlease defaults, scaled to seconds so the
    // detector behaves the same at any device rate).
    static constexpr float kAnalysisSeconds = 0.05f;      // window = largest power of 2 <= this
    static constexpr float kHopSeconds = 0.005f;          // one spectrogram column per hop
    static constexpr float kSongWindowSeconds = 0.5f;     // the box kernel ("Song Duration")

    // Noise floor = minimum bird-band level over kNoiseSubBlocks sub-blocks.
    static constexpr float kNoiseSubBlockSeconds = 0.75f;
    static constexpr int   kNoiseSubBlocks = 8;           // -> 6 s of history

    //==========================================================================
    SongDetector() = default;
    ~SongDetector() = default;

    // Configuration (message thread; callers serialise against the audio thread).
    // setSamplingRate() allocates and clears; the setters below don't.
    void setSamplingRate(double sampleRate);
    void setRatioThreshold(float ratio);
    void setSongFraction(float fraction);
    void setCaptureMode(CaptureMode m) { setSongFraction(songFractionFor(m)); }
    void setSnrMarginDb(float db);
    void setBands(float birdLowHz, float birdHighHz, float nonBirdCutoffHz);

    float getRatioThreshold() const { return ratioThreshold; }
    float getSongFraction() const { return songFraction; }
    float getSnrMarginDb() const { return snrMarginDb; }

    // Samples per spectrogram column. Offline callers feed one hop at a time so
    // the per-column diagnostics can be read at full resolution (see SongAnalysis).
    int getHopSamples() const { return hopSamples; }
    double getHopSeconds() const { return samplingRate > 0.0 ? hopSamples / samplingRate : 0.0; }

    //==========================================================================
    // Audio thread. Returns true on the buffer where song starts.
    bool processBuffer(const float* samples, int numSamples);

    // Edge: true once per song, when it is first recognised.
    bool consumeDetection();
    // Level: true while song is detected (fraction > songFraction).
    bool isSongActive() const { return songActive; }

    // How far back the song actually started when it was recognised: the oldest
    // song-like column in the window, plus the analysis window that column
    // covers. Track uses this to back-date a capture so the first syllables
    // aren't clipped off the front.
    int getSongStartDelaySamples() const { return songStartDelaySamples; }
    // Worst case of the above, for sizing the pre-roll ring.
    float getMaxDecisionLatencySeconds() const { return kSongWindowSeconds + kAnalysisSeconds; }

    //==========================================================================
    // Diagnostics / display (audio thread writes, UI reads; approximate reads are
    // fine - they only drive overlays and labels).
    float getRatio() const { return currentRatio; }
    float getBirdDb() const { return currentBirdDb; }
    float getNoiseFloorDb() const { return noiseFloorDb; }
    float getGateDb() const { return activeGateDb; }
    bool  isColumnSongLike() const { return columnSongLike; }
    float getFraction() const { return currentFraction; }
    // Total columns judged song (detector on) since clear(), in seconds.
    double getSongSeconds() const { return (double)songColumns * getHopSeconds(); }

    void clear();

private:
    static constexpr float kSilenceDb = -120.0f;

    void computeColumn();
    void updateBins();

    // Fixed limits. kMaxSongColumns covers kSongWindowSeconds at kHopSeconds.
    static constexpr int kMaxSongColumns = 128;
    static constexpr int kMinFftOrder = 8;
    static constexpr int kMaxFftOrder = 14;

    double samplingRate = 0.0;
    int hopSamples = 0;

    // Parameters
    float ratioThreshold = DEFAULT_RATIO_THRESHOLD;
    float songFraction = SONG_MODE_FRACTION;
    float snrMarginDb = DEFAULT_SNR_MARGIN_DB;
    float birdLowHz = DEFAULT_BIRD_LOW;
    float birdHighHz = DEFAULT_BIRD_HIGH;
    float nonBirdCutoffHz = DEFAULT_NON_BIRD_CUTOFF;

    // Analysis window and FFT
    int windowLength = 0;
    std::unique_ptr<juce::dsp::FFT> fft;
    std::vector<float> window;      // periodic Hann
    std::vector<float> fftData;     // 2 * windowLength, as juce::dsp::FFT wants
    std::vector<float> ring;        // 2 * windowLength, written twice so the window is contiguous
    int ringHead = 0;
    int ringFilled = 0;
    int sinceHop = 0;
    double windowSum = 1.0;         // sum of the window, for power scaling
    double enbw = 1.0;              // equivalent noise bandwidth in bins
    int lowBin1 = 1, birdBin0 = 1, birdBin1 = 1;

    // Noise floor (minimum tracker on bird-band level)
    float subBlockMins[kNoiseSubBlocks] = {};
    int subBlockPos = 0;
    int subBlockFilled = 0;
    float subBlockMin = 0.0f;
    int columnsInSubBlock = 0;
    int noiseSubBlockColumns = 1;
    float noiseFloorDb = kSilenceDb;
    bool noiseFloorSeeded = false;

    // Box kernel over the last songWindowColumns
    uint8_t songLikeRing[kMaxSongColumns] = {};
    int songLikePos = 0;
    int songLikeCount = 0;
    int songWindowColumns = 1;

    bool songActive = false;
    int songStartDelaySamples = 0;
    int64_t songColumns = 0;

    // Diagnostics
    float currentRatio = 0.0f;
    float currentBirdDb = kSilenceDb;
    float activeGateDb = 0.0f;
    bool columnSongLike = false;
    float currentFraction = 0.0f;

    std::atomic<bool> detected{ false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SongDetector)
};
