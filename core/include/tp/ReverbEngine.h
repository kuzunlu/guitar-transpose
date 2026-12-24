#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include "tp/OutputEq.h"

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

// Reverb parameters (PLAN.md section 17). The feature set of FabFilter Pro-R 2 and more, our own sound.
struct ReverbParams
{
    // Modern, Vintage and Plate as in Pro-R 2; the others are extra.
    enum Style { modern = 0, vintage, plate, chamber, spring, shimmer, cloud, reverse };
    static constexpr int styles = 8;
    static constexpr int decayBands = 6;
    // Vintage style: hall, plate and room run on a ring of moving delays; classic is the only Vintage until 0.8.0.
    enum VintageType { vintageHall = 0, vintagePlate, vintageRoom, vintageClassic };
    enum Era { darkEra = 0, brightEra, cleanEra };       // the converters of the first machines, of the next ones, none
    enum Movement { chorus = 0, random };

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
    float ducking = 0.0f;     // 0 ... 1: how far the reverb ducks while the input plays (up to 24 dB)
    bool gate = false;        // Auto Gate: cuts the reverb after the input stops
    float gateHoldMs = 300.0f;
    float inputDb = 0.0f, inputPan = 0.0f;     // before the section; pan -1 ... 1
    float outputDb = 0.0f, outputPan = 0.0f;   // after the section
    float shimmerAmount = 0.5f;   // Shimmer style: 0 ... 1, how much of the tail is pitched on every pass
    float shimmerPitch = 12.0f;   // Shimmer style: semitones, -12 ... +24
    int vintageType = vintageHall, era = brightEra, movement = chorus;   // Vintage style only
    OutputEq::Bands outputEq {};  // the EQ on the reverb sound only (never the dry), before Ducking and Width

    bool operator==(const ReverbParams&) const = default;
};

// Algorithmic reverb. Stereo in, stereo out, no latency. Two feedback delay networks of 16 lines (one per side);
// Vintage uses a ring of 8 stages per side (its type Classic a figure-eight tank), Spring two springs per side. Every loop has a 10-band octave EQ, set from the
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
    // Where process() also writes the reverb sound alone (mono, after the EQ), for the EQ's view;
    // nullptr = nowhere. It must hold numSamples.
    void setWetTap(float* mono);

    // The decay time the engine aims for at a frequency, in seconds (for the display and the tests).
    static double targetDecay(const ReverbParams& params, double freq);
    // Reverse: how long a note swells up before the short tail, in seconds; 0 in the other styles.
    static double swellSeconds(const ReverbParams& params);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace tp
