#pragma once

#include <array>
#include <complex>
#include <cstdint>
#include <memory>

#include "tp/OutputEq.h"

namespace tp
{

// One of the six filters. In the loop every repeat goes through it again.
struct DelayFilter
{
    enum Shape { lowPass = 0, highPass, bandPass, bell, lowShelf, highShelf, notch };
    enum Style { clean = 0, smooth, warm, raw, crunch };   // low/high/band pass: clean ... crunchy, can self-oscillate
    bool enabled = false;
    int shape = lowPass;
    int style = smooth;
    float freq = 1000.0f;   // Hz
    float gainDb = 0.0f;    // bell and shelves, -30 ... +30
    float q = 0.7071f;      // resonance (low/high/band pass) or width (bell, notch), 0.1 ... 20
    int slope = 12;         // low/high pass: 6, 12, 24 or 48 dB per octave
    float pan = 0.0f;       // -1 ... 1: the left side's frequency lower and the right side's higher, up to 2 octaves

    bool operator==(const DelayFilter&) const = default;
};

// One extra tap: an echo inside the line's time, heard beside the main echo and repeated by the feedback.
struct DelayTap
{
    bool enabled = false;
    float position = 0.5f;   // 0 ... 1 of the line's time
    float levelDb = 0.0f;    // -60 ... +6
    float pan = 0.0f;        // -1 ... 1

    bool operator==(const DelayTap&) const = default;
};

// A band of the Style editor's tone EQ: gain shapes the first echo, decay changes it again on every repeat.
struct DelayToneBand
{
    float freq = 1000.0f;
    float gainDb = 0.0f;    // -12 ... +12
    float decayDb = 0.0f;   // -6 ... +6 per repeat
    float q = 0.7071f;      // the mid band's width (the shelves use 0.7071)

    bool operator==(const DelayToneBand&) const = default;
};

// Delay parameters (PLAN.md section 18). The feature sets of FabFilter Timeless 3 and Soundtoys EchoBoy, our own sound.
struct DelayParams
{
    enum Mode { single = 0, dual, pingPong, rhythm };
    enum TimeChange { tape = 0, fade };     // tape: the pitch bends while the time moves; fade: a short crossfade
    enum Channels { leftRight = 0, midSide };
    enum Saturation { clean = 0, tapeSat, warm, pump, dirt, hardLimit, softLimit, warmLimit, brightLimit };
    enum WobbleShape { triangle = 0, sine, square, randomWalk, randomStep };
    enum TapShape { flat = 0, decay, rise, swell, dip, cluster };
    enum Routing { serial = 0, parallel, perChannel };
    static constexpr int maxTaps = 16;
    static constexpr int maxFilters = 6;
    static constexpr float maxTimeMs = 4000.0f;
    static constexpr float minPitchTimeMs = 45.0f;   // with Pitch in the loop (the shifter needs about 28 ms of it)

    // mode and time
    int mode = single;
    int channels = leftRight;   // Mid/Side: the mid goes through the left line, the side through the right one
    float timeMs = 375.0f;      // Single and Rhythm (the pattern length), Dual left, Ping-Pong ping; 1 ... 4000
    float time2Ms = 375.0f;     // Dual right, Ping-Pong pong
    float offsetMs = 0.0f;      // Single: -50 ... 50, the right side later (negative: the left side)
    int timeChange = tape;
    float glideMs = 200.0f;     // Tape: about how long a time change takes, 1 ... 2000
    bool startRight = false;    // Ping-Pong: the first echo on the right

    // feedback and groove
    float feedback = 0.4f;          // 0 ... 1; at 1 the repeats never fade
    float cross = 0.0f;             // 0 ... 1: 0 = each side feeds itself, 0.5 = both equally, 1 = each feeds the other
    float feedbackBalance = 0.0f;   // -1 ... 1: more feedback on the left (negative) or the right side
    bool invertLeft = false, invertRight = false;
    float groove = 0.0f;            // -1 (shuffle) ... 1 (swing): every other repeat earlier or later, up to a triplet
    float feelMs = 0.0f;            // -50 ... 50: every echo early (rushing) or late (dragging)
    float accent = 0.0f;            // -1 ... 1: the 2nd, 4th ... repeats louder (negative) or the 1st, 3rd ...
    bool primeNumbers = false;      // nudges every time to a prime number of samples: no ringing at short times
    bool freeze = false;            // no new input, the loop repeats forever unchanged
    bool reverse = false;           // every echo plays backwards

    // taps (Rhythm mode is a pattern of them; in the other modes they are extra echoes)
    std::array<DelayTap, maxTaps> taps {};
    bool mainTap = true;            // the line's own echo
    float mainLevelDb = 0.0f, mainPan = 0.0f;
    int tapShape = flat;
    float shapeAmount = 0.0f;       // 0 ... 1
    float warp = 0.0f;              // -1 ... 1: taps bunch towards the start (negative) or the end of the pattern

