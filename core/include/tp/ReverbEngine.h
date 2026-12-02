#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace tp
{

// One band of the Decay Rate EQ: how much longer or shorter the reverb rings around a frequency.
struct DecayBand
{
    enum Type { bell = 0, lowShelf, highShelf, notch };
    bool enabled = false;
    int type = bell;
    float freq = 1000.0f;   // Hz
    float factor = 1.0f;    // decay multiplier at the band, 0.25 ... 4 (notch: ignored, it always shortens a lot)
    float q = 1.0f;

    bool operator==(const DecayBand&) const = default;
};

// One band of the Post EQ on the reverb sound.
struct PostBand
{
    enum Type { bell = 0, lowShelf, highShelf, lowCut, highCut };
    enum Placement { stereo = 0, left, right, mid, side };
    bool enabled = false;
    int type = bell;
    float freq = 1000.0f;   // Hz
    float gainDb = 0.0f;    // bell and shelves, -30 ... +30
    float q = 0.7071f;
    int slope = 12;         // cuts: 6, 12, 18, 24, 30, 36, 48, 72 or 96 dB per octave
    int placement = stereo;

    bool operator==(const PostBand&) const = default;
};

// Reverb parameters (PLAN.md section 17). The feature set of FabFilter Pro-R 2 and more, our own sound.
struct ReverbParams
{
    // Modern, Vintage and Plate as in Pro-R 2; Chamber, Spring and Shimmer are extra.
    enum Style { modern = 0, vintage, plate, chamber, spring, shimmer };
    static constexpr int decayBands = 6;
    static constexpr int postBands = 6;

    int style = modern;
    float space = 0.5f;        // 0 ... 1: small ambience (0.2 s) ... cathedral (10 s), room size and decay together
    float decayRate = 1.0f;    // 0.25 ... 4: multiplier of the decay Space sets
    float predelayMs = 0.0f;   // 0 ... 500
    float character = 0.0f;   // 0 ... 1: clean ... modulated, chorus-like at 1
    float thickness = 0.5f;   // 0 ... 1: airy and sparse ... dense with a little saturation
    float distance = 0.3f;    // 0 ... 1: close (strong, bright early reflections) ... far (slow build-up, diffuse)
    float brightness = 0.6f;  // 0 ... 1: dark (highs die fast) ... bright
    float width = 1.0f;       // 0 ... 2: 0 mono, 0.5 most cross-feed, 1 independent channels, above 1 extra side
    float mix = 0.25f;        // 0 ... 1
    bool freeze = false;      // endless tail: no losses, no new input
    std::array<DecayBand, decayBands> decayEq {};
    std::array<PostBand, postBands> postEq {};
    float ducking = 0.0f;     // 0 ... 1: how far the reverb ducks while the input plays (up to 24 dB)
    bool gate = false;        // Auto Gate: cuts the reverb after the input stops
    float gateHoldMs = 300.0f;
    float inputDb = 0.0f, inputPan = 0.0f;     // before the section; pan -1 ... 1
    float outputDb = 0.0f, outputPan = 0.0f;   // after the section
    float shimmerAmount = 0.5f;   // Shimmer style: 0 ... 1, how much of the tail is pitched on every pass
    float shimmerPitch = 12.0f;   // Shimmer style: semitones, -12 ... +24

    bool operator==(const ReverbParams&) const = default;
};

// Algorithmic reverb. Stereo in, stereo out, no latency. Two feedback delay networks of 8 lines (one per side);
// Vintage uses a figure-eight tank, Spring two springs per side. Every loop has a 10-band octave EQ, set from the
// target decay time per frequency.
class ReverbEngine
{
public:
    ReverbEngine();
    ~ReverbEngine();

    // Allocates. Call outside the audio thread.
    void prepare(double sampleRate, int maxBlockSize);
    // Cheap when nothing changed: the filters are only redesigned when a value differs.
    void setParams(const ReverbParams& params);
    void reset();

    // in and out: 2 channels; out may be the same buffers as in. Before prepare() it does nothing.
    void process(const float* const* in, float* const* out, int numSamples);

    // The decay time the engine aims for at a frequency, in seconds (for the display and the tests).
    static double targetDecay(const ReverbParams& params, double freq);
    // The Post EQ's response at a frequency, in dB, for one placement (stereo = what both sides get).
    static double postEqResponse(const ReverbParams& params, double freq, double sampleRate);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace tp
