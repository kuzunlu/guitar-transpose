#pragma once

// The K-weighting of ITU-R BS.1770 (loudness): a high shelf (+4 dB above about 1.7 kHz, the head) and a high-pass
// at about 38 Hz. The standard gives the coefficients at 48 kHz only; these are the analog prototypes that reproduce
// them (as in libebur128), bilinear with pre-warping, so every sample rate gets the same curve. Internal to tp_core.

#include "Biquad.h"

#include <cmath>

namespace tp::detail
{

struct KWeighting
{
    Biquad shelf, highPass;

    void prepare(double fs)
    {
        const double pi = 3.14159265358979323846;
        {
            const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
            const double K = std::tan(pi * f0 / fs);
            const double Vh = std::pow(10.0, G / 20.0), Vb = std::pow(Vh, 0.4996667741545416);
            const double a0 = 1.0 + K / Q + K * K;
            shelf.b0 = (Vh + Vb * K / Q + K * K) / a0;
            shelf.b1 = 2.0 * (K * K - Vh) / a0;
            shelf.b2 = (Vh - Vb * K / Q + K * K) / a0;
            shelf.a1 = 2.0 * (K * K - 1.0) / a0;
            shelf.a2 = (1.0 - K / Q + K * K) / a0;
        }
        {
            const double f0 = 38.13547087602444, Q = 0.5003270373238773;
            const double K = std::tan(pi * f0 / fs);
            const double a0 = 1.0 + K / Q + K * K;
            highPass.b0 = 1.0;
            highPass.b1 = -2.0;
            highPass.b2 = 1.0;
            highPass.a1 = 2.0 * (K * K - 1.0) / a0;
            highPass.a2 = (1.0 - K / Q + K * K) / a0;
        }
        clear();
    }
    void clear()
    {
        shelf.clear();
        highPass.clear();
    }
    float process(float x) { return highPass.process(shelf.process(x)); }
    double responseDb(double f, double fs) const { return shelf.responseDb(f, fs) + highPass.responseDb(f, fs); }
};

} // namespace tp::detail
