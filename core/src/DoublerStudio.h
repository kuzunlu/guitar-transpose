#pragma once

// Parts of the doubler's Studio mode (reference/tp_double_studio.py). Internal to tp_core.

#include "tp/DoublerEngine.h"

#include <complex>
#include <cstdint>
#include <memory>
#include <vector>

namespace tp::detail
{

struct RealFft;   // wraps the Signalsmith Linear FFT, so its header stays inside DoublerStudio.cpp

// find_picks, streaming. Two onset curves, each divided by its own running median and summed: the rise of the
// level above 1.5 kHz in dB (the pick noise) and the spectral flux of the log spectrum (a new note). A pick is a
// peak of the sum that is the highest within 25 ms and stands 2.5 above the running median (±300 ms).
// The medians look ahead, so a pick is known lagSamples() after it happened.
class PickFinder
{
public:
    PickFinder();
    ~PickFinder();

    void prepare(double sampleRate);   // allocates
    void reset();

    // Feeds samples [start, start + n) of the mid signal. Writes the sample index of every pick found
    // into picks (at most maxPicks) and returns how many.
    int process(const float* x, int64_t start, int n, int64_t* picks, int maxPicks);

    int lagSamples() const { return (2 * kmed + 1) * hop; }

private:
    void frame(int64_t i, int64_t* picks, int maxPicks, int& found);
    double median(const std::vector<double>& ring, int64_t from, int64_t to);

    static constexpr int hop = 64;
    static constexpr int fftSize = 1024;
    double fs = 48000.0;
    int back = 15, kmed = 225, peakWin = 18;
    double lo1 = 0.0, lo2 = 0.0, aHp = 0.0, frameSum = 0.0;

    std::vector<float> history;   // the last fftSize samples of x
    std::vector<double> le, rise, flux, odf, scratch, prevMag;
    int64_t ringMask = 0;
    std::vector<float> window, fftIn;
    std::vector<std::complex<float>> fftOut;
    std::unique_ptr<RealFft> fft;
};

// phase_drift_notes, streaming, for one take. Each overtone of the take drifts by its own small detune, so two
// takes in one speaker cancel at random, changing frequencies like real takes (no flanger). Phase-locked: every
// bin turns with its overtone peak. Each note gets a new drift field that starts at 0 just before its attack
// (the attack passes untouched) and an attack detune that settles over 40 ms. Notes are joined with 4 ms fades.
// Output is the input delayed by latencySamples().
class DriftStage
{
public:
    DriftStage();
    ~DriftStage();

    void prepare(double sampleRate);   // allocates
    void reset(uint64_t seed, double amount);

    // An attack at sample index s of this take (indices count from the last reset). Must be called before the
    // sample at s is processed.
    void attack(int64_t s, double amount);

    float process(float y);      // with drift
    float processDry(float y);   // the same delay, no drift (the original take)

    int latencySamples() const { return guard + n; }

private:
    struct Voice
    {
        bool active = false, first = false;
        int64_t a = 0, b = 0, t0 = 0;   // starts at a (fades in), ends at b (fades out), drift starts at t0
        std::vector<float> rate, burst;
    };

    void drawFields(Voice& v, double amount);
    double gain(const Voice& v, int64_t t) const;
    void frame(int64_t end);

    static constexpr int64_t open = INT64_MAX;
    static constexpr int maxVoices = 8;
    double fs = 48000.0, tau = 1920.0;
    int n = 2048, hop = 256, bins = 1025, fade = 192, guard = 416;
    double norm = 3.0, inverseScale = 1.0;
    Rng rng;
    int64_t count = 0;
    std::vector<float> input, acc, window, frameBuf, mag, kernel;
    int64_t inputMask = 0, accMask = 0;
    std::vector<std::complex<float>> spectrum;
    std::vector<int> peaks;
    std::vector<Voice> voices;
    std::unique_ptr<RealFft> fft;
};

} // namespace tp::detail