    // tone and style
    float driveDb = 0.0f;           // -12 ... 24 into the saturation
    int saturation = tapeSat;
    float loopSaturation = 0.2f;    // 0 ... 1 on every repeat
    float outSaturation = 0.0f;     // 0 ... 1 on the echo output
    int oversampling = 1;           // 1, 2, 4 or 8: the saturation runs that much faster (less aliasing, more CPU)
    float lowCutHz = 20.0f, highCutHz = 20000.0f;   // on every repeat; 20 and 20000 = off
    DelayToneBand toneLow { 200.0f, 0.0f, 0.0f, 0.7071f }, toneMid { 1000.0f, 0.0f, 0.0f, 0.7f },
        toneHigh { 5000.0f, 0.0f, 0.0f, 0.7071f };
    float wobbleDepth = 0.0f;       // 0 ... 1
    float wobbleRateHz = 1.0f;      // 0.05 ... 20
    int wobbleShape = sine;
    float wobbleSpread = 0.0f;      // -1 ... 1: every path at its own rate (negative) or out of phase (positive)
    bool wobbleLoop = true, wobbleOut = false;   // on the echoes and their repeats / on the output only
    float flutter = 0.0f;           // 0 ... 1: fast, small, random pitch movement
    float diffusion = 0.0f, diffusionSize = 0.5f;   // 0 ... 1
    bool diffusionPost = false;     // after the loop (every echo the same) instead of in it (more on every repeat)
    float noise = 0.0f;             // 0 ... 1: hiss on every repeat

    // effects
    float lofi = 0.0f;              // 0 ... 1: lower sample rate and fewer bits on every repeat
    float dynamics = 0.0f;          // -1 ... 1: gate/expander (negative) or compressor on the echoes
    float pitch = 0.0f;             // -12 ... 12 semitones
    bool pitchMirror = false;       // the right side shifts the other way
    bool pitchPost = false;         // once on the output, instead of again on every repeat
    float ducking = 0.0f;           // 0 ... 1: the echoes get quieter while the input plays, up to 24 dB
    float duckReleaseMs = 300.0f;   // 20 ... 2000

    // filters
    std::array<DelayFilter, maxFilters> filters {};
    int routing = serial;           // per channel: filters 1, 3, 5 on the left line, 2, 4, 6 on the right
    bool autoMute = true;           // self-oscillating filters calm down when the input has been silent for a second

    // output
    float mix = 0.3f;               // 0 ... 1: up to 0.5 the dry stays full, above it the dry gets quieter
    float wetDb = 0.0f;             // -36 ... 12
    float width = 1.0f;             // 0 ... 2: mono ... normal ... extra wide
    float balance = 0.0f;           // -1 ... 1
    float inputDb = 0.0f, inputPan = 0.0f;     // before the section (dry too); pan -1 ... 1
    float outputDb = 0.0f, outputPan = 0.0f;   // after it
    OutputEq::Bands outputEq {};    // on the echoes only, as they come out

    bool operator==(const DelayParams&) const = default;
};

// An echo style: the Style editor's settings that give a style its sound.
struct DelayStyle
{
    const char* name;
    const char* description;
    int saturation;
    float loopSaturation, outSaturation, lowCutHz, highCutHz;
    DelayToneBand toneLow, toneMid, toneHigh;
    float wobbleDepth, wobbleRateHz;
    int wobbleShape;
    float wobbleSpread;
    bool wobbleLoop, wobbleOut;
    float flutter, diffusion, diffusionSize;
    bool diffusionPost;
    float noise, lofi;
};

// Stereo delay. No latency. Per side two tape segments in a ring, so every other repeat can be moved (groove) or
// sent to the other side (ping-pong); every pass between them goes through the loop's tone, filters, pitch and
// saturation.
class DelayEngine
{
public:
    static constexpr int styleCount = 33;
    static const DelayStyle& style(int index);
    static void applyStyle(DelayParams& params, int index);

    DelayEngine();
    ~DelayEngine();

    // Allocates. Call outside the audio thread.
    void prepare(double sampleRate, int maxBlockSize);
    // Cheap when little changed: filters are only redesigned when their settings differ. May be called every 32
    // samples (modulation).
    void setParams(const DelayParams& params);
    void reset();

    // in and out: 2 channels; out may be the same buffers as in. Before prepare() it does nothing.
    void process(const float* const* in, float* const* out, int numSamples);
    // Where process() also writes the echoes alone (mono, after the Output EQ), for the Output EQ's view;
    // nullptr = nowhere. It must hold numSamples.
    void setWetTap(float* mono);

    // The highest input and echo levels since the last call (for the view), then starts again.
    struct Levels
    {
        float input = 0.0f;
        float echo[2] = { 0.0f, 0.0f };
    };
    Levels takeLevels();

    // The line times in ms after groove, offset and prime numbers (for the view): [side][segment A, B].
    // Ping-Pong uses [start side][A] and [other side][B].
    std::array<std::array<double, 2>, 2> segmentMs() const;

    // The filters' response at a frequency for one side (0 left/mid, 1 right/side), one pass, in dB.
    static double filterResponseDb(const DelayParams& params, double freq, double sampleRate, int side);
    // The tap positions after Warp (0 ... 1), and each tap's gain after Shape and Accent (not its level).
    static std::array<double, DelayParams::maxTaps> warpedPositions(const DelayParams& params);
    static std::array<double, DelayParams::maxTaps> shapedGains(const DelayParams& params);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace tp
