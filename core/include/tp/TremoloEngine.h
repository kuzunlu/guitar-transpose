#pragma once

#include "tp/Lfo.h"

#include <array>

namespace tp
{

struct TremoloParams
{
    enum Type { standard, optical, bias, harmonic, pan, typeCount };

    int type = standard;
    int shape = lfo::sine;
    float rateHz = 5.0f;       // 0.1 ... 20, when not synced
    double syncBeats = 0.0;    // > 0: one cycle lasts this many beats, locked to the song while it plays
    float depth = 0.5f;        // 0 ... 1
    float smooth = 0.2f;       // 0 ... 1
    float symmetry = 0.0f;     // -1 ... 1
    float phase = 0.0f;        // 0 ... 1 of a cycle: where the wave starts (synced: where it sits against the beat)
    float stereoPhase = 0.0f;  // 0 ... 0.5 of a cycle: how far the right side runs ahead
    // Harmonic only
    float crossoverHz = 700.0f;   // 100 ... 3000
    bool vintageSplit = true;     // 12 dB/oct (gentle, like old amps) instead of 24 dB/oct
    float balance = 0.0f;         // -1 ... 1: more of the movement in the lows (-) or the highs (+)
    // playing
    bool restartOnPick = false;
    float riseMs = 0.0f;          // 0 ... 2000: after each pick the depth grows from 0 over this time
    float sensitivityDb = 0.0f;   // -24 ... 24, before the level is read
    float envToDepth = 0.0f;      // -1 ... 1: playing harder makes it deeper (+) or shallower (-)
    float envToRate = 0.0f;       // -1 ... 1: playing harder makes it faster (+, up to 4x) or slower (-)
    float outputDb = 0.0f;        // -24 ... 24
};

// The tremolo (PLAN.md 21.1). No latency. Mono or stereo. Real time safe after prepare().
class TremoloEngine
{
public:
    struct Transport
    {
        double bpm = 120.0;
        double beats = 0.0;   // song position in quarter notes at the start of the block
        bool playing = false;
    };

    void prepare(double sampleRate, int channels);
    void reset();
    void setParams(const TremoloParams& p) { params = p; }

    // In place is fine (in == out).
    void process(const float* const* in, float* const* out, int numSamples, const Transport& transport);

    // After process(): the volume of each side at the last sample (Harmonic: the lows'), the wave's position in
    // cycles (left side), the playing level 0 ... 1, and whether a pick was heard in the block.
    float gainNow(int channel) const { return gain[static_cast<size_t>(channel & 1)]; }
    double cyclesNow() const { return cycles + params.phase; }
    float levelNow() const { return static_cast<float>(level); }
    bool pickInBlock() const { return picked; }

    // The volume at wave value w (0 ... 1) for a depth: Standard, Optical (once settled), Harmonic's lows and Pan's
    // left side use the straight line, Bias the curve in dB. For the view and the tests.
    static double volume(int type, double depth, double w);
    // The playing level (0 ... 1) of a peak level in dBFS after Sensitivity: -48 dBFS = 0, 0 dBFS = 1.
    static double levelOf(double peakDb);

private:
    struct Split   // Linkwitz-Riley crossover of one channel
    {
        struct Biquad
        {
            double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
            double run(double x)
            {
                const double y = b0 * x + z1;
                z1 = b1 * x - a1 * y + z2;
                z2 = b2 * x - a2 * y;
                return y;
            }
        };
        std::array<Biquad, 2> low, high;
    };
    void designSplit();

    TremoloParams params;
    double fs = 48000.0;
    int channels = 2;
    double cycles = 0.0;          // without Phase; Phase is added when the wave is read
    double level = 0.0, fast = 0.0, slow = 0.0;
    bool armed = true;
    int holdOff = 0;
    double rise = 1.0;
    std::array<double, 2> smoothedGain { 1.0, 1.0 }, highGain { 1.0, 1.0 }, lamp { 1.0, 1.0 };
    std::array<float, 2> gain { 1.0f, 1.0f };
    double outGain = 1.0;
    bool picked = false;
    std::array<Split, 2> split {};
    float designedCrossover = -1.0f;
    bool designedVintage = false;
};

} // namespace tp
