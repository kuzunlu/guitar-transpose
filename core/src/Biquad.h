#pragma once

// Second-order filters (RBJ "Audio EQ Cookbook"). Internal to tp_core.

#include <cmath>
#include <complex>

namespace tp::detail
{

struct Biquad
{
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
    double z1 = 0.0, z2 = 0.0;

    float process(float x)
    {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return static_cast<float>(y);
    }
    void clear() { z1 = z2 = 0.0; }

    // Magnitude response in dB at a frequency.
    double responseDb(double freq, double fs) const
    {
        const double w = 2.0 * 3.14159265358979323846 * freq / fs;
        const std::complex<double> z1c = std::polar(1.0, -w), z2c = std::polar(1.0, -2.0 * w);
        const auto h = (b0 + b1 * z1c + b2 * z2c) / (1.0 + a1 * z1c + a2 * z2c);
        return 20.0 * std::log10(std::max(std::abs(h), 1e-12));
    }

    enum Type { peak, lowShelf, highShelf, notch, lowPass, highPass, bandPass, allPass };

    // gainDb is used by peak and the shelves. Shelves use q as the cookbook's Q (0.7071 = no bump).
    void design(int type, double freq, double gainDb, double q, double fs)
    {
        const double pi = 3.14159265358979323846;
        freq = std::fmin(std::fmax(freq, 5.0), 0.49 * fs);
        q = std::fmax(q, 0.025);
        const double A = std::pow(10.0, gainDb / 40.0);
        const double w = 2.0 * pi * freq / fs;
        const double cw = std::cos(w), sw = std::sin(w);
        const double alpha = sw / (2.0 * q);
        double c0, c1, c2, d0, d1, d2;
        switch (type)
        {
            case lowShelf:
            {
                const double s = 2.0 * std::sqrt(A) * alpha;
                c0 = A * ((A + 1) - (A - 1) * cw + s);
                c1 = 2 * A * ((A - 1) - (A + 1) * cw);
                c2 = A * ((A + 1) - (A - 1) * cw - s);
                d0 = (A + 1) + (A - 1) * cw + s;
                d1 = -2 * ((A - 1) + (A + 1) * cw);
                d2 = (A + 1) + (A - 1) * cw - s;
                break;
            }
            case highShelf:
            {
                const double s = 2.0 * std::sqrt(A) * alpha;
                c0 = A * ((A + 1) + (A - 1) * cw + s);
                c1 = -2 * A * ((A - 1) + (A + 1) * cw);
                c2 = A * ((A + 1) + (A - 1) * cw - s);
                d0 = (A + 1) - (A - 1) * cw + s;
                d1 = 2 * ((A - 1) - (A + 1) * cw);
                d2 = (A + 1) - (A - 1) * cw - s;
                break;
            }
            case notch:
                c0 = 1; c1 = -2 * cw; c2 = 1;
                d0 = 1 + alpha; d1 = -2 * cw; d2 = 1 - alpha;
                break;
            case lowPass:
                c0 = (1 - cw) / 2; c1 = 1 - cw; c2 = (1 - cw) / 2;
                d0 = 1 + alpha; d1 = -2 * cw; d2 = 1 - alpha;
                break;
            case highPass:
                c0 = (1 + cw) / 2; c1 = -(1 + cw); c2 = (1 + cw) / 2;
                d0 = 1 + alpha; d1 = -2 * cw; d2 = 1 - alpha;
                break;
            case bandPass:   // 0 dB at the centre
                c0 = alpha; c1 = 0; c2 = -alpha;
                d0 = 1 + alpha; d1 = -2 * cw; d2 = 1 - alpha;
                break;
            case allPass:
                c0 = 1 - alpha; c1 = -2 * cw; c2 = 1 + alpha;
                d0 = 1 + alpha; d1 = -2 * cw; d2 = 1 - alpha;
                break;
            default:   // peak
                c0 = 1 + alpha * A; c1 = -2 * cw; c2 = 1 - alpha * A;
                d0 = 1 + alpha / A; d1 = -2 * cw; d2 = 1 - alpha / A;
                break;
        }
        b0 = c0 / d0; b1 = c1 / d0; b2 = c2 / d0;
        a1 = d1 / d0; a2 = d2 / d0;
    }
};

} // namespace tp::detail
