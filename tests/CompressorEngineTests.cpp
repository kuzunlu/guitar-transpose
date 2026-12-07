// The compressor against the formulas of PLAN 19.2 (tests 1-10 and 12 of PLAN 19.4). Every expected number comes
// from a formula, never from a recording of the engine's own output.

#include "tp/CompressorEngine.h"

#include "Biquad.h"
#include "KWeighting.h"
#include "Oversampler.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdio>
#include <random>
#include <vector>

using tp::CompressorBand;
using tp::CompressorEngine;
using tp::CompressorParams;

namespace
{
constexpr double pi = 3.14159265358979323846;
using Signal = std::vector<float>;

double db(double gain) { return 20.0 * std::log10(std::max(std::abs(gain), 1e-30)); }
double fromDb(double d) { return std::pow(10.0, d / 20.0); }

struct Stereo
{
    Signal l, r;
};

// The engine over a whole signal, in blocks of `block` samples.
Stereo run(CompressorEngine& e, const Signal& l, const Signal& r, int block = 256, const Signal* scl = nullptr, const Signal* scr = nullptr)
{
    Stereo out { Signal(l.size()), Signal(r.size()) };
    const int n = static_cast<int>(l.size());
    for (int i = 0; i < n; i += block)
    {
        const int len = std::min(block, n - i);
        const float* in[2] { l.data() + i, r.data() + i };
        float* o[2] { out.l.data() + i, out.r.data() + i };
        const float* sc[2] { scl != nullptr ? scl->data() + i : nullptr, scr != nullptr ? scr->data() + i : nullptr };
        e.process(in, o, len, scl != nullptr ? sc : nullptr, scl != nullptr ? (scr != nullptr ? 2 : 1) : 0);
    }
    return out;
}

CompressorEngine make(const CompressorParams& p, double fs = 48000.0, int os = 1, double maxLookahead = 0.0, int channels = 2)
{
    CompressorEngine e;
    e.prepare(fs, 256, channels, maxLookahead, os);
    e.setParams(p);
    return e;
}

// A square wave of amplitude a: |x| and x^2 are constant, so every detector reads exactly 20 log10 a.
void square(Signal& x, size_t from, size_t to, double a, int halfPeriod = 24)
{
    for (size_t i = from; i < to && i < x.size(); ++i)
        x[i] = static_cast<float>((i / static_cast<size_t>(halfPeriod)) % 2 == 0 ? a : -a);
}

void sine(Signal& x, size_t from, size_t to, double a, double f, double fs)
{
    for (size_t i = from; i < to && i < x.size(); ++i)
        x[i] = static_cast<float>(a * std::sin(2.0 * pi * f * static_cast<double>(i) / fs));
}

double peak(const Signal& x, size_t from, size_t to)
{
    double m = 0.0;
    for (size_t i = from; i < to && i < x.size(); ++i)
        m = std::max(m, static_cast<double>(std::abs(x[i])));
    return m;
}

double rms(const Signal& x, size_t from, size_t to)
{
    double s = 0.0;
    for (size_t i = from; i < to; ++i)
        s += static_cast<double>(x[i]) * x[i];
    return std::sqrt(s / static_cast<double>(to - from));
}

// The slope of ln(y) against the sample index over [from, to) (least squares): -1 / (time constant in samples).
double logSlope(const std::vector<double>& y, size_t from, size_t to)
{
    double sx = 0, sy = 0, sxx = 0, sxy = 0, n = 0;
    for (size_t i = from; i < to; ++i)
    {
        if (y[i] <= 0.0)
            continue;
        const double t = static_cast<double>(i), v = std::log(y[i]);
        sx += t, sy += v, sxx += t * t, sxy += t * v, n += 1;
    }
    return (n * sxy - sx * sy) / (n * sxx - sx * sx);
}

// The first (fractional) sample where y crosses `level` going in the direction of `rising`.
double crossing(const std::vector<double>& y, size_t from, double level, bool rising)
{
    for (size_t i = from + 1; i < y.size(); ++i)
        if (rising ? (y[i - 1] < level && y[i] >= level) : (y[i - 1] > level && y[i] <= level))
            return static_cast<double>(i - 1) + (level - y[i - 1]) / (y[i] - y[i - 1]);
    return -1.0;
}

CompressorParams base(int style)
{
    CompressorParams p;
    p.style = style;
    p.thresholdDb = -20.0f;
    p.ratio = 4.0f;
    p.kneeDb = 0.0f;
    p.rangeDb = 60.0f;
    p.attackMs = 1.0f;
    p.releaseMs = 50.0f;
    return p;
}

// Goertzel power at f (Hann window) over x[from, from + n).
double tone(const Signal& x, size_t from, size_t n, double f, double fs)
{
    std::complex<double> acc = 0.0;
    double wsum = 0.0;
    for (size_t i = 0; i < n; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos(2.0 * pi * static_cast<double>(i) / static_cast<double>(n));
        acc += w * static_cast<double>(x[from + i]) * std::polar(1.0, -2.0 * pi * f * static_cast<double>(i) / fs);
        wsum += w;
    }
    return std::abs(acc) * 2.0 / wsum;   // the amplitude of a sine at f
}
} // namespace

// ------------------------------------------------------------------------------------------------ 1. curves

TEST_CASE("Compressor: every style's steady curve is the formula, feedback styles too", "[compressor]")
{
    const double fs = 48000.0;
    const double levels[] = { -70, -50, -40, -32, -26, -22, -19, -16, -13, -10, -7, -4, -1, 2, 5 };
    const size_t segment = 7200;   // 0.15 s per level, levels rising
    double worst = 0.0;
    for (int style = 0; style < CompressorParams::styleCount; ++style)
    {
        if (style == CompressorParams::multiband)
            continue;   // its own test below
        for (float T : { -30.0f, -12.0f })
            for (float R : { 1.5f, 4.0f, CompressorParams::infinity })
                for (float W : { 0.0f, 6.0f, 24.0f })
                    for (float range : { 60.0f, 12.0f })
                        for (float upRatio : { 1.0f, 3.0f })
                    {
                        auto p = base(style);
                        p.thresholdDb = T;
                        p.ratio = R;
                        p.kneeDb = W;
                        p.rangeDb = range;
                        p.upRatio = upRatio;
                        p.upThresholdDb = T - 25.0f;
                        p.attackMs = 0.5f;
                        p.releaseMs = 1.0f;   // the first change from rest lifts (Upward, Expander): a release
                        auto e = make(p, fs);
                        Signal x(segment * std::size(levels));
                        for (size_t k = 0; k < std::size(levels); ++k)
                            square(x, k * segment, (k + 1) * segment, fromDb(levels[k]));
                        const auto y = run(e, x, x);
                        for (size_t k = 0; k < std::size(levels); ++k)
                        {
                            const size_t end = (k + 1) * segment;
                            const double got = db(peak(y.l, end - 240, end) / fromDb(levels[k]));
                            const double want = CompressorEngine::staticCurve(p, levels[k]) - levels[k];
                            worst = std::max(worst, std::abs(got - want));
                            if (std::abs(got - want) > 0.001)
                            {
                                UNSCOPED_INFO(CompressorEngine::styleName(style) << " T " << T << " R " << R << " W " << W << " range "
                                                                               << range << " up " << upRatio << " level " << levels[k]
                                                                               << ": got " << got << " dB, want " << want);
                                CHECK(std::abs(got - want) <= 0.001);
                            }
                            CHECK(peak(y.r, end - 240, end) == peak(y.l, end - 240, end));
                        }
                    }
    }
    std::printf("steady curves: worst error %.6f dB\n", worst);
}

