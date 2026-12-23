#pragma once

#include <array>
#include <memory>

namespace tp
{

struct FuzzParams
{
    enum Voice { velvet, wool, rasp, octave, voiceCount };

    int voice = velvet;
    float fuzz = 0.6f;           // 0 ... 1: 6 ... 60 dB of gain into the clipping
    float warmth = 0.45f;        // 0 ... 1: the 2nd harmonic, up to 0.6 x the note, the same at every playing level
    float bloom = 0.3f;          // 0 ... 1: how much more of it comes in while a note rings
    float bloomMs = 700.0f;      // 50 ... 3000
    float touch = 0.3f;          // 0 ... 1: playing softer also turns the gain down, so it cleans up
    float starve = 0.0f;         // 0 ... 1: a fixed bias too: notes get thin and choke as they fade
    // Chords and lows
    float clarity = 0.4f;        // 0 ... 1: from one clipping stage for everything to one for each band
    float tightHz = 60.0f;       // 20 ... 500: lows below this do not reach the clipping
    float body = 0.2f;           // 0 ... 1: the clean lows, under the fuzz and as even as the fuzz
    // Tone
    float load = 0.3f;           // 0 ... 1: the pedal loads the pickup: the highs go before the clipping
    float toneHz = 4500.0f;      // 500 ... 12000: a low pass after the clipping
    float midsDb = 0.0f;         // -12 ... 12 around 650 Hz
    bool speaker = true;         // a guitar speaker's roll-off at the end
    // Levels
    float inputDb = 0.0f;        // -24 ... 24
    float gateDb = -60.0f;       // below this the fuzz closes; -100 = off
    float mix = 1.0f;            // 0 ... 1
    float outputDb = 0.0f;       // -24 ... 24
};

// The Fuzz (PLAN.md 22). No latency to report. Mono or stereo. Real time safe after prepare().
class FuzzEngine
{
public:
    FuzzEngine();
    ~FuzzEngine();
    FuzzEngine(FuzzEngine&&) noexcept;
    FuzzEngine& operator=(FuzzEngine&&) noexcept;

    void prepare(double sampleRate, int channels);
    void reset();
    void setParams(const FuzzParams& p);
    void process(const float* const* in, float* const* out, int numSamples);   // in place is fine

    // After process(): the 2nd harmonic's share now (Warmth, Bloom and Starve together; 1 and more = choked), and how
    // far the gate is open (0 ... 1).
    float warmthNow() const;
    float gateNow() const;

    static double driveDb(double fuzz);     // 6 ... 60
    static double starveLevel(double starve);   // the input level (linear) under which a note is choked; 0 = never

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace tp
