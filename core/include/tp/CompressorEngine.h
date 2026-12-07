#pragma once

#include <array>
#include <memory>

namespace tp
{

// One band of the side-chain EQ (PLAN 19.1).
struct CompressorBand
{
    enum Type { bell, lowShelf, highShelf, lowCut, highCut, notch, bandPass, tiltShelf, allPass, brickLow, brickHigh };
    enum Place { stereo, left, right, mid, side };

    bool enabled = false;
    int type = bell;
    float freq = 1000.0f;
    float gainDb = 0.0f;    // bell, shelves, tilt
    float q = 0.7071f;      // cuts: 0.7071 = plain Butterworth, more = a resonant bump
    int slope = 12;         // cuts: 6, 12, 18, 24, 30, 36, 48, 72 or 96 dB per octave
    int placement = stereo;
    bool operator==(const CompressorBand&) const = default;
};

struct CompressorParams
{
    static constexpr int bands = 6;
    static constexpr float infinity = 1.0e9f;   // a ratio at least this large is infinity:1

    enum Style
    {
        clean, versatile, smooth, punch, upward, multiband,   // Modern
        tubeOpto, variMu, classic, opto,                      // Classic
        vocal, mastering, bus, pumping,                       // Utility
        expander, pedal,                                      // ours
        styleCount
    };
    enum Character { off, tube, diode, bright, tape };
    enum Source { internal, external, trigger };   // trigger: the side-chain input carries a 0 / 1 gate (tempo, MIDI)
    enum Channels { stereoLinked, midOnly, sideOnly, midToSide, sideToMid, midAndSide };
    // Static: a fixed make-up from the curve alone. Dynamic: the loudness going in over the loudness coming out
    // (K-weighted, about 3 s, held while nothing plays). The Gain (wetDb) is added in every mode.
    enum AutoGain { autoGainOff, autoGainStatic, autoGainDynamic };

    int style = clean;
    float thresholdDb = -18.0f;
    float ratio = 4.0f;          // 1 ... infinity
    float kneeDb = 6.0f;         // 0 ... 72
    float rangeDb = 24.0f;       // 0 ... 60: the gain never changes by more than this
    float upThresholdDb = -40.0f;   // the Upward stage, with every style: below this, quiet sounds are lifted
    float upRatio = 1.0f;           // 1 (off) ... infinity
    float attackMs = 10.0f;      // 0.005 ... 250, the time to 63.2 % of a change (in dB)
    float releaseMs = 100.0f;    // 5 ... 5000
    bool autoRelease = false;
    float holdMs = 0.0f;         // 0 ... 500
    float lookaheadMs = 0.0f;    // 0 ... the Max lookahead given to prepare()

    int character = off;
    float driveDb = 0.0f;        // 0 ... 24
    bool characterPre = false;

    int source = internal;
    float sideChainDb = 0.0f;    // +-36
    bool audition = false;       // the output is the side chain
    float stereoLink = 1.0f;     // 0 ... 1
    int channels = stereoLinked;
    std::array<CompressorBand, bands> sideChainEq {};

    float wetDb = 0.0f;          // make-up, +-36
    int autoGain = autoGainOff;
    float dryDb = -100.0f;       // -100 = off
    float mix = 1.0f;            // 0 ... 2
    bool delta = false;          // the output is what the compressor takes away
    bool autoThreshold = false;
    // Floor: while the input is quieter than this (dBFS), the make-up gain and the upward lift fade out, so hiss
    // between notes comes out no louder than it went in. -100 = off.
    float noiseFloorDb = -100.0f;
    float inputDb = 0.0f, inputPan = 0.0f, outputDb = 0.0f, outputPan = 0.0f;   // pans -1 ... 1 (balance)
};

// The compressor (PLAN 19). Every behaviour is a formula of PLAN 19.2, and the tests check them one by one.
// The latency is the Max lookahead plus the oversampling filters, a whole number of samples; it changes only with
// prepare() or setOversampling(). Real time safe after prepare().
class CompressorEngine
{
public:
    CompressorEngine();
    ~CompressorEngine();
    CompressorEngine(CompressorEngine&&) noexcept;
    CompressorEngine& operator=(CompressorEngine&&) noexcept;

    // channels 1 or 2. maxLookaheadMs: 0 (Off) ... 20. oversampling: 1, 2, 4, 8, 16 or 32.
    void prepare(double sampleRate, int maxBlockSize, int channels, double maxLookaheadMs = 0.0, int oversampling = 1);
    void setOversampling(int factor);   // may be called between blocks; changes the latency
    void setMaxLookahead(double ms);    // the same
    int oversampling() const;
    int latencySamples() const;
    void reset();

    void setParams(const CompressorParams& params);

    // sideChain: the external input (Source external) or the 0 / 1 gate (Source trigger); nullptr = silence.
    // In place is fine (in == out).
    void process(const float* const* in, float* const* out, int numSamples, const float* const* sideChain = nullptr,
                 int sideChainChannels = 0);

    // After process(): the gain change of every sample of the block (dB, the largest reduction of the channels,
    // a boost is positive), and the block's highest side-chain level (dB, the detector's).
    const float* gainDb() const;
    float sideChainLevelDb() const;

    // The steady curve of a style (PLAN 19.2): what a steady level x (dB) comes out at, with Range. For the knee
    // display and the tests. Multiband Max: its middle band.
    static double staticCurve(const CompressorParams& params, double x);
    // The make-up of Auto gain Static (dB).
    static double autoGainDb(const CompressorParams& params);
    // After process(): the make-up Auto gain adds now (dB; Dynamic moves, Static is fixed, Off is 0).
    float autoGainNowDb() const;
    // Side-chain EQ response at a frequency (dB), for one placement's channel (stereo = what L and R both get).
    static double sideChainResponse(const CompressorParams& params, double freq, double sampleRate, int placement);
    static const char* styleName(int style);
    static bool isFeedback(int style);

    // Tempo pulses for Source trigger: out[i] = 1 inside a pulse, else 0. beat: the song position (in beats) of the
    // first sample; period: in beats; length: 0 ... 1 of the period.
    static void tempoGate(float* out, int numSamples, double sampleRate, double bpm, double beat, double period, double length);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace tp