TEST_CASE("Compressor: the curves are C1 inside Range, and Range is a hard limit", "[compressor]")
{
    for (int style = 0; style < CompressorParams::styleCount; ++style)
        for (float W : { 1.0f, 6.0f, 72.0f })
            for (float R : { 1.2f, 4.0f, 20.0f, CompressorParams::infinity })
            {
                if (style == CompressorParams::expander && R == CompressorParams::infinity)
                    continue;   // a gate: a step on purpose
                auto p = base(style);
                p.kneeDb = W;
                p.ratio = R;
                p.rangeDb = 60.0f;
                p.upRatio = 2.0f;
                p.upThresholdDb = -60.0f;
                const double h = 1e-3;
                double worstCurv = 0.0;
                for (double x = -90.0; x < 10.0; x += 0.0137)
                {
                    const double f0 = CompressorEngine::staticCurve(p, x - h), f1 = CompressorEngine::staticCurve(p, x),
                                 f2 = CompressorEngine::staticCurve(p, x + h);
                    if (std::abs(f1 - x) >= 59.9 || std::abs(f0 - (x - h)) >= 59.9 || std::abs(f2 - (x + h)) >= 59.9)
                        continue;   // at the Range limit: a corner on purpose
                    worstCurv = std::max(worstCurv, std::abs(f2 - 2.0 * f1 + f0) / (h * h));
                    // the curve never falls (more in, never less out), except an expander's way down
                    CHECK(f2 >= f0 - 1e-9);
                }
                // bounded curvature means no jump in the slope. The Upward stage bends what the style lets out, so
                // after the expander's slope R its knee is R^2 times sharper: ((1 - 1/2) R^2 + R) / W at most;
                // the others: two knees of 1 / W at most, plus the Upward stage's 1/2 / W.
                const double bound = style == CompressorParams::expander ? (0.5 * (double) R * R + R) / W + 1.0
                                                                         : 3.0 / W + 1.0;
                CHECK(worstCurv <= bound * 1.01);
            }

    auto p = base(CompressorParams::clean);
    p.ratio = CompressorParams::infinity;
    p.rangeDb = 10.0f;
    for (double x = -40.0; x < 20.0; x += 0.5)
        CHECK(CompressorEngine::staticCurve(p, x) - x >= -10.0 - 1e-12);
    p.style = CompressorParams::upward;
    for (double x = -150.0; x < 0.0; x += 0.5)
        CHECK(CompressorEngine::staticCurve(p, x) - x <= 10.0 + 1e-12);
}

TEST_CASE("Compressor: hand-worked curve values", "[compressor]")
{
    auto p = base(CompressorParams::clean);   // T -20, R 4, hard knee
    CHECK(std::abs(CompressorEngine::staticCurve(p, 0.0) - (-15.0)) < 1e-12);    // 20 dB over -> 5 dB over
    CHECK(std::abs(CompressorEngine::staticCurve(p, -30.0) - (-30.0)) < 1e-12);
    p.kneeDb = 10.0f;   // at T the knee gives (r - 1) (W/2)^2 / 2W = -0.75 * 25 / 20
    CHECK(std::abs(CompressorEngine::staticCurve(p, -20.0) - (-20.0 - 0.9375)) < 1e-12);
    p.style = CompressorParams::upward;
    p.kneeDb = 0.0f;
    CHECK(std::abs(CompressorEngine::staticCurve(p, -40.0) - (-25.0)) < 1e-12);   // 20 under -> 5 under
    p.style = CompressorParams::expander;
    p.ratio = 2.0f;
    CHECK(std::abs(CompressorEngine::staticCurve(p, -30.0) - (-40.0)) < 1e-12);   // 10 under -> 20 under
    p.style = CompressorParams::variMu;
    p.kneeDb = 0.0f;   // ratio 2, w = 3: at T the gain is -(1 - r) w ln 2
    CHECK(std::abs(CompressorEngine::staticCurve(p, -20.0) - (-20.0 - 0.5 * 3.0 * std::log(2.0))) < 1e-12);
    p.style = CompressorParams::clean;
    p.ratio = 4.0f;
    p.upRatio = 3.0f;
    p.upThresholdDb = -50.0f;   // 20 under the Upward threshold at ratio 3: lifted by 20 (1 - 1/3)
    CHECK(std::abs(CompressorEngine::staticCurve(p, -70.0) - (-70.0 + 40.0 / 3.0)) < 1e-12);
    CHECK(std::abs(CompressorEngine::staticCurve(p, 0.0) - (-15.0)) < 1e-12);   // the loud part is still 4:1
    CHECK(std::abs(CompressorEngine::staticCurve(p, -35.0) - (-35.0)) < 1e-12);  // in between: untouched
    p.upRatio = 1.0f;
    p.style = CompressorParams::clean;
    p.ratio = 4.0f;
    p.autoGain = CompressorParams::autoGainStatic;
    CHECK(std::abs(CompressorEngine::autoGainDb(p) - 7.5) < 1e-4);   // hard knee: half of the 15 dB at 0 dBFS
    p.kneeDb = 10.0f;   // the mean over -25 ... 0: (knee -12.5, straight part -140.625) / 25
    CHECK(std::abs(CompressorEngine::autoGainDb(p) - 6.125) < 1e-4);
    p.kneeDb = 0.0f;
}

// ------------------------------------------------------------------------------------------------ 2. times

namespace
{
// The gain (dB) of every sample, from a DC input (the output over the input).
std::vector<double> gains(const Stereo& y, const Signal& x, int latency)
{
    std::vector<double> g(x.size(), 0.0);
    for (size_t i = static_cast<size_t>(latency); i < x.size(); ++i)
        g[i - static_cast<size_t>(latency)] = db(y.l[i] / x[i - static_cast<size_t>(latency)]);
    return g;
}
} // namespace

TEST_CASE("Compressor: attack and release are the 63.2 % times, at every rate and oversampling", "[compressor]")
{
    for (double fs : { 44100.0, 48000.0, 96000.0, 192000.0 })
        for (int os : { 1, 4, 32 })
        {
            if (fs * os > 1.6e6)
                continue;
            for (float attack : { 2.0f, 10.0f, 50.0f })
            {
                const float release = attack * 8.0f;
                auto p = base(CompressorParams::bus);
                p.kneeDb = 0.0f;   // Bus has at least 6: still a hard limit far from the knee
                p.thresholdDb = -30.0f;
                p.ratio = CompressorParams::infinity;
                p.attackMs = attack;
                p.releaseMs = release;
                auto e = make(p, fs, os);
                const int lat = e.latencySamples();
                const size_t on = static_cast<size_t>(0.05 * fs), off = on + static_cast<size_t>(0.6 * fs);
                Signal x(off + static_cast<size_t>(1.2 * fs), static_cast<float>(fromDb(-60.0)));
                for (size_t i = on; i < off; ++i)
                    x[i] = 1.0f;   // DC at 0 dBFS: the target is 30 dB of reduction
                const auto y = run(e, x, x);
                auto g = gains(y, x, lat);
                // attack: reduction(t) = 30 (1 - e^-t/T): ln(30 - reduction) falls with slope -1 / T
                std::vector<double> rest(g.size(), 0.0), left(g.size(), 0.0);
                for (size_t i = 0; i < g.size(); ++i)
                {
                    rest[i] = 30.0 + g[i];   // 30 dB minus the reduction so far
                    left[i] = -g[i];         // the reduction still there
                }
                const size_t a0 = on + static_cast<size_t>(attack * 1e-3 * fs * 0.5), a1 = on + static_cast<size_t>(attack * 1e-3 * fs * 3.0);
                const double tA = -1.0 / logSlope(rest, a0, a1) / fs * 1000.0;
                const size_t r0 = off + static_cast<size_t>(release * 1e-3 * fs * 0.5), r1 = off + static_cast<size_t>(release * 1e-3 * fs * 3.0);
                const double tR = -1.0 / logSlope(left, r0, r1) / fs * 1000.0;
                // and the 63.2 % crossing itself, from the step
                const double c = crossing(g, on, -30.0 * (1.0 - std::exp(-1.0)), false);
                const double tC = (c - static_cast<double>(on)) / fs * 1000.0;
                INFO("fs " << fs << " os " << os << " attack " << attack << ": " << tA << " / " << tC << " ms, release " << tR);
                CHECK(std::abs(tA / attack - 1.0) < 0.005);
                CHECK(std::abs(tR / release - 1.0) < 0.005);
                if (os == 1)   // oversampled, the filters smear the step itself by a fraction of a ms
                    CHECK(std::abs(tC - attack) < 0.01 * attack + 1000.0 / fs);
            }
        }
}

