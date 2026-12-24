#pragma once

// Reads a delay line between two samples with 8 points (a windowed sinc). Almost nothing is lost up to 12 kHz at
// 48 kHz, so a sound can go round a loop many times and keep its highs. Internal to tp_core.

#include "Simd.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>

namespace tp::detail
{

class SincTable
{
public:
    static constexpr int points = 8;
    static constexpr int phases = 256;

    static const SincTable& get()
    {
        static const SincTable table;
        return table;
    }

    // x[0] ... x[7] are samples in the order they were written; the result lies between x[3] (frac 0) and x[4] (frac 1).
    float read(const float* x, float frac) const
    {
        const float p = frac * phases;
        const int i = std::min(static_cast<int>(p), phases - 1);
        const float t = p - static_cast<float>(i);
        return dotBetween8(rows[static_cast<size_t>(i)].data(), rows[static_cast<size_t>(i) + 1].data(), t, x);
    }

    // What one read loses at a frequency (as a part of the sample rate), in dB (<= 0): the mean over all positions.
    double meanLossDb(double freq) const
    {
        double power = 0.0;
        for (int p = 0; p < phases; p += 16)
        {
            std::complex<double> sum = 0.0;
            for (int k = 0; k < points; ++k)
                sum += static_cast<double>(rows[static_cast<size_t>(p)][static_cast<size_t>(k)]) * std::polar(1.0, -2.0 * 3.14159265358979323846 * freq * k);
            power += std::norm(sum) * 16.0 / phases;
        }
        return std::min(0.0, 10.0 * std::log10(power));
    }

private:
    std::array<std::array<float, points>, phases + 1> rows {};

    SincTable()
    {
        const double pi = 3.14159265358979323846;
        auto bessel = [](double v)
        {
            double sum = 1.0, term = 1.0;
            for (int k = 1; k < 30; ++k)
            {
                term *= (v / (2.0 * k)) * (v / (2.0 * k));
                sum += term;
            }
            return sum;
        };
        constexpr double beta = 7.5;   // losses: below 0.005 dB up to 8 kHz, about 0.1 dB at 12 kHz (at 48 kHz)
        for (int p = 0; p <= phases; ++p)
        {
            const double frac = static_cast<double>(p) / phases;
            std::array<double, points> h {};
            for (int k = 0; k < points; ++k)
            {
                const double d = k - 3 - frac;   // distance from the wanted point
                const double sinc = std::abs(d) < 1e-9 ? 1.0 : std::sin(pi * d) / (pi * d);
                const double w = std::max(0.0, 1.0 - d * d / 16.0);
                h[static_cast<size_t>(k)] = sinc * bessel(beta * std::sqrt(w)) / bessel(beta);
            }
            // never louder than the input at any frequency: a loop that holds its sound for ever must not grow
            double top = 0.0;
            for (int f = 0; f <= 64; ++f)
            {
                std::complex<double> sum = 0.0;
                for (int k = 0; k < points; ++k)
                    sum += h[static_cast<size_t>(k)] * std::polar(1.0, -pi * f / 64.0 * k);
                top = std::max(top, std::abs(sum));
            }
            for (int k = 0; k < points; ++k)
                rows[static_cast<size_t>(p)][static_cast<size_t>(k)] = static_cast<float>(h[static_cast<size_t>(k)] / top);
        }
    }
};

} // namespace tp::detail
