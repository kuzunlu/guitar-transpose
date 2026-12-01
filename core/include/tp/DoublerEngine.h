#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace tp
{

// Doubler parameters (PLAN.md 16.3). Spreads are the largest offset; typical offsets are about half.
struct DoublerParams
{
    int takes = 2;               // 2, 3 or 4, the original included
    float timingMs = 8.0f;       // timing spread, 0 ... 40 ms
    float timingJitter = 0.6f;   // 0 = same offset every note, 1 = new offset every note
    float timingDrift = 0.3f;    // how fast the slow part moves (rushing / dragging)
    float pitchCents = 6.0f;     // pitch spread
    float pitchJitter = 0.6f;
    float wanderCents = 1.0f;    // slow pitch movement inside a note
    float levelDb = 1.0f;        // level spread per note
    float tone = 0.3f;           // 0 ... 1, tone change per note (up to +-4 dB above 1.5 kHz)
    float decorr = 1.0f;         // 0 ... 1, velvet filter on the copies (against the flanger sound)
    float width = 1.0f;          // 0 ... 1
    float copiesDb = 0.0f;
    uint32_t seed = 1;
};

// Live doubler: the C++ port of reference/tp_double.py (Doubler, Take, detect_picks, velvet).
// Take 1 is the original with timing changes only; takes 2-4 are copies. Each take is a varispeed
// delay line that draws a new timing, pitch, level and tone at every pick, and moves to a new
// timing between picks with matched splices.
// Mono or stereo in, always stereo out. Reports 12 samples of latency (PLAN 16.1).
class DoublerEngine
{
public:
    static constexpr int maxTakes = 4;

    // Allocates. Call outside the audio thread.
    void prepare(double sampleRate, int maxBlockSize, int numInputChannels);

    // A change of takes or seed starts new takes at the next block (a click is accepted).
    // Decorr, width and copies apply at once; the other values from the next note.
    void setParams(const DoublerParams& params);

    int latencySamples() const;

    // in: the prepared number of input channels; out: 2 channels. out may be the same buffers as in.
    // Before prepare() or with 0 input channels it does nothing.
    void process(const float* const* in, float* const* out, int numSamples);
    void reset();

    // Current delay of take t in samples (for the Takes view and the tests).
    double takeDelay(int take) const;

private:
    struct Rng
    {
        uint64_t state = 0;
        bool hasSpare = false;
        double spare = 0.0;

        uint64_t next();
        double uniform(double lo, double hi);
        double normal();
    };

    // One random number per note: a slow part (random walk) plus a fresh part. Unit spread, clipped to -2 ... 2.
    struct Roll
    {
        double slow = 0.0;
        double next(Rng& rng, float jitter, float drift);
    };

    struct Note
    {
        int64_t pick = 0;
        float level = 1.0f;
        float tone = 1.0f;
    };

    static constexpr int maxNotes = 16;
    static constexpr int velvetPulses = 30;

    struct Take
    {
        Rng rng, colourRng;
        Roll timing, pitch;
        double d = 0.0, dOld = 0.0, target = 0.0, cents = 0.0, wander = 0.0;
        int fadeLeft = 0, fadeLen = 1;
        bool fadeEq = true;
        int64_t nextMoment = 0;

        // level and tone per pick, waiting until the pick reaches this take's read head
        std::array<Note, maxNotes> notes {};
        int noteHead = 0, noteCount = 0;
        double noteLevel = 1.0, noteTone = 1.0;
        double level = 0.0, tone = 0.0, toneLo = 0.0;

        // velvet filter: the high part goes through sparse taps
        std::array<int, velvetPulses> velvetPos {};
        std::array<float, velvetPulses> velvetPulse {};   // +-1 with its fade, before the decorr amount
        std::array<float, velvetPulses> velvetGain {};
        int velvetTaps = 0;
        std::vector<float> velvetHistory;
        int velvetWrite = 0;
        double decorrLo1 = 0.0, decorrLo2 = 0.0;
    };

    void startTakes();
    void startTake(int index, uint64_t seed, uint64_t colourSeed);
    void updateVelvet(Take& take) const;
    bool detectPick(const float* mid, int n);
    void processTake(int index, const float* ring, int n, bool onset, float* y, double* delays);
    void colour(Take& take, float* y, const double* delays, int n);
    double drawDelay(Take& take);
    int64_t drawMoment(Take& take, int64_t now);
    void newNote(Take& take, bool original, int64_t now);
    void newMoment(Take& take, bool original, const float* ring, int64_t now);
    bool spliceToward(Take& take, const float* ring, int64_t now, double reach, int minJump);
    void jumpTo(Take& take, double target, int fade, bool eq);
    float read(const float* ring, double pos) const;

    DoublerParams params;
    bool newTakesPending = true;
    bool velvetPending = false;
    double fs = 48000.0;
    int numIn = 0;

    // L, R and mid of the input, one ring each, indexed by the absolute sample count
    std::array<std::vector<float>, 3> rings;
    int64_t mask = 0;
    int64_t written = 0;

    std::array<Take, maxTakes> takes;
    std::vector<double> table;    // interpolator, (phases + 1) x taps

    // splice search scratch
    std::vector<float> spliceRef, spliceStrip;
    std::vector<double> spliceMatch;

    // pick detector
    double pickLo1 = 0.0, pickLo2 = 0.0, pickFast = 0.0, pickSlow = 0.0;
    int pickHold = 0;
};

} // namespace tp