TEST_CASE("Compressor: hold keeps the gain, then the release starts", "[compressor]")
{
    const double fs = 48000.0;
    for (float holdMs : { 0.0f, 20.0f, 130.0f })
        for (int style : { (int) CompressorParams::bus, (int) CompressorParams::classic, (int) CompressorParams::versatile })
        {
            auto p = base(style);
            p.kneeDb = 0.0f;
            p.holdMs = holdMs;
            p.attackMs = 0.1f;
            auto e = make(p, fs);
            const size_t off = 24000;
            Signal x(off + 24000, 0.001f);
            for (size_t i = 0; i < off; ++i)
                x[i] = 1.0f;
            const auto y = run(e, x, x);
            const auto g = gains(y, x, 0);
            const double held = g[off - 1];
            size_t start = off;
            while (start < g.size() && g[start] <= held + 1e-6)
                ++start;
            const double heldMs = static_cast<double>(start - off) / fs * 1000.0;
            INFO(CompressorEngine::styleName(style) << " hold " << holdMs << ": released after " << heldMs << " ms");
            CHECK(std::abs(heldMs - holdMs) <= 1000.0 / fs * 1.01);
        }
}

TEST_CASE("Compressor: the two-pole and linear-gain shapes against their closed forms", "[compressor]")
{
    const double fs = 96000.0;
    const size_t on = 4800;
    Signal x(on + 96000, static_cast<float>(fromDb(-60.0)));
    for (size_t i = on; i < x.size(); ++i)
        x[i] = 1.0f;

    // Versatile: two poles of T / u each; 1 - (1 + t / tau) e^(-t / tau) of the way after t
    auto p = base(CompressorParams::versatile);
    p.thresholdDb = -30.0f;
    p.ratio = CompressorParams::infinity;
    p.attackMs = 20.0f;
    auto e = make(p, fs);
    auto g = gains(run(e, x, x), x, 0);
    double tau = 0.0;
    {
        double u = 2.0;
        for (int i = 0; i < 60; ++i)
            u -= ((1.0 + u) * std::exp(-u) - std::exp(-1.0)) / (-u * std::exp(-u));
        tau = 0.020 / u;
    }
    double worst = 0.0;
    for (size_t i = on; i < on + 9600; i += 7)
    {
        const double t = static_cast<double>(i - on) / fs;
        const double want = -30.0 * (1.0 - (1.0 + t / tau) * std::exp(-t / tau));
        worst = std::max(worst, std::abs(g[i] - want));
    }
    CHECK(worst < 0.03);   // the sampled two poles against the continuous curve
    CHECK(std::abs((crossing(g, on, -30.0 * (1.0 - std::exp(-1.0)), false) - on) / fs - 0.020) < 0.0002);

    // Punch: the linear gain moves as a one-pole: q(t) = q* + (1 - q*) e^-t/T
    p.style = CompressorParams::punch;
    auto e2 = make(p, fs);
    g = gains(run(e2, x, x), x, 0);
    const double qs = fromDb(-30.0);
    worst = 0.0;
    for (size_t i = on; i < on + 9600; i += 7)
    {
        const double t = static_cast<double>(i - on) / fs;
        const double want = db(qs + (1.0 - qs) * std::exp(-t / 0.020));
        worst = std::max(worst, std::abs(g[i] - want));
    }
    CHECK(worst < 0.01);
}

TEST_CASE("Compressor: a feedback loop's speed is the solved pole a / (1 + (1 - a)(R - 1))", "[compressor]")
{
    const double fs = 48000.0;
    for (float R : { 2.0f, 4.0f, 10.0f })
    {
        auto p = base(CompressorParams::classic);
        p.ratio = R;
        p.attackMs = 10.0f;
        auto e = make(p, fs);
        const size_t on = 2400;
        Signal x(on + 24000, static_cast<float>(fromDb(-60.0)));
        for (size_t i = on; i < x.size(); ++i)
            x[i] = static_cast<float>(fromDb(-15.0));   // 5 dB over (the loop's target stays under Range)
        const auto g = gains(run(e, x, x), x, 0);
        const double steady = 5.0 * (1.0 - 1.0 / R);
        std::vector<double> rest(g.size(), 0.0);
        for (size_t i = 0; i < g.size(); ++i)
            rest[i] = steady + g[i];
        const double a = std::exp(-1.0 / (0.010 * fs));
        const double pole = a / (1.0 + (1.0 - a) * (R - 1.0));
        const double slope = logSlope(rest, on + 10, on + 400);
        INFO("R " << R << ": slope " << slope << ", want " << std::log(pole));
        CHECK(std::abs(slope / std::log(pole) - 1.0) < 1e-4);
        CHECK(std::abs(g.back() + steady) < 1e-4);
    }
}

// ------------------------------------------------------------------------------------------------ 3. memory

namespace
{
// An independent model of a feed-forward style with one-pole smoothing (PLAN 19.2), written from the formulas
// sample by sample in double: the detector (peak or RMS), the downward curve at ratio infinity, branching attack and
// release, and the memory's slow state. Returns the gain (dB) of every sample.
std::vector<double> referenceGains(const Signal& x, double fs, bool rmsDetector, double detectorMs, double T, double W,
                                   double attackMs, double releaseMs, double chargeS, double slowFactor)
{
    auto pole = [fs](double seconds) { return std::exp(-1.0 / (seconds * fs)); };
    const double aD = rmsDetector ? pole(detectorMs * 1e-3) : 0.0, aA = pole(attackMs * 1e-3), aR = pole(releaseMs * 1e-3),
                 aC = pole(chargeS), aS = pole(releaseMs * 1e-3 * slowFactor);
    double power = 0.0, v = 0.0, slow = 0.0;
    std::vector<double> g(x.size());
    for (size_t i = 0; i < x.size(); ++i)
    {
        const double e = static_cast<double>(x[i]) * x[i];
        power = rmsDetector ? e + aD * (power - e) : e;
        const double L = power > 1e-20 ? 10.0 * std::log10(power) : -200.0;
        const double d = L - T;
        double F = L;
        if (2.0 * d >= W)
            F = T;
        else if (2.0 * d > -W)
            F = L - (d + W / 2.0) * (d + W / 2.0) / (2.0 * W);
        const double target = std::min(L - F, 60.0);
        v = target + (target > v ? aA : aR) * (v - target);
        if (v > slow)
            slow = v + aC * (slow - v);
        else if (target < slow)
            slow = target + aS * (slow - target);
        g[i] = -std::max(v, slow);
    }
    return g;
}
} // namespace

TEST_CASE("Compressor: memory against an independent model, sample by sample", "[compressor]")
{
    const double fs = 48000.0;
    for (double burst : { 0.005, 0.3, 4.0 })
    {
        const size_t on = 4800, off = on + static_cast<size_t>(burst * fs);
        Signal x(off + static_cast<size_t>(3.0 * fs), static_cast<float>(fromDb(-80.0)));
        for (size_t i = on; i < off; ++i)
            x[i] = 1.0f;
        // Bus with Auto release: peak detector, knee at least 6, slow state 0.3 s and 5 x
        auto p = base(CompressorParams::bus);
        p.thresholdDb = -30.0f;
        p.ratio = CompressorParams::infinity;
        p.attackMs = 1.0f;
        p.releaseMs = 40.0f;
        p.autoRelease = true;
        auto e = make(p, fs);
        auto got = gains(run(e, x, x), x, 0);
        auto want = referenceGains(x, fs, false, 0.0, -30.0, 6.0, 1.0, 40.0, 0.3, 5.0);
        double worst = 0.0;
        for (size_t i = 0; i < x.size(); ++i)
            worst = std::max(worst, std::abs(got[i] - want[i]));
        INFO("Bus, burst " << burst << " s: worst " << worst << " dB");
        CHECK(worst < 1e-4);
        // Opto: RMS 10 ms, knee + 12, attack at least 1 ms, slow state 1 s and 10 x
        p.style = CompressorParams::opto;
        p.autoRelease = false;
        p.attackMs = 0.2f;
        p.releaseMs = 200.0f;
        auto e2 = make(p, fs);
        got = gains(run(e2, x, x), x, 0);
        want = referenceGains(x, fs, true, 10.0, -30.0, 12.0, 1.0, 200.0, 1.0, 10.0);
        worst = 0.0;
        for (size_t i = 0; i < x.size(); ++i)
            worst = std::max(worst, std::abs(got[i] - want[i]));
        INFO("Opto, burst " << burst << " s: worst " << worst << " dB");
        CHECK(worst < 1e-4);
    }
}

