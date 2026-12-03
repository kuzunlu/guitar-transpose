#include "TestSignals.h"

#include "tp/LiveEngine.h"
#include "tp/ToneMatch.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>
#include <complex>
#include <cstdio>

using namespace tp::test;

namespace
{
constexpr double fs = 48000.0;

double pickupDb(double f, double f0, double q)
{
    const double u = f / f0;
    return -10.0 * std::log10((1.0 - u * u) * (1.0 - u * u) + (u / q) * (u / q));
}

// A played guitar, like reference/synth.py: random notes and chords (E2 ... E5), plucked strings (overtones fall off
// as 1/k, high ones die sooner), then a pickup (a 2nd-order resonant low-pass at f0, resonance q) that stays where it
// is. `ratio` plays every note at that many times the frequency: a guitar that is really tuned down.
Signal guitar(double seconds, double f0, double q, double ratio = 1.0, uint32_t seed = 7)
{
    const int length = static_cast<int>(seconds * fs);
    Signal x(static_cast<size_t>(length), 0.0f);
    auto rnd = [&seed]() { seed = seed * 1664525u + 1013904223u; return static_cast<double>(seed >> 8) / 16777216.0; };
    for (double t0 = 0.05; t0 < seconds - 0.5; t0 += 0.3 + 0.9 * rnd())
    {
        const int voices = 1 + static_cast<int>(rnd() * 3.99);
        for (int v = 0; v < voices; ++v)
        {
            const double note0 = 82.41 * std::pow(2.0, std::floor(rnd() * 36.0) / 12.0);
            const double note = note0 * ratio;
            const double amp = 0.15 * (0.5 + rnd());
            const double phase0 = 2.0 * pi * rnd();
            const int start = static_cast<int>(t0 * fs);
            for (int k = 1; note0 * k < 18000.0; ++k)   // the same overtones whatever the ratio
            {
                const double fk = note * k;
                const double a = amp * std::abs(std::sin(k * pi * 0.18)) / k;
                const double tau = std::clamp(3.0 * std::pow(100.0 / note0 / k, 0.6), 0.05, 4.0);
                const double phase = phase0 * k * 7.31;
                const int len = std::min(length - start, static_cast<int>(5.0 * tau * fs));
                const std::complex<double> step = std::polar(std::exp(-1.0 / (tau * fs)), 2.0 * pi * fk / fs);
                std::complex<double> z = std::polar(a, phase);
                for (int n = 0; n < len; ++n, z *= step)
                    x[static_cast<size_t>(start + n)] += static_cast<float>(z.imag() * std::min(1.0, n / (0.002 * fs)));
            }
        }
    }
    // the pickup: analog 2nd-order low-pass, bilinear with the peak pre-warped
    const double K = 2.0 * fs, w = K * std::tan(pi * f0 / fs);
    const double d0 = K * K + w / q * K + w * w;
    const double b0 = w * w / d0, b1 = 2.0 * b0, b2 = b0, a1 = (2.0 * w * w - 2.0 * K * K) / d0, a2 = (K * K - w / q * K + w * w) / d0;
    double z1 = 0.0, z2 = 0.0;
    for (auto& v : x)
    {
        const double y = b0 * v + z1;
        z1 = b1 * v - a1 * y + z2;
        z2 = b2 * v - a2 * y;
        v = static_cast<float>(y);
    }
    return x;
}

// Long-term level in sixth-octave bands from 300 Hz to 10 kHz, with the average taken off (tone shape only).
std::vector<double> toneShape(const Signal& x)
{
    const int n = 4096;
    std::vector<double> shape;
    for (double fc = 300.0; fc <= 10000.0; fc *= std::pow(2.0, 1.0 / 6.0))
    {
        // band power: five Goertzel filters across the band, over the whole signal in Hann-windowed pieces
        double sum = 0.0;
        for (int j = -2; j <= 2; ++j)
        {
            const double f = fc * std::pow(2.0, j / 30.0);
            const double c = 2.0 * std::cos(2.0 * pi * f / fs);
            double total = 0.0;
            for (size_t start = 0; start + n <= x.size(); start += n)
            {
                double s1 = 0.0, s2 = 0.0;
                for (int i = 0; i < n; ++i)
                {
                    const double win = 0.5 - 0.5 * std::cos(2.0 * pi * i / n);
                    const double s0 = x[start + static_cast<size_t>(i)] * win + c * s1 - s2;
                    s2 = s1;
                    s1 = s0;
                }
                total += s1 * s1 + s2 * s2 - c * s1 * s2;
            }
            sum += total;
        }
        shape.push_back(10.0 * std::log10(sum + 1e-30));
    }
    double mean = 0.0;
    for (double v : shape)
        mean += v;
    mean /= static_cast<double>(shape.size());
    for (double& v : shape)
        v -= mean;
    return shape;
}

double shapeDistance(const std::vector<double>& a, const std::vector<double>& b)
{
    double sum = 0.0;
    for (size_t i = 0; i < a.size(); ++i)
        sum += std::abs(a[i] - b[i]);
    return sum / static_cast<double>(a.size());
}
} // namespace

