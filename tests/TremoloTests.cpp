// The Tremolo against the formulas of PLAN.md 21.1. Every expected number comes from a formula.

#include "tp/TremoloEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

using tp::TremoloEngine;
using tp::TremoloParams;
namespace lfo = tp::lfo;

namespace
{
constexpr double fs = 48000.0;
constexpr double pi = 3.14159265358979323846;
using Signal = std::vector<float>;

struct Stereo
{
    Signal l, r;
};

// The engine over a whole signal, in blocks; transport.beats moves on with the song while it plays.
Stereo run(TremoloEngine& e, const Signal& l, const Signal& r, TremoloEngine::Transport t = {}, int block = 256,
           std::vector<float>* gains = nullptr)
{
    Stereo out { Signal(l.size()), Signal(r.size()) };
    for (size_t start = 0; start < l.size(); start += (size_t) block)
    {
        const int n = (int) std::min<size_t>((size_t) block, l.size() - start);
        const float* in[2] = { l.data() + start, r.data() + start };
        float* o[2] = { out.l.data() + start, out.r.data() + start };
        e.process(in, o, n, t);
        if (gains != nullptr)
            gains->push_back(e.gainNow(0));
        t.beats += n * t.bpm / 60.0 / fs;
    }
    return out;
}

Signal constant(int length, float v) { return Signal((size_t) length, v); }

Signal sine(double freq, int length, float amp = 0.5f)
{
    Signal x((size_t) length);
    for (int n = 0; n < length; ++n)
        x[(size_t) n] = amp * (float) std::sin(2.0 * pi * freq * n / fs);
    return x;
}

double rmsDb(const Signal& x, size_t from, size_t to)
{
    double s = 0.0;
    for (size_t i = from; i < to; ++i)
        s += (double) x[i] * x[i];
    return 10.0 * std::log10(std::max(s / (double) (to - from), 1e-30));
}

TremoloEngine make(const TremoloParams& p, int channels = 2)
{
    TremoloEngine e;
    e.setParams(p);
    e.prepare(fs, channels);
    return e;
}
} // namespace

TEST_CASE("LFO waves: tops, bottoms, edges and symmetry", "[tremolo]")
{
    CHECK(std::abs(lfo::wave(lfo::sine, 0.0, 0.0, 0.0) - 1.0) < 1e-12);
    CHECK(std::abs(lfo::wave(lfo::sine, 0.5, 0.0, 0.0)) < 1e-12);
    CHECK(std::abs(lfo::wave(lfo::sine, 3.5, 0.0, 0.0)) < 1e-12);   // every cycle the same
    CHECK(std::abs(lfo::wave(lfo::triangle, 0.25, 0.0, 0.0) - 0.5) < 1e-12);
    CHECK(lfo::wave(lfo::square, 0.1, 0.0, 0.0) == 1.0);
    CHECK(lfo::wave(lfo::square, 0.6, 0.0, 0.0) == 0.0);
    CHECK(std::abs(lfo::wave(lfo::rampDown, 0.25, 0.0, 0.0) - 0.75) < 1e-12);
    CHECK(std::abs(lfo::wave(lfo::rampUp, 0.25, 0.0, 0.0) - 0.25) < 1e-12);
    // Symmetry +1: the bottom moves from 0.5 to 0.95 of the cycle
    CHECK(std::abs(lfo::wave(lfo::sine, 0.95, 0.0, 1.0)) < 1e-12);
    CHECK(lfo::wave(lfo::sine, 0.5, 0.0, 1.0) > 0.1);

    // Smooth: no jump left anywhere in Square, the ramps and Random
    for (int shape : { lfo::square, lfo::rampUp, lfo::rampDown, lfo::random })
    {
        double biggest = 0.0, before = lfo::wave(shape, 0.0, 0.3, 0.0);
        for (int i = 1; i <= 40000; ++i)
        {
            const double now = lfo::wave(shape, i / 10000.0, 0.3, 0.0);
            biggest = std::max(biggest, std::abs(now - before));
            before = now;
        }
        CHECK(biggest < 0.01);
    }
    // Random: 0 ... 1, the same every time, and not the same in every cycle
    double lo = 1.0, hi = 0.0;
    for (int k = 0; k < 1000; ++k)
    {
        const double v = lfo::wave(lfo::random, k + 0.9, 0.5, 0.0);
        CHECK(v == lfo::wave(lfo::random, k + 0.9, 0.5, 0.0));
        lo = std::min(lo, v);
        hi = std::max(hi, v);
    }
    CHECK(lo >= 0.0);
    CHECK(hi <= 1.0);
    CHECK(hi - lo > 0.9);
}