TEST_CASE("Compressor: auto release and opto memory: fast after a short peak, slow after long compression", "[compressor]")
{
    const double fs = 48000.0;
    struct Case
    {
        int style;
        bool autoRelease;
        double slowFactor;
    };
    for (const auto& c : { Case { CompressorParams::bus, true, 5.0 }, Case { CompressorParams::tubeOpto, false, 10.0 } })
        for (double burst : { 0.005, 6.0 })
        {
            auto p = base(c.style);
            p.kneeDb = 0.0f;
            p.attackMs = 1.0f;
            const bool rms = c.style != CompressorParams::bus;
            p.releaseMs = rms ? 200.0f : 40.0f;   // an RMS detector adds a few ms of its own
            p.autoRelease = c.autoRelease;
            p.thresholdDb = -30.0f;
            p.ratio = CompressorParams::infinity;
            auto e = make(p, fs);
            const size_t on = 4800, off = on + static_cast<size_t>(burst * fs);
            Signal x(off + static_cast<size_t>(5.0 * fs), static_cast<float>(fromDb(-80.0)));
            for (size_t i = on; i < off; ++i)
                x[i] = 1.0f;
            const auto g = gains(run(e, x, x), x, 0);
            const double start = g[off - 1];
            const double t = (crossing(g, off - 1, start * std::exp(-1.0), true) - static_cast<double>(off - 1)) / fs * 1000.0;
            const double want = burst < 0.1 ? p.releaseMs : p.releaseMs * c.slowFactor;
            INFO(CompressorEngine::styleName(c.style) << " burst " << burst << " s: release " << t << " ms, want " << want);
            CHECK(std::abs(t / want - 1.0) < (rms ? (burst < 0.1 ? 0.1 : 0.03) : 0.02));
        }
}

// ------------------------------------------------------------------------------------------------ 4. lookahead

TEST_CASE("Compressor: lookahead catches the start of a loud note", "[compressor]")
{
    const double fs = 48000.0;
    auto overshoot = [&](float lookahead, int os)
    {
        auto p = base(CompressorParams::bus);
        p.kneeDb = 0.0f;
        p.thresholdDb = -12.0f;
        p.ratio = CompressorParams::infinity;
        p.attackMs = 0.005f;
        p.releaseMs = 100.0f;
        p.lookaheadMs = lookahead;
        auto e = make(p, fs, os, 10.0);
        Signal x(48000, 0.0f);
        for (size_t start : { 4800u, 20000u, 33333u })
            sine(x, start, start + 4000, fromDb(12.0), 1000.0 + start / 100.0, fs);
        const auto y = run(e, x, x);
        return db(peak(y.l, 0, y.l.size())) - (-12.0);
    };
    const double without = overshoot(0.0f, 1);
    const double with = overshoot(5.0f, 1), withOs = overshoot(5.0f, 4);
    std::printf("lookahead: over the threshold by %.3f dB without, %.4f dB with 5 ms, %.4f dB with 5 ms at 4x\n", without, with, withOs);
    CHECK(without > 0.2);   // even the fastest attack needs a sample to get there
    CHECK(with < 0.001);
    CHECK(withOs < 0.01);   // the oversampling filters' own ripple
}

// ------------------------------------------------------------------------------------------------ 5. latency

TEST_CASE("Compressor: latency is exact, and no compression gives the input back", "[compressor]")
{
    for (double fs : { 44100.0, 48000.0, 96000.0 })
        for (int os : { 1, 2, 4, 8, 16, 32 })
            for (double la : { 0.0, 1.0, 5.0, 20.0 })
            {
                auto p = base(CompressorParams::clean);
                p.ratio = 1.0f;
                p.lookaheadMs = static_cast<float>(la / 2);
                auto e = make(p, fs, os, la);
                const int lat = e.latencySamples();
                const int expectLa = static_cast<int>(std::lround(la * 1e-3 * fs));
                CHECK(lat == expectLa + static_cast<int>(std::ceil(tp::detail::Oversampler::latency(os) - 1e-9)));
                Signal x(4096, 0.0f);
                x[1000] = 1.0f;
                const auto y = run(e, x, x, 100);
                size_t at = 0;
                for (size_t i = 0; i < y.l.size(); ++i)
                    if (std::abs(y.l[i]) > std::abs(y.l[at]))
                        at = i;
                INFO("fs " << fs << " os " << os << " lookahead " << la << ": latency " << lat << ", impulse at " << at);
                CHECK(at == static_cast<size_t>(1000 + lat));
                // linear phase: the response is symmetric around the latency
                for (int k = 1; k < 40; ++k)
                    CHECK(std::abs(y.l[at - k] - y.l[at + k]) < 1e-6);
                if (os == 1)
                    for (size_t i = 0; i < x.size(); ++i)
                        CHECK(y.l[i] == (i >= static_cast<size_t>(lat) ? x[i - static_cast<size_t>(lat)] : 0.0f));
            }
}

TEST_CASE("Compressor: the oversampling filters are flat in the audio band", "[compressor]")
{
    const double fs = 48000.0;
    for (int os : { 2, 4, 8, 16, 32 })
        for (double f : { 50.0, 1000.0, 10000.0, 17000.0 })
        {
            auto p = base(CompressorParams::clean);
            p.ratio = 1.0f;
            auto e = make(p, fs, os);
            Signal x(24000);
            sine(x, 0, x.size(), 0.5, f, fs);
            const auto y = run(e, x, x);
            const double gainDb = db(tone(y.l, 8000, 16000, f, fs) / 0.5);
            INFO("os " << os << " " << f << " Hz: " << gainDb << " dB");
            CHECK(std::abs(gainDb) < 0.01);
        }
}

// ------------------------------------------------------------------------------------------------ 6. link, M/S

TEST_CASE("Compressor: stereo link in dB, and M/S modes leave the other channel exact", "[compressor]")
{
    const double fs = 48000.0;
    const double loud = -6.0, quiet = -26.0;   // T -20: loud is 14 over, quiet 6 under
    for (float link : { 0.0f, 0.5f, 1.0f })
    {
        auto p = base(CompressorParams::bus);
        p.kneeDb = 0.0f;
        p.stereoLink = link;
        auto e = make(p, fs);
        Signal l(9600), r(9600);
        square(l, 0, l.size(), fromDb(loud));
        square(r, 0, r.size(), fromDb(quiet));
        const auto y = run(e, l, r);
        const double gl = db(y.l.back() / l.back()), gr = db(y.r.back() / r.back());
        const double levelR = (1.0 - link) * quiet + link * loud, levelL = loud;
        CHECK(std::abs(gl - (CompressorEngine::staticCurve(p, levelL) - levelL)) < 1e-4);
        CHECK(std::abs(gr - (CompressorEngine::staticCurve(p, levelR) - levelR)) < 1e-4);
        if (link == 0.0f)
            for (size_t i = 0; i < r.size(); ++i)
                CHECK(y.r[i] == r[i]);   // the quiet side is not touched at all
    }

    // M/S: build L and R from a loud mid and a quiet side, then look at what came out as mid and side
    Signal m(9600), s(9600), l(9600), r(9600);
    square(m, 0, m.size(), fromDb(-6.0), 24);
    sine(s, 0, s.size(), fromDb(-30.0), 333.0, fs);
    for (size_t i = 0; i < l.size(); ++i)
    {
        l[i] = m[i] + s[i];
        r[i] = m[i] - s[i];
    }
    struct Case
    {
        int mode;
        bool midTouched, sideTouched;
    };
    for (const auto& c : { Case { CompressorParams::midOnly, true, false }, Case { CompressorParams::sideOnly, false, false },
                           Case { CompressorParams::midToSide, false, true }, Case { CompressorParams::sideToMid, false, false },
                           Case { CompressorParams::midAndSide, true, false } })
    {
        auto p = base(CompressorParams::bus);
        p.kneeDb = 0.0f;
        p.channels = c.mode;
        p.stereoLink = 0.0f;
        auto e = make(p, fs);
        const auto y = run(e, l, r);
        double midErr = 0.0, sideErr = 0.0;
        for (size_t i = 4800; i < l.size(); ++i)
        {
            midErr = std::max(midErr, std::abs(0.5 * (y.l[i] + y.r[i]) - m[i]));
            sideErr = std::max(sideErr, std::abs(0.5 * (y.l[i] - y.r[i]) - s[i]));
        }
        INFO("mode " << c.mode << ": mid moved " << midErr << ", side moved " << sideErr);
        // the side is 10 dB under the threshold: it is compressed only when the mid drives it (Mid > Side), and it
        // never drives the mid (Side > Mid)
        CHECK((midErr > 0.01) == c.midTouched);
        CHECK((sideErr > 0.001) == c.sideTouched);
        if (! c.midTouched)
            CHECK(midErr < 1e-6);
        if (! c.sideTouched)
            CHECK(sideErr < 1e-6);
        if (c.mode == CompressorParams::midToSide)
        {
            // the side gets the mid's gain change: 14 dB over at ratio 4
            const double want = CompressorEngine::staticCurve(p, -6.0) + 6.0;
            double ratio = 0.0;
            for (size_t i = 4800; i < l.size(); ++i)
                if (std::abs(s[i]) > 0.01)
                    ratio = std::max(ratio, std::abs(0.5 * (y.l[i] - y.r[i]) / s[i]));
            CHECK(std::abs(db(ratio) - want) < 1e-3);
        }
    }
}

