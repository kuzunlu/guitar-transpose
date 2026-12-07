#pragma once

#include <array>
#include <memory>

namespace tp
{

// One band of the Output EQ: the same types as the Compressor's side-chain EQ.
struct OutputEqBand
{
    enum Type { bell, lowShelf, highShelf, lowCut, highCut, notch, bandPass, tiltShelf, allPass, brickLow, brickHigh };
    enum Place { stereo, left, right, mid, side };

    bool enabled = false;
    int type = bell;
    float freq = 1000.0f;   // Hz
    float gainDb = 0.0f;    // bell, shelves, tilt
    float q = 0.7071f;      // cuts: 0.7071 = plain Butterworth, more = a resonant bump
    int slope = 12;         // cuts: 6, 12, 18, 24, 30, 36, 48, 72 or 96 dB per octave
    int placement = stereo;
    bool operator==(const OutputEqBand&) const = default;
};

// The parametric EQ on the wet sound of the Delay and the Reverb (never on the dry guitar). Stereo, no latency.
// A band switched on or off fades in or out over 20 ms, so it never clicks.
class OutputEq
{
public:
    static constexpr int bands = 8;
    using Bands = std::array<OutputEqBand, bands>;

    OutputEq();
    ~OutputEq();

    void prepare(double sampleRate);
    void reset();
    // Cheap when nothing changed: only a band that differs is designed again. Audio thread.
    void setBands(const Bands& wanted);
    // One stereo sample, in place.
    void process(float& left, float& right);
    bool active() const;   // a band is on or still fading out

    // One band's response at a frequency, in dB (for the view and the tests).
    static double responseDb(const OutputEqBand& band, double freq, double sampleRate);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace tp
