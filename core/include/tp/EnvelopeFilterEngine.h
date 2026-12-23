#pragma once

#include "tp/Lfo.h"

#include <array>
#include <cmath>
#include <memory>

namespace tp
{

struct EnvelopeFilterParams
{
    enum Control { envelope, lfoControl, pedal, controlCount };
    enum Type { wah, lowPass, bandPass, highPass, peak, notch, typeCount };

    int control = envelope;
    int type = lowPass;
    bool steep = false;          // 24 dB/oct instead of 12 (low, band and high pass)
    float fromHz = 250.0f;       // the sweep goes from here (position 0) ...
    float toHz = 2500.0f;        // ... to here (position 1); either may be the higher one
    float resonance = 0.6f;      // 0 ... 1
    float driveDb = 0.0f;        // 0 ... 24
    // Envelope
    float sensitivityDb = 0.0f;  // -24 ... 24
    float attackMs = 5.0f;       // 0.5 ... 200
    float releaseMs = 150.0f;    // 10 ... 2000
    bool down = false;           // playing harder moves the filter toward From instead of To
    // LFO
    int lfoShape = lfo::sine;
    float lfoSmooth = 0.15f;     // 0 ... 1: rounds the edges of Square, the ramps and Random (0 = hard steps)
    float lfoRateHz = 1.0f;      // 0.05 ... 20, when not synced
    double lfoSyncBeats = 0.0;   // > 0: one cycle lasts this many beats, locked to the song while it plays
    float lfoPhase = 0.0f;       // 0 ... 1
    float stereoPhase = 0.0f;    // 0 ... 0.5 of a cycle: how far the right side runs ahead
    // Pedal
    float pedalPosition = 0.5f;  // 0 ... 1
    float mix = 1.0f;            // 0 ... 1
    float outputDb = 0.0f;       // -24 ... 24
};

// The envelope filter and auto wah (PLAN.md 21.2): a state-variable filter whose frequency follows the playing, a
// wave or a pedal. No latency. Mono or stereo. Real time safe after prepare().
class EnvelopeFilterEngine
{
public:
    struct Transport
    {
        double bpm = 120.0;
        double beats = 0.0;
        bool playing = false;
    };

    EnvelopeFilterEngine();
    ~EnvelopeFilterEngine();
    EnvelopeFilterEngine(EnvelopeFilterEngine&&) noexcept;
    EnvelopeFilterEngine& operator=(EnvelopeFilterEngine&&) noexcept;

    void prepare(double sampleRate, int channels);
    void reset();
    void setParams(const EnvelopeFilterParams& p) { params = p; }

    // In place is fine (in == out).
    void process(const float* const* in, float* const* out, int numSamples, const Transport& transport);

    // After process(): each side's filter frequency at the last sample (Hz), and the envelope (0 ... 1, before
    // Direction).
    float frequencyNow(int channel) const { return static_cast<float>(std::exp(logFreq[static_cast<size_t>(channel & 1)])); }
    float envelopeNow() const { return static_cast<float>(envelopePosition); }

    static double qOf(double resonance);   // 0.5 ... 12
    // The frequency at a position 0 ... 1 of the sweep.
    static double frequencyAt(const EnvelopeFilterParams& p, double position);
    // The envelope's position (0 ... 1) of a level in dBFS after Sensitivity: -54 dBFS = 0, -6 dBFS = 1.
    static double positionOf(double levelDb);
    // The filter's response at freq (dB) while it sits at cutoffHz, without Drive, Mix and Output. For the view and
    // the tests.
    static double responseDb(const EnvelopeFilterParams& p, double cutoffHz, double freq, double sampleRate);

private:
    struct Svf
    {
        double ic1 = 0.0, ic2 = 0.0;
    };

    EnvelopeFilterParams params;
    double fs = 48000.0;
    int channels = 2;
    double follower = 0.0, envelopePosition = 0.0, pedalNow = 0.5, cycles = 0.0, outGain = 1.0, mixNow = 1.0;
    bool first = true;
    std::array<double, 2> logFreq {};
    std::array<std::array<Svf, 2>, 2> svf {};   // [channel][stage]
    struct DriveStage;                          // Drive's clipping, at 4 times the sample rate
    std::unique_ptr<DriveStage> driveStage;
};

} // namespace tp