// ------------------------------------------------------------------------------------------------ 7. side chain

TEST_CASE("Compressor: side-chain EQ cuts are exact Butterworth, the other shapes meet their definitions", "[compressor]")
{
    const double fs = 48000.0;
    CompressorParams p;
    auto& b = p.sideChainEq[0];
    b.enabled = true;
    for (int type : { (int) CompressorBand::lowCut, (int) CompressorBand::highCut, (int) CompressorBand::brickLow, (int) CompressorBand::brickHigh })
        for (int slope : { 6, 12, 18, 24, 30, 36, 48, 72, 96 })
            for (double fc : { 40.0, 700.0, 9000.0 })
            {
                b.type = type;
                b.slope = slope;
                b.freq = static_cast<float>(fc);
                b.q = 0.7071f;
                const bool brick = type == CompressorBand::brickLow || type == CompressorBand::brickHigh;
                const bool highPass = type == CompressorBand::lowCut || type == CompressorBand::brickLow;
                const int order = brick ? 32 : slope / 6;
                double worst = 0.0;
                for (double f = 20.0; f < 22000.0; f *= 1.07)
                {
                    const double u = std::tan(pi * f / fs) / std::tan(pi * fc / fs);
                    const double ratio = highPass ? 1.0 / u : u;
                    const double want = -10.0 * std::log10(1.0 + std::pow(ratio, 2.0 * order));
                    const double got = CompressorEngine::sideChainResponse(p, f, fs, CompressorBand::stereo);
                    if (want > -120.0)
                        worst = std::max(worst, std::abs(got - want));
                }
                INFO("type " << type << " slope " << slope << " at " << fc << ": worst " << worst);
                CHECK(worst < 1e-6);
            }

    auto at = [&](double f) { return CompressorEngine::sideChainResponse(p, f, fs, CompressorBand::stereo); };
    b = {};
    b.enabled = true;
    b.freq = 1234.0f;
    b.gainDb = 9.0f;
    b.q = 2.0f;
    b.type = CompressorBand::bell;
    CHECK(std::abs(at(1234.0) - 9.0) < 1e-9);
    b.type = CompressorBand::lowShelf;
    CHECK(std::abs(at(1e-3) - 9.0) < 1e-6);
    CHECK(std::abs(at(fs / 2 - 1e-6)) < 1e-6);
    b.type = CompressorBand::highShelf;
    CHECK(std::abs(at(fs / 2 - 1e-6) - 9.0) < 1e-6);
    CHECK(std::abs(at(1e-3)) < 1e-6);
    b.type = CompressorBand::tiltShelf;
    CHECK(std::abs(at(1e-3) + 4.5) < 1e-6);
    CHECK(std::abs(at(fs / 2 - 1e-6) - 4.5) < 1e-6);
    b.type = CompressorBand::notch;
    CHECK(at(1234.0) < -120.0);
    b.type = CompressorBand::bandPass;
    CHECK(std::abs(at(1234.0)) < 1e-9);
    b.type = CompressorBand::allPass;
    for (double f = 20.0; f < 22000.0; f *= 1.3)
        CHECK(std::abs(at(f)) < 1e-9);
}

TEST_CASE("Compressor: the side-chain EQ, the side-chain level and an external side chain move the gain as predicted", "[compressor]")
{
    const double fs = 48000.0;
    auto p = base(CompressorParams::bus);
    p.kneeDb = 0.0f;
    p.attackMs = 0.01f;
    p.releaseMs = 100.0f;   // follows the peaks (the level is the sine's peak), and forgets the filter's start
    p.sideChainEq[0].enabled = true;
    p.sideChainEq[0].type = CompressorBand::lowCut;
    p.sideChainEq[0].freq = 400.0f;
    p.sideChainEq[0].slope = 24;
    p.sideChainDb = 3.0f;
    auto e = make(p, fs);
    Signal x(48000);
    sine(x, 0, x.size(), fromDb(0.0), 200.0, fs);
    const auto y = run(e, x, x);
    const double level = 0.0 + CompressorEngine::sideChainResponse(p, 200.0, fs, CompressorBand::stereo) + 3.0;
    const double want = CompressorEngine::staticCurve(p, level) - level;
    const double got = db(peak(y.l, 40000, 48000) / 1.0);
    INFO("side-chain level " << level << " dB: got " << got << ", want " << want);
    CHECK(std::abs(got - want) < 0.01);

    // a Mid band does nothing to a side-only signal
    p.sideChainEq[0].placement = CompressorBand::mid;
    p.sideChainDb = 0.0f;
    auto e2 = make(p, fs);
    Signal neg(x.size());
    for (size_t i = 0; i < x.size(); ++i)
        neg[i] = -x[i];
    const auto y2 = run(e2, x, neg);
    CHECK(std::abs(db(peak(y2.l, 40000, 48000)) - (CompressorEngine::staticCurve(p, 0.0) - 0.0)) < 0.01);

    // external: the main input is quiet, the side chain is loud
    auto q = base(CompressorParams::bus);
    q.kneeDb = 0.0f;
    q.source = CompressorParams::external;
    auto e3 = make(q, fs);
    Signal quietIn(9600), loud(9600);
    square(quietIn, 0, quietIn.size(), fromDb(-40.0));
    square(loud, 0, loud.size(), fromDb(-4.0));
    const auto y3 = run(e3, quietIn, quietIn, 256, &loud, &loud);
    CHECK(std::abs(db(y3.l.back() / quietIn.back()) - (CompressorEngine::staticCurve(q, -4.0) + 4.0)) < 1e-4);
}

TEST_CASE("Compressor: tempo pulses land on the beats", "[compressor]")
{
    const double fs = 48000.0;
    Signal g(96000);
    CompressorEngine::tempoGate(g.data(), static_cast<int>(g.size()), fs, 120.0, 0.0, 1.0, 0.25);
    // 120 bpm: a beat every 24000 samples, on for a quarter of it
    for (size_t i = 0; i < g.size(); ++i)
        CHECK(g[i] == ((i % 24000) < 6000 ? 1.0f : 0.0f));
    // dotted eighths from beat 3.25
    CompressorEngine::tempoGate(g.data(), 1000, fs, 90.0, 3.25, 0.75, 0.5);
    CHECK(g[0] == 1.0f);   // 3.25 / 0.75 = 4.33: inside the first half
}

// ------------------------------------------------------------------------------------------------ 8. mix and levels