TEST_CASE("Tremolo: depth 0 leaves the sound alone", "[tremolo]")
{
    const auto in = sine(440.0, 48000);
    for (int type : { TremoloParams::standard, TremoloParams::optical, TremoloParams::bias, TremoloParams::pan })
    {
        TremoloParams p;
        p.type = type;
        p.depth = 0.0f;
        auto e = make(p);
        const auto out = run(e, in, in);
        double worst = 0.0;
        for (size_t i = 0; i < in.size(); ++i)
            worst = std::max({ worst, std::abs((double) out.l[i] - in[i]), std::abs((double) out.r[i] - in[i]) });
        CHECK(worst < 1e-6);
    }
    // Harmonic at depth 0: the split adds up to an all-pass, so the level stays
    for (bool vintage : { true, false })
    {
        TremoloParams p;
        p.type = TremoloParams::harmonic;
        p.vintageSplit = vintage;
        p.depth = 0.0f;
        for (double f : { 100.0, 700.0, 5000.0 })
        {
            auto e = make(p);
            const auto x = sine(f, 48000);
            const auto out = run(e, x, x);
            CHECK(std::abs(rmsDb(out.l, 9600, 48000) - rmsDb(x, 9600, 48000)) < 0.05);
        }
    }
}

TEST_CASE("Tremolo Standard follows 1 - d(1 - w)", "[tremolo]")
{
    TremoloParams p;
    p.depth = 0.6f;
    p.rateHz = 2.0f;
    auto e = make(p);
    const auto in = constant(96000, 0.5f);
    const auto out = run(e, in, in);
    double worst = 0.0;
    for (size_t n = 480; n < in.size(); ++n)
    {
        const double expected = TremoloEngine::volume(TremoloParams::standard, 0.6, lfo::wave(lfo::sine, n * 2.0 / fs, 0.2, 0.0));
        worst = std::max(worst, std::abs(out.l[n] / 0.5 - expected));
    }
    CHECK(worst < 0.01);
    const auto [mn, mx] = std::minmax_element(out.l.begin() + 480, out.l.end());
    CHECK(std::abs(*mn / 0.5 - 0.4) < 0.005);
    CHECK(std::abs(*mx / 0.5 - 1.0) < 0.005);
}

TEST_CASE("Tremolo Bias has the same quietest point, in dB", "[tremolo]")
{
    CHECK(std::abs(TremoloEngine::volume(TremoloParams::bias, 0.75, 0.0) - 0.25) < 1e-12);
    CHECK(std::abs(TremoloEngine::volume(TremoloParams::bias, 0.75, 0.5) - 0.5) < 1e-12);   // half way in dB
    CHECK(std::abs(TremoloEngine::volume(TremoloParams::standard, 0.75, 0.5) - 0.625) < 1e-12);

    TremoloParams p;
    p.type = TremoloParams::bias;
    p.depth = 0.75f;
    p.rateHz = 2.0f;
    auto e = make(p);
    const auto in = constant(48000, 0.001f);   // quiet: no warmth
    const auto out = run(e, in, in);
    const auto mn = *std::min_element(out.l.begin() + 480, out.l.end());
    CHECK(std::abs(mn / 0.001 - 0.25) < 0.005);
}