TEST_CASE("Tone match: the EQ puts a moved pickup peak back")
{
    for (double semitones : { -1.0, -2.0, -4.0, 3.0 })
        for (double q : { 0.7, 1.5, 3.0 })
        {
            const double r = std::pow(2.0, semitones / 12.0), f0 = 3200.0;
            double worst = 0.0;
            for (double f = 50.0; f < 12000.0; f *= 1.05)
                worst = std::max(worst, std::abs(pickupDb(f, f0 * r, q) + tp::ToneMatch::responseDb(f, fs, r, 1.0, f0, q) - pickupDb(f, f0, q)));
            CAPTURE(semitones, q);
            const bool capped = std::abs(tp::ToneMatch::responseDb(f0, fs, r, 1.0, f0, q)) > 8.9;
            if (! capped)
                CHECK(worst < 0.5);
        }
    // no shift, or amount 0: flat. DC: 0 dB. Never more than 9 dB.
    for (double f : { 20.0, 1000.0, 5000.0, 15000.0 })
    {
        CHECK(std::abs(tp::ToneMatch::responseDb(f, fs, 1.0, 1.0, 3000.0, 2.0)) < 1e-6);
        CHECK(std::abs(tp::ToneMatch::responseDb(f, fs, 0.8, 0.0, 3000.0, 2.0)) < 1e-6);
    }
    CHECK(std::abs(tp::ToneMatch::responseDb(5.0, fs, 0.8, 1.0, 3000.0, 2.0)) < 0.01);
    for (double f = 20.0; f < 23000.0; f *= 1.02)
        CHECK(std::abs(tp::ToneMatch::responseDb(f, fs, 0.5, 1.0, 2500.0, 5.0)) <= tp::ToneMatch::maxGainDb + 0.3);
}

TEST_CASE("Tone match: Learn finds the pickup of a played guitar, then stops")
{
    struct Pickup { double f0, q; };
    const auto p = GENERATE(Pickup { 2800.0, 2.2 }, Pickup { 4500.0, 1.0 }, Pickup { 3500.0, 0.5 }, Pickup { 6000.0, 3.0 });
    const auto x = guitar(24.0, p.f0, p.q);

    tp::ToneLearner learner;
    learner.prepare(fs);
    learner.start();
    for (size_t start = 0; start < x.size(); start += 512)
    {
        const float* ptr = x.data() + start;
        learner.push(&ptr, 1, static_cast<int>(std::min<size_t>(512, x.size() - start)));
    }
    REQUIRE(learner.done());
    const auto r = learner.result();
    std::printf("  pickup %4.0f Hz, Q %.1f: learnt %4.0f Hz, Q %.2f\n", p.f0, p.q, r.pickupHz, r.resonance);
    CAPTURE(p.f0, p.q, r.pickupHz, r.resonance);
    CHECK(r.ok);
    if (p.q >= 1.0)   // a pickup with a peak: the peak is found
    {
        CHECK(std::abs(std::log(r.pickupHz / p.f0)) < std::log(1.12));
        CHECK(std::abs(std::log(r.resonance / p.q)) < std::log(1.35));
    }
    // What matters is the EQ it makes. (Without a peak, the pickup's slope and the strings' own fall-off look
    // alike; a slope moved by the shift is only a level change, so it does not matter there.)
    for (double semitones : { -2.0, -5.0 })
    {
        const double ratio = std::pow(2.0, semitones / 12.0);
        double sum = 0.0, worst = 0.0;
        std::vector<double> diff;
        for (double f = 400.0; f < 9000.0; f *= 1.05)
        {
            diff.push_back(tp::ToneMatch::responseDb(f, fs, ratio, 1.0, r.pickupHz, r.resonance)
                           - tp::ToneMatch::responseDb(f, fs, ratio, 1.0, p.f0, p.q));
            sum += diff.back();
        }
        for (double d : diff)
            worst = std::max(worst, std::abs(d - sum / static_cast<double>(diff.size())));
        CAPTURE(semitones, worst);
        CHECK(worst < 1.0);
    }

    // once done it does not listen any more: more audio changes nothing
    const float* ptr = x.data();
    learner.push(&ptr, 1, 48000);
    CHECK(learner.result().pickupHz == r.pickupHz);
}

TEST_CASE("Tone match: a shifted guitar comes closer to one that is really tuned down")
{
    for (double semitones : { -2.0, -4.0 })
    {
        const double ratio = std::pow(2.0, semitones / 12.0), f0 = 3000.0, q = 2.0;
        const auto played = guitar(12.0, f0, q);
        const auto real = guitar(12.0, f0, q, ratio);   // the same notes on a guitar tuned down: the pickup stays

        tp::LiveEngine engine;
        engine.setRatio(ratio);
        engine.prepare(fs, 256, 1);
        auto shifted = processMono(engine, played, 256);
        const double plain = shapeDistance(toneShape(shifted), toneShape(real));

        tp::ToneMatch tone;
        tone.prepare(fs, 1);
        tone.setParams(ratio, 1.0, f0, q);
        float* ptr = shifted.data();
        tone.process(&ptr, static_cast<int>(shifted.size()));
        const double matched = shapeDistance(toneShape(shifted), toneShape(real));

        std::printf("  %+3.0f st: tone shape off by %.2f dB, with Tone match %.2f dB\n", semitones, plain, matched);
        CHECK(matched < 0.65 * plain);
        CHECK(matched < 0.8);
        CHECK(allFinite(shifted));
    }
}