TEST_CASE("Compressor: Delta, Mix, Dry gain, Wet gain, Auto gain and the levels", "[compressor]")
{
    const double fs = 48000.0;
    std::mt19937 rng(3);
    std::normal_distribution<float> noise(0.0f, 0.3f);
    Signal x(24000), xr(24000);
    for (size_t i = 0; i < x.size(); ++i)
    {
        x[i] = noise(rng) * (i % 8000 < 3000 ? 1.0f : 0.1f);
        xr[i] = noise(rng) * 0.5f;
    }
    auto p = base(CompressorParams::punch);
    p.attackMs = 3.0f;
    auto run1 = [&](const CompressorParams& q)
    {
        auto e = make(q, fs);
        return run(e, x, xr);
    };
    const auto wet = run1(p);
    auto pd = p;
    pd.delta = true;
    const auto delta = run1(pd);
    for (size_t i = 0; i < x.size(); ++i)
    {
        CHECK(std::abs(wet.l[i] + delta.l[i] - x[i]) < 1e-6);   // input = output + delta
        CHECK(std::abs(wet.r[i] + delta.r[i] - xr[i]) < 1e-6);
    }
    auto pm = p;
    pm.mix = 0.3f;
    pm.dryDb = -6.0f;
    pm.wetDb = 4.0f;
    const auto mixed = run1(pm);
    const double dryG = fromDb(-6.0), wetG = fromDb(4.0);
    for (size_t i = 0; i < x.size(); ++i)
        CHECK(std::abs(mixed.l[i] - (0.3 * wetG * wet.l[i] + 0.7 * x[i] + dryG * x[i])) < 1e-5);
    pm.mix = 0.0f;
    pm.dryDb = -100.0f;
    const auto dryOnly = run1(pm);
    for (size_t i = 0; i < x.size(); ++i)
        CHECK(dryOnly.l[i] == x[i]);

    // Mix 200 %: twice the gain change in dB; Auto gain adds -G(0) / 2; levels and pans
    auto q = base(CompressorParams::bus);
    q.kneeDb = 0.0f;
    Signal sq(9600);
    square(sq, 0, sq.size(), fromDb(-8.0));
    const double G = CompressorEngine::staticCurve(q, -8.0) + 8.0;
    auto steady = [&](const CompressorParams& c, int ch = 0)
    {
        auto e = make(c, fs);
        const auto y = run(e, sq, sq);
        return db((ch == 0 ? y.l : y.r).back() / sq.back());
    };
    auto q2 = q;
    q2.mix = 2.0f;
    CHECK(std::abs(steady(q2) - 2.0 * G) < 1e-4);
    q2.mix = 1.5f;
    CHECK(std::abs(steady(q2) - 1.5 * G) < 1e-4);
    auto q3 = q;
    q3.autoGain = CompressorParams::autoGainStatic;
    CHECK(std::abs(steady(q3) - (G + CompressorEngine::autoGainDb(q))) < 1e-4);
    auto q4 = q;
    q4.outputDb = 5.0f;
    q4.outputPan = 0.5f;   // left at half
    CHECK(std::abs(steady(q4, 0) - (G + 5.0 + db(0.5))) < 1e-4);
    CHECK(std::abs(steady(q4, 1) - (G + 5.0)) < 1e-4);
    auto q5 = q;
    q5.inputDb = -20.0f;   // 28 dB under: nothing to compress
    CHECK(std::abs(steady(q5) - (-20.0)) < 1e-4);
}

// ------------------------------------------------------------------------------------------------ 9. character

TEST_CASE("Compressor: character keeps quiet sounds, makes the right harmonics, and oversampling removes aliasing", "[compressor]")
{
    const double fs = 48000.0;
    for (int ch : { (int) CompressorParams::tube, (int) CompressorParams::diode, (int) CompressorParams::bright, (int) CompressorParams::tape })
    {
        auto p = base(CompressorParams::clean);
        p.ratio = 1.0f;
        p.character = ch;
        p.driveDb = 18.0f;
        // quiet: unchanged
        auto e = make(p, fs);
        Signal x(48000);
        sine(x, 0, x.size(), fromDb(-90.0), 1000.0, fs);
        const auto y = run(e, x, x);
        CHECK(std::abs(db(tone(y.l, 24000, 24000, 1000.0, fs) / fromDb(-90.0))) < 1e-3);

        // loud, at 8x: which harmonics
        auto e2 = make(p, fs, 8);
        Signal z(48000);
        sine(z, 0, z.size(), fromDb(-6.0), 200.0, fs);
        const auto w = run(e2, z, z);
        const double h1 = tone(w.l, 24000, 24000, 200.0, fs), h2 = tone(w.l, 24000, 24000, 400.0, fs),
                     h3 = tone(w.l, 24000, 24000, 600.0, fs);
        std::printf("character %d: H2 %.1f dB, H3 %.1f dB\n", ch, db(h2 / h1), db(h3 / h1));
        if (ch == CompressorParams::tube || ch == CompressorParams::bright)
            CHECK(db(h2 / h1) > -40.0);
        else
            CHECK(db(h2 / h1) < -100.0);   // symmetric: no even harmonics
        if (ch != CompressorParams::bright)
            CHECK(db(h3 / h1) > -50.0);
    }

    // aliasing: a 4.7 kHz note, Diode driven hard. The overtones above 24 kHz fold back to frequencies that are not
    // overtones; their sum must fall with every oversampling step.
    double last = 1e9;
    for (int os : { 1, 2, 4, 8, 16, 32 })
    {
        auto p = base(CompressorParams::clean);
        p.ratio = 1.0f;
        p.character = CompressorParams::diode;
        p.driveDb = 24.0f;
        auto e = make(p, fs, os);
        const double f0 = 4700.0;
        Signal x(48000);
        sine(x, 0, x.size(), fromDb(-3.0), f0, fs);
        const auto y = run(e, x, x);
        const double fund = tone(y.l, 16000, 32000, f0, fs);
        double alias = 0.0;
        for (int k = 3; k < 200; k += 2)
        {
            const double fk = k * f0;
            if (fk < fs / 2)
                continue;
            double folded = std::fmod(fk, fs);
            if (folded > fs / 2)
                folded = fs - folded;
            if (folded < 30.0 || folded > fs / 2 - 30.0)
                continue;
            const double a = tone(y.l, 16000, 32000, folded, fs);
            alias += a * a;
        }
        const double aliasDb = 10.0 * std::log10(alias + 1e-30) - db(fund);
        std::printf("aliasing at %dx: %.1f dB\n", os, aliasDb);
        CHECK(aliasDb < last + 0.5);
        last = aliasDb;
        if (os >= 8)
            CHECK(aliasDb < -60.0);
    }
}

// ------------------------------------------------------------------------------------------------ 10. multiband

