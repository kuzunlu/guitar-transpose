#pragma once

#include <atomic>
#include <memory>
#include <vector>

namespace tp
{

// Tone match (PLAN.md 6). A pickup and its cable make a resonant low-pass (a peak at 2-5 kHz). On a guitar that is
// really tuned down, that peak stays where it is; a pitch shifter moves it down with the notes, which sounds dull
// and woolly. This EQ, after the shifter, takes out the moved peak and puts it back where it was:
//   correction(f) = pickup(f at the corrected frequency) / pickup(f at frequency * ratio)
// with the pickup as a 2nd-order low-pass (frequency, resonance Q). It is fixed by its settings: the same settings
// and shift always give the same EQ. Gain 1 at DC; boost and cut are kept within 9 dB.
class ToneMatch
{
public:
    static constexpr double maxGainDb = 9.0;

    void prepare(double sampleRate, int numChannels);
    // amount 0 ... 1. Recomputes the filter only when something changed.
    void setParams(double ratio, double amount, double pickupHz, double resonance);
    void process(float* const* io, int numSamples);   // in place
    void reset();

    // The EQ's response for the given settings, in dB (views and tests).
    static double responseDb(double freq, double sampleRate, double ratio, double amount, double pickupHz, double resonance);

private:
    struct Coeffs { double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0; };
    static Coeffs design(double sampleRate, double ratio, double amount, double pickupHz, double resonance);

    double fs = 48000.0;
    Coeffs c;
    std::vector<double> z1, z2;
    double lastRatio = -1.0, lastAmount = -1.0, lastHz = -1.0, lastQ = -1.0;
};

// Learns the pickup's frequency and resonance from about 20 s of playing, then stops (Learn button). The audio
// thread feeds it; the message thread starts it and reads the result once it is done.
class ToneLearner
{
public:
    static constexpr double learnSeconds = 20.0;

    ToneLearner();
    ~ToneLearner();

    void prepare(double sampleRate);         // allocates; call before audio runs
    void start();                            // message thread: forget what was learnt and listen again
    void cancel();
    bool listening() const { return state.load() == learning || state.load() == restart; }
    bool done() const { return state.load() == finished; }
    float progress() const { return progressValue.load(); }   // 0 ... 1 while listening

    void push(const float* const* in, int numChannels, int numSamples);   // audio thread

    struct Result
    {
        bool ok = false;
        double pickupHz = 3500.0, resonance = 1.0;
    };
    Result result() const;                   // after done()
    // The fit itself, on a spectrum: band centres (Hz) and band levels (dB). Public for the tests.
    static Result fit(const std::vector<double>& bandHz, const std::vector<double>& bandDb);

private:
    enum { idle, restart, learning, finished };
    std::atomic<int> state { idle };
    std::atomic<float> progressValue { 0.0f };
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace tp