TEST_CASE("Tremolo Sync sits on the song position", "[tremolo]")
{
    TremoloParams p;
    p.depth = 0.5f;
    p.syncBeats = 1.0;   // 1/4
    p.smooth = 0.0f;
    auto e = make(p);
    TremoloEngine::Transport t { 120.0, 0.25, true };
    const auto in = constant(48000, 0.5f);
    const auto out = run(e, in, in, t);
    double worst = 0.0;
    for (size_t n = 480; n < in.size(); ++n)
    {
        const double beats = 0.25 + n * 2.0 / fs;
        worst = std::max(worst, std::abs(out.l[n] / 0.5 - (1.0 - 0.5 * (1.0 - lfo::wave(lfo::sine, beats, 0.0, 0.0)))));
    }
    CHECK(worst < 0.01);

    // stopped: free running at the tempo's speed (2 Hz at 120 bpm)
    auto f = make(p);
    const auto stopped = run(f, in, in, { 120.0, 0.0, false });
    CHECK(std::abs(stopped.l[(size_t) (0.25 * fs)] / 0.5 - 0.5) < 0.01);   // half a cycle: the bottom
}

TEST_CASE("Tremolo Stereo phase 180: the sides take turns, Pan keeps the power", "[tremolo]")
{
    TremoloParams p;
    p.shape = lfo::triangle;
    p.depth = 1.0f;
    p.rateHz = 3.0f;
    p.stereoPhase = 0.5f;
    auto e = make(p);
    const auto in = constant(48000, 0.5f);
    const auto out = run(e, in, in);
    double worst = 0.0;
    for (size_t n = 480; n < in.size(); ++n)
        worst = std::max(worst, std::abs((out.l[n] + out.r[n]) / 0.5 - 1.0));
    CHECK(worst < 0.02);

    p.type = TremoloParams::pan;
    auto pan = make(p);
    const auto panned = run(pan, in, in);
    double power = 0.0, swing = 0.0;
    for (size_t n = 480; n < in.size(); ++n)
    {
        power = std::max(power, std::abs((panned.l[n] * panned.l[n] + panned.r[n] * panned.r[n]) / 0.25 - 2.0));
        swing = std::max(swing, std::abs((double) panned.l[n] - panned.r[n]));
    }
    CHECK(power < 0.03);
    CHECK(swing > 0.6);   // it really moves: all the way to one side is 0.5 * sqrt2

    auto mono = make(p, 1);   // a mono track: Pan works like Standard
    const auto m = run(mono, in, in);
    CHECK(*std::min_element(m.l.begin() + 480, m.l.end()) < 0.02);
}

TEST_CASE("Tremolo Harmonic: the lows and the highs take turns", "[tremolo]")
{
    for (bool vintage : { true, false })
        for (double phase : { 0.0, 0.5 })
        {
            TremoloParams p;
            p.type = TremoloParams::harmonic;
            p.vintageSplit = vintage;
            p.depth = 1.0f;
            p.rateHz = 0.1f;   // slow: the wave stays near its start for the 0.15 s measured
            p.phase = (float) phase;
            auto lowEngine = make(p), highEngine = make(p);
            const auto low = sine(100.0, 7200), high = sine(5000.0, 7200);
            const auto lowOut = run(lowEngine, low, low), highOut = run(highEngine, high, high);
            const double lowDb = rmsDb(lowOut.l, 2400, 7200) - rmsDb(low, 2400, 7200);
            const double highDb = rmsDb(highOut.l, 2400, 7200) - rmsDb(high, 2400, 7200);
            if (phase == 0.0)   // the top of the wave: the lows play, the highs are gone
            {
                CHECK(lowDb > -1.0);
                CHECK(highDb < -25.0);
            }
            else
            {
                CHECK(lowDb < -25.0);
                CHECK(highDb > -1.0);
            }
        }

    // Balance +100 %: the lows stay still, only the highs move
    TremoloParams p;
    p.type = TremoloParams::harmonic;
    p.depth = 1.0f;
    p.rateHz = 0.1f;
    p.phase = 0.5f;
    p.balance = 1.0f;
    auto e = make(p);
    const auto low = sine(100.0, 7200);
    const auto out = run(e, low, low);
    CHECK(rmsDb(out.l, 2400, 7200) - rmsDb(low, 2400, 7200) > -1.0);
}