TEST_CASE("Compressor: Multiband Max's bands add back to an all-pass, and the middle band follows its curve", "[compressor]")
{
    const double fs = 48000.0;
    auto p = base(CompressorParams::multiband);
    p.ratio = 1.0f;   // nothing compressed or lifted
    std::mt19937 rng(5);
    std::normal_distribution<float> noise(0.0f, 0.2f);
    Signal x(24000);
    for (auto& v : x)
        v = noise(rng);
    auto e = make(p, fs);
    const auto wet = run(e, x, x);
    auto pd = p;
    pd.mix = 0.0f;   // the dry path is the matching all-pass
    auto e2 = make(pd, fs);
    const auto dry = run(e2, x, x);
    double err = 0.0;
    for (size_t i = 0; i < x.size(); ++i)
        err = std::max(err, static_cast<double>(std::abs(wet.l[i] - dry.l[i])));
    CHECK(err < 1e-5);
    for (double f : { 30.0, 90.0, 400.0, 2500.0, 9000.0 })
    {
        Signal s(24000);
        sine(s, 0, s.size(), 0.5, f, fs);
        auto e3 = make(p, fs);
        const auto y = run(e3, s, s);
        CHECK(std::abs(db(tone(y.l, 8000, 16000, f, fs) / 0.5)) < 1e-3);
    }

    // a 500 Hz sine lives in the middle band: its gain is the curve at the band's RMS level
    auto q = base(CompressorParams::multiband);
    q.thresholdDb = -24.0f;
    q.attackMs = 200.0f;
    q.releaseMs = 200.0f;   // equal times: the smoothing is linear and averages the detector's ripple
    auto e4 = make(q, fs);
    Signal s(96000);
    const double a = 0.5, f = 500.0;
    sine(s, 0, s.size(), a, f, fs);
    const auto y = run(e4, s, s);
    // Each band is the sine through its filters at its own level; the outer bands are lifted (upward below
    // T - 24 + 3 / -6 dB), so their small leftovers at 500 Hz count: the output is the sum of all three, with phases.
    auto H = [&](int type, double fc)
    {
        tp::detail::Biquad b;
        b.design(type, fc, 0.0, 0.7071067811865476, fs);
        const std::complex<double> z1 = std::polar(1.0, -2.0 * pi * f / fs), z2 = z1 * z1;
        return (b.b0 + b.b1 * z1 + b.b2 * z2) / (1.0 + b.a1 * z1 + b.a2 * z2);
    };
    using tp::detail::Biquad;
    const auto lp1 = H(Biquad::lowPass, 90.0), hp1 = H(Biquad::highPass, 90.0), lp2 = H(Biquad::lowPass, 2500.0),
               hp2 = H(Biquad::highPass, 2500.0), ap2 = H(Biquad::allPass, 2500.0);
    const std::complex<double> band[3] { lp1 * lp1 * ap2, hp1 * hp1 * lp2 * lp2, hp1 * hp1 * hp2 * hp2 };
    const double offsets[3] { 3.0, 0.0, -6.0 }, T = -24.0, r = 0.25;
    std::complex<double> sum = 0.0;
    for (int b = 0; b < 3; ++b)
    {
        const double L = db(a * std::abs(band[b])) - 10.0 * std::log10(2.0);   // RMS of a sine
        const double Tu = T - 24.0 + offsets[b];
        const double G = std::clamp((L > T ? (L - T) * (r - 1.0) : 0.0) + (L < Tu ? (Tu - L) * (1.0 - r) : 0.0), -60.0, 60.0);
        sum += band[b] * fromDb(G);
    }
    const double want = db(std::abs(sum)), got = db(tone(y.l, 72000, 24000, f, fs) / a);
    INFO("got " << got << " dB, want " << want);
    CHECK(std::abs(got - want) < 0.02);
}

// ------------------------------------------------------------------------------------------------ 12. robustness

TEST_CASE("Compressor: block-size independent, stable at any level, and its CPU", "[compressor]")
{
    const double fs = 48000.0;
    std::mt19937 rng(11);
    std::normal_distribution<float> noise(0.0f, 0.4f);
    Signal x(30000), xr(30000);
    for (size_t i = 0; i < x.size(); ++i)
    {
        x[i] = noise(rng) * (0.2f + 0.8f * static_cast<float>(std::sin(i * 0.0007) > 0.3));
        xr[i] = noise(rng) * 0.3f;
    }
    for (int style = 0; style < CompressorParams::styleCount; ++style)
        for (int os : { 1, 4 })
        {
            auto p = base(style);
            p.kneeDb = 6.0f;
            p.holdMs = 3.0f;
            p.lookaheadMs = 2.0f;
            p.character = CompressorParams::tube;
            p.driveDb = 6.0f;
            p.sideChainEq[0] = { true, CompressorBand::lowCut, 120.0f, 0.0f, 0.7071f, 24, CompressorBand::stereo };
            p.sideChainEq[1] = { true, CompressorBand::bell, 2000.0f, 6.0f, 1.0f, 12, CompressorBand::mid };
            auto e1 = make(p, fs, os, 5.0);
            auto e2 = make(p, fs, os, 5.0);
            const auto a = run(e1, x, xr, 1);
            const auto b = run(e2, x, xr, 1000);
            bool same = true;
            for (size_t i = 0; i < x.size(); ++i)
                same = same && a.l[i] == b.l[i] && a.r[i] == b.r[i];
            INFO(CompressorEngine::styleName(style) << " os " << os);
            CHECK(same);
        }

    // silence, huge levels and tiny ones: always finite
    for (int style = 0; style < CompressorParams::styleCount; ++style)
        for (float level : { 0.0f, 1e-30f, 1e-8f, 1e3f, 1e6f })
        {
            auto p = base(style);
            p.ratio = CompressorParams::infinity;
            p.kneeDb = 72.0f;
            p.attackMs = 0.005f;
            p.releaseMs = 5.0f;
            auto e = make(p, fs, 2, 2.0);
            Signal s(4800);
            for (size_t i = 0; i < s.size(); ++i)
                s[i] = level * noise(rng);
            const auto y = run(e, s, s);
            bool finite = true;
            for (size_t i = 0; i < s.size(); ++i)
                finite = finite && std::isfinite(y.l[i]) && std::isfinite(y.r[i]);
            INFO(CompressorEngine::styleName(style) << " level " << level);
            CHECK(finite);
        }

    // CPU: one second of stereo noise
    for (int os : { 1, 4, 32 })
    {
        double worst = 0.0;
        const char* worstName = "";
        for (int style = 0; style < CompressorParams::styleCount; ++style)
        {
            auto p = base(style);
            p.character = CompressorParams::bright;
            auto e = make(p, fs, os);
            Signal s(48000), sr(48000);
            for (size_t i = 0; i < s.size(); ++i)
                s[i] = noise(rng), sr[i] = noise(rng);
            const auto t0 = std::chrono::steady_clock::now();
            run(e, s, sr, 256);
            const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            if (sec > worst)
                worst = sec, worstName = CompressorEngine::styleName(style);
        }
        std::printf("compressor CPU at %dx (stereo, 48 kHz): worst %.1f %% of one core (%s)\n", os, worst * 100.0, worstName);
        if (os == 1)   // wall-clock time: about 3 % on a quiet machine; the limit leaves room for a busy one
            CHECK(worst < 0.10);
    }
}

// ------------------------------------------------------------------------------------------------ auto gain

TEST_CASE("Compressor: the K-weighting is BS.1770's, at every rate", "[compressor]")
{
    tp::detail::KWeighting k;
    k.prepare(48000.0);
    // the coefficients the standard publishes for 48 kHz
    CHECK(std::abs(k.shelf.b0 - 1.53512485958697) < 1e-7);
    CHECK(std::abs(k.shelf.b1 + 2.69169618940638) < 1e-7);
    CHECK(std::abs(k.shelf.b2 - 1.19839281085285) < 1e-7);
    CHECK(std::abs(k.shelf.a1 + 1.69065929318241) < 1e-7);
    CHECK(std::abs(k.shelf.a2 - 0.73248077421585) < 1e-7);
    CHECK(std::abs(k.highPass.a1 + 1.99004745483398) < 1e-7);
    CHECK(std::abs(k.highPass.a2 - 0.99007225036621) < 1e-7);
    for (double fs : { 44100.0, 88200.0, 96000.0, 192000.0 })
    {
        tp::detail::KWeighting other;
        other.prepare(fs);
        for (double f = 20.0; f < 12000.0; f *= 1.2)
            CHECK(std::abs(other.responseDb(f, fs) - k.responseDb(f, 48000.0)) < 0.05);   // 48 kHz itself is squeezed a little near 24 kHz
    }
}

namespace
{
// Mean square of the K-weighted signal over [from, to): the loudness without its -0.691 offset.
double kPower(const Stereo& y, size_t from, size_t to, double fs)
{
    tp::detail::KWeighting kl, kr;
    kl.prepare(fs);
    kr.prepare(fs);
    double sum = 0.0;
    for (size_t i = 0; i < to; ++i)
    {
        const double a = kl.process(y.l[i]), b = kr.process(y.r[i]);
        if (i >= from)
            sum += a * a + b * b;
    }
    return sum / static_cast<double>(to - from);
}
} // namespace

