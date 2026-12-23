#pragma once

// Doubles and halves the sample rate with almost no delay (a few samples, and less for the lows): two chains of
// all-pass filters whose sum is a steep low-pass at a quarter of the higher rate (a polyphase elliptic half-band
// filter; Valenzuela and Constantinides, 1983). Unlike Oversampler.h the phase is not linear. That does not matter
// for a distortion that is played once; in a delay's loop it would. Internal to tp_core.

#include <array>
#include <cmath>
#include <cstddef>

namespace tp::detail
{

// The all-pass coefficients. transition: the width of the band between pass and stop, as a part of the higher rate.
template <size_t count>
std::array<float, count> halfbandCoefficients(double transition)
{
    constexpr double halfTurn = 3.14159265358979323846;
    double k = std::tan((1.0 - 2.0 * transition) * halfTurn / 4.0);
    k *= k;
    const double kk = std::pow(1.0 - k * k, 0.25);
    const double e = 0.5 * (1.0 - kk) / (1.0 + kk), e4 = e * e * e * e;
    const double q = e * (1.0 + e4 * (2.0 + e4 * (15.0 + 150.0 * e4)));
    const double order = 2.0 * static_cast<double>(count) + 1.0;
    std::array<float, count> out {};
    for (size_t n = 0; n < count; ++n)
    {
        const double c = static_cast<double>(n + 1);
        double num = 0.0, den = 0.5;
        for (int i = 0; i < 8; ++i)
            num += (i % 2 == 0 ? 1.0 : -1.0) * std::pow(q, i * (i + 1)) * std::sin((2 * i + 1) * c * halfTurn / order);
        for (int i = 1; i < 8; ++i)
            den += (i % 2 == 0 ? 1.0 : -1.0) * std::pow(q, i * i) * std::cos(2 * i * c * halfTurn / order);
        const double w = std::pow(q, 0.25) * num / den, ww = w * w;
        const double x = std::sqrt((1.0 - ww * k) * (1.0 - ww / k)) / (1.0 + ww);
        out[n] = static_cast<float>((1.0 - x) / (1.0 + x));
    }
    return out;
}

// `lanes` signals side by side (so the compiler can work on them at once).
template <size_t count, size_t lanes>
struct Halfband
{
    using Frame = std::array<float, lanes>;
    std::array<float, count> c {};
    std::array<Frame, count> x1 {}, y1 {};

    void design(double transition) { c = halfbandCoefficients<count>(transition); }
    void clear()
    {
        x1 = {};
        y1 = {};
    }

    void up(const Frame& in, Frame& first, Frame& second)
    {
        first = in;
        second = in;
        for (size_t n = 0; n < count; ++n)
            allPass(n, n % 2 == 0 ? first : second);
    }
    void down(Frame first, Frame second, Frame& out)
    {
        for (size_t n = 0; n < count; ++n)
            allPass(n, n % 2 == 0 ? second : first);
        for (size_t l = 0; l < lanes; ++l)
            out[l] = 0.5f * (first[l] + second[l]);
    }

private:
    void allPass(size_t n, Frame& v)
    {
        auto& x = x1[n];
        auto& y = y1[n];
        for (size_t l = 0; l < lanes; ++l)
        {
            const float o = (v[l] - y[l]) * c[n] + x[l];
            x[l] = v[l];
            y[l] = o;
            v[l] = o;
        }
    }
};

} // namespace tp::detail