TEST_CASE("Tremolo Optical: the volume drops faster than it comes back", "[tremolo]")
{
    TremoloParams p;
    p.type = TremoloParams::optical;
    p.shape = lfo::square;
    p.smooth = 0.0f;
    p.depth = 1.0f;
    p.rateHz = 2.0f;
    auto e = make(p);
    const auto in = constant(60000, 1.0f);
    const auto out = run(e, in, in);
    // 2 Hz square: it drops at 0.75 s and comes back at 1.0 s (the second cycle)
    auto crossing = [&](size_t from, bool falling, float level)
    {
        for (size_t n = from; n < out.l.size(); ++n)
            if (falling ? out.l[n] < level : out.l[n] > level)
                return (double) n;
        return 1e9;
    };
    const size_t dropAt = (size_t) (0.75 * fs) - 100, climbAt = (size_t) (1.0 * fs) - 100;
    const double fall = crossing(dropAt, true, 0.1f) - crossing(dropAt, true, 0.9f);
    const double climb = crossing(climbAt, false, 0.9f) - crossing(climbAt, false, 0.1f);
    CHECK(fall > 0.0);
    CHECK(climb > 5.0 * fall);
}

TEST_CASE("Tremolo Restart on pick and Rise", "[tremolo]")
{
    // two picks: at 0 s and at 0.5 s (1 Hz: the second lands on the bottom of the wave)
    Signal in = sine(1000.0, 48000);
    for (size_t n = 0; n < in.size(); ++n)
        if ((n > 4800 && n < 24000) || n > 28800)
            in[n] = 0.0f;
    auto gainAfterSecondPick = [&](bool restart)
    {
        TremoloParams p;
        p.depth = 0.8f;
        p.rateHz = 1.0f;
        p.restartOnPick = restart;
        auto e = make(p);
        std::vector<float> gains;
        run(e, in, in, {}, 64, &gains);
        return gains[(24000 + 960) / 64];   // 20 ms after the pick
    };
    CHECK(gainAfterSecondPick(true) > 0.97f);
    CHECK(gainAfterSecondPick(false) < 0.25f);

    // Rise: right after the pick the depth is still small; 0.25 s later (rise done) it is all there
    TremoloParams p;
    p.depth = 0.8f;
    p.rateHz = 0.25f;
    p.phase = 0.5f;   // at the bottom from the start
    p.riseMs = 200.0f;
    auto e = make(p);
    std::vector<float> gains;
    const auto picked = sine(1000.0, 24000);
    run(e, picked, picked, {}, 64, &gains);
    CHECK(gains[480 / 64] > 0.9f);
    CHECK(gains[14400 / 64] < 0.25f);
}

TEST_CASE("Tremolo Dynamics -> Depth: deeper when you play harder", "[tremolo]")
{
    TremoloParams p;
    p.depth = 0.8f;
    p.rateHz = 4.0f;
    p.envToDepth = 1.0f;
    auto quietEngine = make(p), loudEngine = make(p);
    std::vector<float> quietGains, loudGains;
    const auto quiet = sine(220.0, 48000, 0.001f), loud = sine(220.0, 48000, 0.9f);
    run(quietEngine, quiet, quiet, {}, 64, &quietGains);
    run(loudEngine, loud, loud, {}, 64, &loudGains);
    CHECK(*std::min_element(quietGains.begin() + 20, quietGains.end()) > 0.97f);
    CHECK(*std::min_element(loudGains.begin() + 20, loudGains.end()) < 0.3f);
}

TEST_CASE("Tremolo never clicks, even with a hard square", "[tremolo]")
{
    TremoloParams p;
    p.shape = lfo::square;
    p.smooth = 0.0f;
    p.depth = 1.0f;
    p.rateHz = 10.0f;
    auto e = make(p);
    const auto in = constant(48000, 1.0f);
    const auto out = run(e, in, in);
    double biggest = 0.0;
    for (size_t n = 1; n < out.l.size(); ++n)
        biggest = std::max(biggest, std::abs((double) out.l[n] - out.l[n - 1]));
    CHECK(biggest < 0.025);   // 1 ms smoothing at 48 kHz: at most about 2 % per sample
}