TEST_CASE("Compressor: Auto gain Dynamic brings the loudness back, adds the Gain, and holds still in silence", "[compressor]")
{
    const double fs = 48000.0;
    // a steady note 11 dB over: compressed by 8.25 dB, then made up exactly
    auto p = base(CompressorParams::bus);
    p.kneeDb = 0.0f;
    p.autoGain = CompressorParams::autoGainDynamic;
    for (float gain : { 0.0f, 3.0f })
    {
        p.wetDb = gain;
        auto e = make(p, fs);
        Signal x(96000);
        square(x, 0, x.size(), fromDb(-9.0));
        const auto y = run(e, x, x);
        CHECK(std::abs(db(y.l.back() / x.back()) - gain) < 0.01);
        CHECK(std::abs(e.autoGainNowDb() - 8.25) < 0.01);
    }

    // playing that gets louder and softer: the loudness over the last seconds comes back within a fraction of a dB
    std::mt19937 rng(9);
    std::normal_distribution<float> noise(0.0f, 1.0f);
    Signal x(static_cast<size_t>(12 * fs)), xr(x.size());
    for (size_t i = 0; i < x.size(); ++i)
    {
        const double env = 0.05 + 0.4 * std::exp(-std::fmod(static_cast<double>(i) / fs, 0.37) * 8.0);   // a pick every 0.37 s
        x[i] = static_cast<float>(env * noise(rng));
        xr[i] = static_cast<float>(env * noise(rng));
    }
    p.wetDb = 0.0f;
    p.thresholdDb = -30.0f;
    p.attackMs = 5.0f;
    p.releaseMs = 80.0f;
    auto e = make(p, fs);
    const auto y = run(e, x, xr);
    const double in = kPower({ x, xr }, x.size() / 2, x.size(), fs), out = kPower(y, x.size() / 2, x.size(), fs);
    std::printf("auto gain dynamic: loudness out - in = %.3f dB (make-up %.2f dB)\n", 10.0 * std::log10(out / in), e.autoGainNowDb());
    CHECK(std::abs(10.0 * std::log10(out / in)) < 0.3);

    // silence and a lifted noise floor (Upward stage) do not move it
    auto q = p;
    q.upRatio = 4.0f;
    q.upThresholdDb = -50.0f;
    auto e2 = make(q, fs);
    Signal z(static_cast<size_t>(8 * fs)), zr(z.size());
    for (size_t i = 0; i < z.size(); ++i)
    {
        const bool playing = i < static_cast<size_t>(4 * fs);
        z[i] = playing ? x[i] : static_cast<float>(fromDb(-95.0) * noise(rng));
        zr[i] = playing ? xr[i] : static_cast<float>(fromDb(-95.0) * noise(rng));
    }
    const int half = static_cast<int>(4 * fs);
    const float* in1[2] { z.data(), zr.data() };
    Signal o1(static_cast<size_t>(half)), o2(static_cast<size_t>(half));
    float* out1[2] { o1.data(), o2.data() };
    e2.process(in1, out1, half);
    const float before = e2.autoGainNowDb();
    const float* in2[2] { z.data() + half, zr.data() + half };
    e2.process(in2, out1, half);
    INFO("before the silence " << before << " dB, after " << e2.autoGainNowDb());
    CHECK(std::abs(e2.autoGainNowDb() - before) < 0.01);
}

namespace
{
// Hiss at -60 dBFS, a plucked note at 3 s (-6 dBFS, falling 30 dB a second), then hiss again.
Signal hissAndNote(double fs, double seconds)
{
    std::mt19937 rng(7);
    std::normal_distribution<float> gauss(0.0f, 1.0f);
    Signal x(static_cast<size_t>(fs * seconds));
    for (auto& v : x)
        v = static_cast<float>(fromDb(-60.0) * gauss(rng));
    const size_t at = static_cast<size_t>(fs * 3.0);
    for (size_t i = at; i < x.size(); ++i)
    {
        const double t = static_cast<double>(i - at) / fs;
        x[i] += static_cast<float>(fromDb(-6.0 - 30.0 * t) * std::sin(2.0 * pi * 196.0 * t));
    }
    return x;
}

double rmsDb(const Signal& s, double fs, double from, double to)
{
    double e = 0.0;
    const size_t a = static_cast<size_t>(from * fs), b = static_cast<size_t>(to * fs);
    for (size_t i = a; i < b; ++i)
        e += static_cast<double>(s[i]) * s[i];
    return 10.0 * std::log10(e / static_cast<double>(b - a) + 1e-30);
}
} // namespace

TEST_CASE("Compressor Floor: the hiss between notes comes out no louder than it went in")
{
    constexpr double fs = 48000.0;
    const auto x = hissAndNote(fs, 16.0);
    struct Setting { const char* name; int style; float t, ratio, attack, release, upT, upR; int autoGain; };
    // the factory presets that raised the hiss by up to 13 dB: make-up gain (Static, Dynamic) and the Upward stage
    const Setting settings[] = { { "Lead Sustain", CompressorParams::opto, -30, 4, 10, 250, -50, 2, CompressorParams::autoGainDynamic },
                                 { "Lead Sustain, static", CompressorParams::opto, -30, 4, 10, 250, -50, 2, CompressorParams::autoGainStatic },
                                 { "Country Squash", CompressorParams::pedal, -32, 6, 4, 150, -40, 1, CompressorParams::autoGainDynamic },
                                 { "Upward style", CompressorParams::upward, -18, 4, 10, 100, -40, 1, CompressorParams::autoGainOff } };
    for (const auto& s : settings)
    {
        CompressorParams p;
        p.style = s.style;
        p.thresholdDb = s.t;
        p.ratio = s.ratio;
        p.attackMs = s.attack;
        p.releaseMs = s.release;
        p.upThresholdDb = s.upT;
        p.upRatio = s.upR;
        p.autoGain = s.autoGain;
        auto render = [&](float floor)
        {
            p.noiseFloorDb = floor;
            auto e = make(p, fs);
            return run(e, x, x).l;
        };
        const auto off = render(-100.0f), on = render(-55.0f);
        const double hissIn = rmsDb(x, fs, 12.0, 16.0);
        const double hissOff = rmsDb(off, fs, 12.0, 16.0) - hissIn, hissOn = rmsDb(on, fs, 12.0, 16.0) - hissIn;
        const double beforeOn = rmsDb(on, fs, 2.0, 3.0) - rmsDb(x, fs, 2.0, 3.0);
        // the note keeps its make-up; only its first 50 ms may differ, and only by being quieter: without the Floor
        // the boost given to the hiss is still there when the pick arrives (a pop of up to +12 dB)
        const double noteOff = rmsDb(off, fs, 3.05, 3.5), noteOn = rmsDb(on, fs, 3.05, 3.5);
        const double pickOff = rmsDb(off, fs, 3.0, 3.05), pickOn = rmsDb(on, fs, 3.0, 3.05);
        std::printf("  %-22s hiss after a note: %+5.1f dB without the Floor, %+5.1f dB with it (before the note %+4.1f); "
                    "note %+5.2f dB, pick %+5.1f dB\n", s.name, hissOff, hissOn, beforeOn, noteOn - noteOff, pickOn - pickOff);
        INFO(s.name);
        CHECK(hissOn < 1.0);
        CHECK(beforeOn < 1.0);
        CHECK(std::abs(noteOn - noteOff) < 0.1);
        CHECK(pickOn < pickOff + 0.1);
    }
}

TEST_CASE("Compressor Floor: above it the sound is exactly the same as without one")
{
    constexpr double fs = 48000.0;
    Signal x(static_cast<size_t>(fs * 2.0));
    sine(x, 0, x.size(), fromDb(-20.0), 330.0, fs);
    for (int autoGain : { CompressorParams::autoGainStatic, CompressorParams::autoGainDynamic })
    {
        CompressorParams p;
        p.style = CompressorParams::opto;
        p.thresholdDb = -30.0f;
        p.upThresholdDb = -50.0f;
        p.upRatio = 2.0f;
        p.autoGain = autoGain;
        p.wetDb = 3.0f;
        auto e1 = make(p, fs);
        const auto off = run(e1, x, x).l;
        p.noiseFloorDb = -55.0f;
        auto e2 = make(p, fs);
        const auto on = run(e2, x, x).l;
        size_t differ = 0;
        for (size_t i = static_cast<size_t>(0.05 * fs); i < x.size(); ++i)   // after the first 50 ms
            differ += on[i] != off[i] ? 1 : 0;
        INFO("auto gain " << autoGain);
        CHECK(differ == 0);
    }
}

