#include "TestSignals.h"

#include "tp/DoublerEngine.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>
#include <cstdio>

using namespace tp::test;

namespace
{
constexpr double fs = 48000.0;

// Plucked notes every 250 ms: decaying harmonics plus a short noise burst for the pick.
Signal plucks(int length)
{
    Signal x(static_cast<size_t>(length), 0.0f);
    const auto burst = noise(length, 0.3f, 777);
    const double roots[] = { 82.4, 110.0, 98.0, 123.5 };
    const int spacing = static_cast<int>(0.25 * fs);
    for (int start = 0, note = 0; start < length; start += spacing, ++note)
    {
        const double f = roots[note % 4];
        for (int n = start; n < std::min(length, start + spacing); ++n)
        {
            const double t = (n - start) / fs;
            double v = 0.0;
            for (int h = 1; h <= 12; ++h)
                v += 0.3 / h * std::sin(2.0 * pi * f * h * t);
            v *= std::exp(-t / 0.15);
            if (n - start < static_cast<int>(0.002 * fs))
                v += burst[static_cast<size_t>(n)];
            x[static_cast<size_t>(n)] = static_cast<float>(v);
        }
    }
    return x;
}

struct Stereo
{
    Signal left, right;
};

Stereo run(tp::DoublerEngine& d, const Signal& in, int blockSize)
{
    Stereo out { Signal(in.size()), Signal(in.size()) };
    for (size_t start = 0; start < in.size(); start += static_cast<size_t>(blockSize))
    {
        const int n = static_cast<int>(std::min<size_t>(static_cast<size_t>(blockSize), in.size() - start));
        const float* i = in.data() + start;
        float* o[] = { out.left.data() + start, out.right.data() + start };
        d.process(&i, o, n);
    }
    return out;
}

double energy(const Signal& x)
{
    double e = 0.0;
    for (float v : x)
        e += static_cast<double>(v) * v;
    return e;
}
} // namespace

TEST_CASE("Doubler: safe before prepare() and with 0 channels")
{
    tp::DoublerEngine d;
    CHECK(d.latencySamples() == 12);

    Signal in(64, 0.5f), l(64, 0.25f), r(64, 0.25f);
    const float* i = in.data();
    float* o[] = { l.data(), r.data() };
    d.reset();
    d.process(&i, o, 64);
    CHECK(l[0] == 0.25f);   // does nothing

    d.prepare(fs, 64, 0);
    d.process(&i, o, 64);
    d.reset();
    CHECK(l[0] == 0.25f);
}

TEST_CASE("Doubler: with timing spread 0 the original is the input delayed by exactly 12 samples")
{
    tp::DoublerEngine d;
    d.prepare(fs, 64, 1);
    tp::DoublerParams p;
    p.timingMs = 0.0f;
    d.setParams(p);

    const auto in = plucks(static_cast<int>(fs));
    const auto out = run(d, in, 64);

    double worst = 0.0;
    for (size_t n = 12; n < in.size(); ++n)
        worst = std::max(worst, static_cast<double>(std::abs(out.left[n] - in[n - 12])));
    std::printf("  largest difference to the input delayed by 12: %.2g\n", worst);
    CHECK(worst < 1e-5);
}

TEST_CASE("Doubler: the same seed gives the same output at any block size (multiples of 32)")
{
    const auto in = plucks(static_cast<int>(fs));
    tp::DoublerParams p;
    p.takes = 4;

    tp::DoublerEngine a, b, c;
    a.prepare(fs, 64, 1);
    b.prepare(fs, 512, 1);
    c.prepare(fs, 64, 1);
    a.setParams(p);
    b.setParams(p);
    p.seed = 2;
    c.setParams(p);

    const auto outA = run(a, in, 64);
    const auto outB = run(b, in, 512);
    const auto outC = run(c, in, 64);
    CHECK(outA.left == outB.left);
    CHECK(outA.right == outB.right);
    CHECK(outA.right != outC.right);
}

TEST_CASE("Doubler: every take keeps its timing inside the range, and the copies move")
{
    const auto takes = GENERATE(2, 3, 4);
    tp::DoublerEngine d;
    d.prepare(fs, 32, 1);
    tp::DoublerParams p;
    p.takes = takes;
    d.setParams(p);

    const auto in = plucks(static_cast<int>(fs * 4));
    const double hiLimit = 12 + p.timingMs * 1e-3 * fs + 5e-3 * fs + 32;   // spread + band + one block of drift
    double lo[4] = { 1e9, 1e9, 1e9, 1e9 }, hi[4] = {};
    for (size_t start = 0; start < in.size(); start += 32)
    {
        const float* i = in.data() + start;
        float l[32], r[32];
        float* o[] = { l, r };
        d.process(&i, o, 32);
        for (int t = 0; t < takes; ++t)
        {
            lo[t] = std::min(lo[t], d.takeDelay(t));
            hi[t] = std::max(hi[t], d.takeDelay(t));
        }
    }
    for (int t = 0; t < takes; ++t)
    {
        std::printf("  %d takes, take %d: delay %.1f ... %.1f samples\n", takes, t + 1, lo[t], hi[t]);
        CHECK(lo[t] >= 11.0);
        CHECK(hi[t] <= hiLimit);
        CHECK(hi[t] - lo[t] > 1e-3 * fs);   // timing changes by more than 1 ms over the part
    }
}

TEST_CASE("Doubler: output power equals the input's in both speakers together")
{
    const auto takes = GENERATE(2, 3, 4);
    tp::DoublerEngine d;
    d.prepare(fs, 64, 1);
    tp::DoublerParams p;
    p.takes = takes;
    d.setParams(p);

    const auto in = plucks(static_cast<int>(fs * 4));
    const auto out = run(d, in, 64);
    REQUIRE(allFinite(out.left));
    REQUIRE(allFinite(out.right));

    // a mono input sent to both speakers has twice its power
    const double db = 10.0 * std::log10((energy(out.left) + energy(out.right)) / (2.0 * energy(in)));
    std::printf("  %d takes: power %+.2f dB\n", takes, db);
    CHECK(std::abs(db) < 1.5);
}
