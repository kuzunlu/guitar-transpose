#include "TestSignals.h"

#include "DoublerStudio.h"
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
    const double hiLimit = 12 + p.timingMs * 1e-3 * fs + 10e-3 * fs + 32;   // spread + a matched splice's reach + one block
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

TEST_CASE("Doubler: a pick burst on a compressed lead starts a new take, a sustain does not")
{
    tp::DoublerEngine d;
    d.prepare(fs, 64, 1);
    tp::DoublerParams p;
    p.wanderCents = 0;
    d.setParams(p);
    Signal lead(96000);
    const auto scratch = noise(96000, 0.23f, 42);
    for (size_t i = 0; i < lead.size(); ++i)
    {
        double t = static_cast<double>(i) / fs;
        lead[i] = static_cast<float>(0.32 * std::tanh(3.5 * std::sin(2 * pi * 294 * t)));
        if (i < 48000 && i % 12000 < 64)
            lead[i] += scratch[i];
    }
    run(d, lead, 64);
    CHECK(d.pickCount() == 4);
    CHECK(std::abs(d.takeCents(1)) < 0.31 * p.pitchCents);
    d.reset();
    CHECK(d.pickCount() == 0);
}

TEST_CASE("Doubler: a new pick changes the copy even with timing and tuning locked")
{
    tp::DoublerEngine d;
    d.prepare(fs, 64, 1);
    tp::DoublerParams p;
    p.timingMs = p.pitchCents = p.wanderCents = p.levelDb = p.tone = 0.0f;
    d.setParams(p);
    const auto note = plucks(12000);
    auto x = note;
    x.resize(24000, 0.0f);
    x.insert(x.end(), note.begin(), note.end());
    const auto y = run(d, x, 64);
    double diff = 0.0;
    for (size_t i = 32; i < 12000; ++i)
    {
        const double v = y.right[i] - y.right[i + 24000];
        diff += v * v;
    }
    CHECK(diff > 0.05 * energy(y.right));
    p.decorr = 0;
    d.setParams(p);
    d.reset();
    const auto dry = run(d, x, 64);
    CHECK(std::abs(energy(dry.left) - energy(dry.right)) < 0.02 * energy(dry.left));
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

// ---------------------------------------------------------------- Studio mode

namespace
{
// The plucked part, then 1.5 s of silence, so everything played comes out despite the latency.
Signal studioPart(double seconds)
{
    auto x = plucks(static_cast<int>(fs * seconds));
    x.resize(x.size() + static_cast<size_t>(fs * 1.5), 0.0f);
    return x;
}

tp::DoublerParams studioParams()
{
    tp::DoublerParams p;
    p.studio = true;
    return p;
}
} // namespace

TEST_CASE("Doubler Studio: with no spread, every take is the input delayed by exactly the reported latency")
{
    tp::DoublerEngine d;
    d.prepare(fs, 64, 1);
    auto p = studioParams();
    p.timingMs = p.pitchCents = p.wanderCents = p.levelDb = p.tone = p.decorr = 0.0f;
    d.setParams(p);
    const int latency = d.latencySamples();
    std::printf("  Studio latency: %d samples (%.0f ms)\n", latency, 1000.0 * latency / fs);
    CHECK(d.latencySamples(false) == 12);

    const auto in = studioPart(4.0);
    const auto out = run(d, in, 64);

    double worstL = 0.0, worstR = 0.0;
    for (size_t n = static_cast<size_t>(latency) + 4800; n < in.size(); ++n)
    {
        worstL = std::max(worstL, static_cast<double>(std::abs(out.left[n] - in[n - static_cast<size_t>(latency)])));
        worstR = std::max(worstR, static_cast<double>(std::abs(out.right[n] - in[n - static_cast<size_t>(latency)])));
    }
    std::printf("  largest difference: original %.2g, copy %.2g\n", worstL, worstR);
    CHECK(worstL < 1e-5);
    CHECK(worstR < 1e-4);   // the copy goes through the drift STFT (with no drift)
}

// Karplus-Strong strings every 250 ms, noise from the LCG of TestSignals.h, so the Python reference can make
// exactly the same signal. 4 s of notes, then 1.5 s of silence.
Signal ksPlucks()
{
    uint32_t seed = 4242;
    auto lcg = [&seed]
    {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<double>(seed >> 8) / 8388608.0 - 1.0;
    };
    const int n = static_cast<int>(fs * 4), spacing = static_cast<int>(0.25 * fs);
    const double roots[] = { 82.4, 110.0, 98.0, 123.5 };
    Signal x(static_cast<size_t>(n + static_cast<int>(fs * 1.5)), 0.0f);
    for (int start = 0, note = 0; start < n; start += spacing, ++note)
    {
        const auto period = static_cast<size_t>(std::lround(fs / roots[note % 4]));
        std::vector<double> line(period);
        for (auto& v : line)
            v = 0.5 * lcg();
        double prev = 0.0;
        for (int i = start; i < std::min(n, start + spacing); ++i)
        {
            const auto j = static_cast<size_t>(i - start) % period;
            const double v = line[j];
            line[j] = 0.996 * 0.5 * (v + prev);
            prev = v;
            x[static_cast<size_t>(i)] = static_cast<float>(v);
        }
    }
    return x;
}

TEST_CASE("Doubler Studio: the pick finder finds what reference/tp_double_studio.py finds")
{
    // Python find_picks on the same signal. The old detector found three more in the sustains and tail.
    const std::vector<int64_t> expected { 64, 12032, 24064, 36032, 48064, 60032, 72064, 84032, 96064,
                                          108032, 120064, 132032, 144064, 156032, 168064, 180032 };
    const auto x = ksPlucks();
    tp::detail::PickFinder finder;
    finder.prepare(fs);
    std::vector<int64_t> found;
    for (size_t start = 0; start < x.size(); start += 64)
    {
        int64_t picks[8];
        const int n = static_cast<int>(std::min<size_t>(64, x.size() - start));
        const int count = finder.process(x.data() + start, static_cast<int64_t>(start), n, picks, 8);
        found.insert(found.end(), picks, picks + count);
    }
    std::printf("  picks found: %d, reference: %d\n", static_cast<int>(found.size()), static_cast<int>(expected.size()));
    REQUIRE(found.size() == expected.size());
    REQUIRE(found.size() == 16);
    for (size_t i = 0; i < found.size(); ++i)
    {
        CHECK(found[i] == expected[i]);
        CHECK(std::abs(found[i] - 12000 * static_cast<int64_t>(i)) <= 64);
    }

    tp::DoublerEngine d;   // the engine counts the same picks when they reach the output
    d.prepare(fs, 64, 1);
    d.setParams(studioParams());
    run(d, x, 64);
    CHECK(d.pickCount() == static_cast<int64_t>(expected.size()));
}

TEST_CASE("Doubler Studio: takes land early and late around the grid, the original too")
{
    tp::DoublerEngine d;
    d.prepare(fs, 32, 1);
    auto p = studioParams();
    p.takes = 4;
    d.setParams(p);

    const auto in = studioPart(6.0);
    const double limit = p.timingMs * 1e-3 * fs + 5e-3 * fs + 32;   // spread + band + one block of drift
    double lo[4] = { 1e9, 1e9, 1e9, 1e9 }, hi[4] = { -1e9, -1e9, -1e9, -1e9 };
    for (size_t start = 0; start < in.size(); start += 32)
    {
        const float* i = in.data() + start;
        float l[32], r[32];
        float* o[] = { l, r };
        d.process(&i, o, 32);
        for (int t = 0; t < 4; ++t)
        {
            lo[t] = std::min(lo[t], d.takeLate(t));
            hi[t] = std::max(hi[t], d.takeLate(t));
        }
    }
    for (int t = 0; t < 4; ++t)
    {
        std::printf("  take %d: %+.1f ... %+.1f ms against the grid\n", t + 1, 1000.0 * lo[t] / fs, 1000.0 * hi[t] / fs);
        CHECK(lo[t] < -1e-3 * fs);   // more than 1 ms early at some point
        CHECK(hi[t] > 1e-3 * fs);    // and more than 1 ms late
        CHECK(lo[t] >= -limit);
        CHECK(hi[t] <= limit);
    }
}

TEST_CASE("Doubler Studio: output power equals the input's, same output at any block size")
{
    const auto takes = GENERATE(2, 3, 4);
    const auto in = studioPart(4.0);
    auto p = studioParams();
    p.takes = takes;

    tp::DoublerEngine a, b;
    a.prepare(fs, 64, 1);
    b.prepare(fs, 512, 1);
    a.setParams(p);
    b.setParams(p);
    const auto outA = run(a, in, 64);
    const auto outB = run(b, in, 512);
    REQUIRE(allFinite(outA.left));
    REQUIRE(allFinite(outA.right));
    CHECK(outA.left == outB.left);
    CHECK(outA.right == outB.right);

    const double db = 10.0 * std::log10((energy(outA.left) + energy(outA.right)) / (2.0 * energy(in)));
    std::printf("  Studio %d takes: power %+.2f dB\n", takes, db);
    CHECK(std::abs(db) < 1.5);
}
