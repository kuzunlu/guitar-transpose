#include "TestSignals.h"

#include "tp/OfflineEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdio>

using namespace tp::test;

// The C++ Studio engine against the Python reference (sample by sample, and its scores on the synthetic guitar) is
// measured outside these tests, with tools/render; see PLAN.md 5.8.6.

namespace
{
constexpr double fs = 48000.0;

// A plucked note: a sharp start, then a few harmonics dying away.
Signal pluck(double f0, double start, double seconds)
{
    Signal x(static_cast<size_t>(seconds * fs), 0.0f);
    for (size_t i = static_cast<size_t>(start * fs); i < x.size(); ++i)
    {
        const double t = static_cast<double>(i) / fs - start;
        double v = 0.0;
        for (int k = 1; k <= 6; ++k)
            v += 0.3 / k * std::exp(-t * (0.8 + 0.4 * k)) * std::sin(2.0 * pi * f0 * k * t);
        x[i] = static_cast<float>(v * std::min(1.0, t / 0.001));
    }
    return x;
}

// Frequency of the strongest partial near f in x[from ... to), from the phase turn of a Hann-windowed DFT.
double frequencyNear(const Signal& x, size_t from, size_t to, double f)
{
    auto phaseAt = [&x](size_t a, size_t n, double freq)
    {
        double re = 0.0, im = 0.0;
        for (size_t i = 0; i < n; ++i)
        {
            const double w = 0.5 - 0.5 * std::cos(2.0 * pi * static_cast<double>(i) / static_cast<double>(n));
            re += x[a + i] * w * std::cos(2.0 * pi * freq * static_cast<double>(i) / fs);
            im -= x[a + i] * w * std::sin(2.0 * pi * freq * static_cast<double>(i) / fs);
        }
        return std::atan2(im, re);
    };
    const size_t n = 8192, step = (to - from - n) / 2;
    const double d = phaseAt(from + step, n, f) - phaseAt(from, n, f) - 2.0 * pi * f * static_cast<double>(step) / fs;
    const double wrapped = d - 2.0 * pi * std::round(d / (2.0 * pi));
    return f + wrapped * fs / (2.0 * pi * static_cast<double>(step));
}
} // namespace

TEST_CASE("Studio engine: in tune, and the attack stays where it was")
{
    for (double semitones : { -2.0, -5.0, 3.0 })
    {
        const double ratio = std::pow(2.0, semitones / 12.0);
        const auto in = pluck(110.0, 0.5, 2.5);
        const auto out = tp::OfflineEngine::render(in, fs, semitones);
        REQUIRE(out.size() == in.size());
        CHECK(allFinite(out));

        const double f = frequencyNear(out, 48000, 96000, 110.0 * ratio);
        const double cents = 1200.0 * std::log2(f / (110.0 * ratio));
        // the attack: where the output first reaches 10 % of its peak, against the input
        auto onset = [](const Signal& s)
        {
            float peak = 0.0f;
            for (float v : s)
                peak = std::max(peak, std::abs(v));
            size_t i = 0;
            while (i < s.size() && std::abs(s[i]) < 0.1f * peak)
                ++i;
            return static_cast<double>(i);
        };
        const double lateMs = (onset(out) - onset(in)) * 1000.0 / fs;
        std::printf("  %+3.0f st: pitch %+6.3f cents, attack %+5.2f ms against the original\n", semitones, cents, lateMs);
        CAPTURE(semitones);
        CHECK(std::abs(cents) < 0.5);
        CHECK(std::abs(lateMs) < 1.5);
    }
}

TEST_CASE("Studio engine: the same input always gives the same output, and it can be stopped")
{
    const auto in = pluck(146.8, 0.2, 1.5);
    const auto a = tp::OfflineEngine::render(in, fs, -2.0);
    const auto b = tp::OfflineEngine::render(in, fs, -2.0);
    CHECK(a == b);

    int calls = 0;
    const auto stopped = tp::OfflineEngine::render(in, fs, -2.0, [&calls](double) { return ++calls < 3; });
    CHECK(stopped.empty());

    CHECK(tp::OfflineEngine::render({}, fs, -2.0).empty());
    for (double rate : { 44100.0, 96000.0 })
    {
        const auto out = tp::OfflineEngine::render(Signal(static_cast<size_t>(rate), 0.0f), rate, -3.0);
        CHECK(out.size() == static_cast<size_t>(rate));
        CHECK(allFinite(out));
    }
}
