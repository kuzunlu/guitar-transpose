#include "tp/CompressorEngine.h"

#include "Biquad.h"
#include "KWeighting.h"
#include "Oversampler.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

// The compressor (PLAN 19). The names of the formulas follow PLAN 19.2: x the level going in (dB), F the steady
// curve, G = F - x the gain change, T threshold, r = 1 / ratio, W knee width.
//
// Signal path per sample: input level and pan -> side chain (source, EQ, level) -> lookahead (the audio is late
// against the side chain) -> up to the processing rate -> per channel: detector, link, target, smoothing, gain,
// character, make-up, mix -> a pure delay that makes the latency whole -> down -> output level and pan.

namespace tp
{
namespace
{
constexpr double pi = 3.14159265358979323846;
constexpr double ln10over20 = 2.302585092994046 / 20.0;
constexpr double floorDb = -200.0;
constexpr int maxChannels = 2;
constexpr int bandsMax = 3;               // Multiband Max
constexpr double maxLookaheadLimitMs = 20.0;
constexpr double maxHoldWindowMs = 10.0;  // the longest ripple-free window

enum Curve { downward, upwardCurve, expanderCurve, variMuCurve, multibandCurve };
enum Detector { peakDetector, rmsDetector, averageDetector, peakHoldDetector };
enum Smoothing { branching, decoupled, twoPole, linearGain, pumping };
enum Memory { noMemory, autoMemory, optoMemory };

struct StyleSpec
{
    const char* name;
    bool feedback;
    Curve curve;
    Detector detector;
    double detectorMs;   // RMS / average time, or the ripple-free window
    Smoothing smoothing;
    Memory memory;       // forced on (autoMemory: Auto release always on)
    double kneeAdd, kneeMin, attackMinMs;
};

// PLAN 19.3
constexpr StyleSpec styles[CompressorParams::styleCount] = {
    { "Clean", false, downward, peakHoldDetector, 5.0, decoupled, noMemory, 0.0, 0.0, 0.0 },
    { "Versatile", false, downward, peakDetector, 0.0, twoPole, noMemory, 0.0, 0.0, 0.0 },
    { "Smooth", false, downward, rmsDetector, 10.0, branching, autoMemory, 0.0, 0.0, 0.0 },
    { "Punch", false, downward, peakDetector, 0.0, linearGain, noMemory, 0.0, 0.0, 0.0 },
    { "Upward", false, upwardCurve, rmsDetector, 10.0, branching, noMemory, 0.0, 0.0, 0.0 },
    { "Multiband Max", false, multibandCurve, rmsDetector, 5.0, branching, noMemory, 0.0, 0.0, 0.0 },
    { "Tube Opto", true, downward, rmsDetector, 5.0, branching, optoMemory, 0.0, 0.0, 0.0 },
    { "Vari-Mu", true, variMuCurve, rmsDetector, 5.0, branching, noMemory, 0.0, 0.0, 0.0 },
    { "Classic", true, downward, peakDetector, 0.0, branching, autoMemory, 0.0, 0.0, 0.0 },
    { "Opto", false, downward, rmsDetector, 10.0, branching, optoMemory, 12.0, 0.0, 1.0 },
    { "Vocal", false, downward, rmsDetector, 5.0, branching, autoMemory, 0.0, 12.0, 0.0 },
    { "Mastering", false, downward, peakHoldDetector, 10.0, decoupled, noMemory, 0.0, 0.0, 0.0 },
    { "Bus", false, downward, peakDetector, 0.0, branching, noMemory, 0.0, 6.0, 0.0 },
    { "Pumping", false, downward, peakDetector, 0.0, pumping, noMemory, 0.0, 0.0, 0.0 },
    { "Expander", false, expanderCurve, peakHoldDetector, 5.0, branching, noMemory, 0.0, 0.0, 0.0 },
    { "Pedal", false, downward, averageDetector, 10.0, branching, noMemory, 0.0, 18.0, 0.0 },
};

const StyleSpec& specOf(int style)
{
    return styles[std::clamp(style, 0, CompressorParams::styleCount - 1)];
}

// Multiband Max: crossovers and the upward thresholds below T, per band (PLAN 19.3)
constexpr double crossovers[2] = { 90.0, 2500.0 };
constexpr double upwardBelow = 24.0;
constexpr double upwardOffset[bandsMax] = { 3.0, 0.0, -6.0 };

// Auto release and opto memory: the slow state charges with chargeS and releases slowFactor times slower.
constexpr double memoryCharge[3] = { 0.0, 0.3, 1.0 };
constexpr double memorySlow[3] = { 1.0, 5.0, 10.0 };

// For a two-pole (critically damped) step, 1 - (1 + u) e^-u reaches 1 - 1/e at u = twoPoleU.
double twoPoleU()
{
    static const double u = []
    {
        double v = 2.0;
        for (int i = 0; i < 60; ++i)
            v -= ((1.0 + v) * std::exp(-v) - std::exp(-1.0)) / (-v * std::exp(-v));
        return v;
    }();
    return u;
}

double coefficient(double seconds, double rate)
{
    return seconds <= 0.0 ? 0.0 : std::exp(-1.0 / (seconds * rate));
}

double softplus(double z)
{
    return z > 40.0 ? z : std::log1p(std::exp(z));
}

// ---------------------------------------------------------------------------------------------- the curves

struct CurveShape
{
    Curve type = downward;
    double T = -18.0, r = 0.25, R = 4.0, W = 6.0, range = 24.0, w = 4.5;
    double Tu = -40.0, ru = 1.0;   // the Upward stage (PLAN 19.2); ru = 1: off
    bool upOn = false;

    static CurveShape of(const CompressorParams& p, double thresholdShift = 0.0)
    {
        const auto& spec = specOf(p.style);
        CurveShape c;
        c.type = spec.curve;
        c.T = static_cast<double>(p.thresholdDb) + thresholdShift;
        c.R = std::max(1.0, static_cast<double>(p.ratio));
        c.r = p.ratio >= CompressorParams::infinity ? 0.0 : 1.0 / c.R;
        if (p.ratio >= CompressorParams::infinity)
            c.R = CompressorParams::infinity;
        c.W = std::max(static_cast<double>(p.kneeDb) + spec.kneeAdd, spec.kneeMin);
        c.W = std::clamp(c.W, 0.0, 96.0);
        c.range = std::clamp(static_cast<double>(p.rangeDb), 0.0, 60.0);
        c.w = 3.0 + c.W / 4.0;
        c.Tu = static_cast<double>(p.upThresholdDb) + thresholdShift;
        c.ru = p.upRatio >= CompressorParams::infinity ? 0.0 : 1.0 / std::max(1.0, static_cast<double>(p.upRatio));
        c.upOn = c.ru < 1.0;
        return c;
    }

    // Downward: Giannoulis, Massberg, Reiss (2012), eq. 4. C1 at both knee ends.
    static double down(double x, double T, double r, double W)
    {
        const double d = x - T;
        if (2.0 * d <= -W)
            return x;
        if (2.0 * d >= W)
            return T + d * r;
        const double u = d + W / 2.0;
        return x + (r - 1.0) * u * u / (2.0 * W);
    }
    static double up(double x, double T, double r, double W)
    {
        const double d = x - T;
        if (2.0 * d >= W)
            return x;
        if (2.0 * d <= -W)
            return T + d * r;
        const double u = d - W / 2.0;
        return x + (1.0 - r) * u * u / (2.0 * W);
    }
    static double expand(double x, double T, double R, double W)
    {
        const double d = x - T;
        if (2.0 * d >= W)
            return x;
        if (2.0 * d <= -W)
            return T + d * R;
        const double u = d - W / 2.0;
        return x + (1.0 - R) * u * u / (2.0 * W);
    }

    double clampGain(double g) const { return std::clamp(g, -range, range); }

    // The gain change G(x) with Range, for a band (multiband: 0, 1, 2; the others: 1).
    // The gain change G(x) with the Upward stage and Range, for a band (multiband: 0, 1, 2; the others: 1). The
    // Upward stage works on what the style lets out: F = F_up(F_style(x)), so the slopes multiply and the curve never
    // falls, even where two lifts overlap (the Upward style or Multiband Max with the Upward stage).
    double gain(double x, int band = 1) const
    {
        const double g = styleGain(x, band);
        return clampGain(g + upGain(x + g));
    }

    // The style's own curve, without Range.
    double styleGain(double x, int band = 1) const
    {
        switch (type)
        {
            case upwardCurve: return up(x, T, r, W) - x;
            case expanderCurve: return expand(x, T, R, W) - x;
            case variMuCurve: return -(1.0 - r) * w * softplus((x - T) / w);
            case multibandCurve:
            {
                const double tUp = T - upwardBelow + upwardOffset[std::clamp(band, 0, bandsMax - 1)];
                return (down(x, T, r, W) - x) + (up(x, tUp, r, W) - x);
            }
            default: return down(x, T, r, W) - x;
        }
    }

    // The Upward stage: below its threshold, quiet sounds are lifted (ratio ru), with the same knee.
    double upGain(double x) const { return upOn ? std::min(up(x, Tu, ru, W) - x, range) : 0.0; }

    // F'(x) of the feedback styles' curves (Downward and Vari-Mu), without Range.
    double slope(double x) const
    {
        if (type == variMuCurve)
            return 1.0 - (1.0 - r) / (1.0 + std::exp(-std::clamp((x - T) / w, -700.0, 700.0)));
        const double d = x - T;
        if (2.0 * d <= -W)
            return 1.0;
        if (2.0 * d >= W)
            return r;
        return 1.0 + (r - 1.0) * (d + W / 2.0) / W;
    }

    // F^-1(y) for the feedback styles (Downward and Vari-Mu, both increasing, F(x) <= x). +infinity when no level
    // comes out as high as y (ratio infinity, y above the top of the curve). hint: a nearby x (Vari-Mu's Newton
    // starts there; the last sample's answer is usually within a hair).
    double inverse(double y, double hint = std::numeric_limits<double>::quiet_NaN()) const
    {
        if (type == variMuCurve)
        {
            if (r == 0.0 && y >= T - 1.0e-12)
                return std::numeric_limits<double>::infinity();   // the curve never reaches T
            // F is concave and increasing: from the right of the root one Newton step lands left of it, and from
            // the left Newton climbs to it without passing it.
            double x = std::isfinite(hint) ? hint : y;
            for (int i = 0; i < 100; ++i)
            {
                const double z = (x - T) / w;
                const double f = x - (1.0 - r) * w * softplus(z) - y;
                const double sig = z > 40.0 ? 1.0 : 1.0 / (1.0 + std::exp(-z));
                const double slope = 1.0 - (1.0 - r) * sig;
                if (slope < 1.0e-12)
                    return std::numeric_limits<double>::infinity();
                const double step = f / slope;
                x -= step;
                if (x > y + 1.0e4)
                    return std::numeric_limits<double>::infinity();
                if (std::abs(step) < 1.0e-10)
                    break;
            }
            return x;
        }
        if (W <= 0.0)
        {
            if (y <= T)
                return y;
            return r > 0.0 ? T + (y - T) / r : std::numeric_limits<double>::infinity();
        }
        const double a = T - W / 2.0;
        if (y <= a)
            return y;
        const double top = T + r * W / 2.0;   // F at the upper knee end
        if (y < top)
        {
            // x + c u^2 = y with u = x - a, c = (r - 1) / (2W) <= 0: the root in [0, W], in the stable form
            const double c = (r - 1.0) / (2.0 * W);
            const double k = y - a;
            return a + 2.0 * k / (1.0 + std::sqrt(std::max(0.0, 1.0 + 4.0 * c * k)));
        }
        return r > 0.0 ? T + (y - T) / r : std::numeric_limits<double>::infinity();
    }
};

// ---------------------------------------------------------------------------------------------- parts

// Sliding maximum over the last `window` values (monotone queue, O(1) per value), for the ripple-free peak.
struct MaxWindow
{
    std::vector<float> value;
    std::vector<int64_t> index;
    int head = 0, count = 0, window = 1;
    int64_t n = 0;

    void allocate(int capacity)
    {
        value.assign(static_cast<size_t>(capacity + 1), 0.0f);
        index.assign(static_cast<size_t>(capacity + 1), 0);
    }
    void clear()
    {
        head = count = 0;
        n = 0;
    }
    float push(float x)
    {
        const int cap = static_cast<int>(value.size());
        while (count > 0 && value[static_cast<size_t>((head + count - 1) % cap)] <= x)
            --count;
        const int at = (head + count) % cap;
        value[static_cast<size_t>(at)] = x;
        index[static_cast<size_t>(at)] = n;
        ++count;
        while (index[static_cast<size_t>(head)] <= n - window)
        {
            head = (head + 1) % cap;
            --count;
        }
        ++n;
        return value[static_cast<size_t>(head)];
    }
};

// A delay of a whole number of samples (0 ... capacity).
struct Delay
{
    std::vector<float> buffer;
    int pos = 0;
    void allocate(int capacity) { buffer.assign(static_cast<size_t>(capacity + 1), 0.0f); }
    void clear()
    {
        std::fill(buffer.begin(), buffer.end(), 0.0f);
        pos = 0;
    }
    float process(float x, int delay)
    {
        const int size = static_cast<int>(buffer.size());
        buffer[static_cast<size_t>(pos)] = x;
        int read = pos - delay;
        if (read < 0)
            read += size;
        pos = pos + 1 == size ? 0 : pos + 1;
        return buffer[static_cast<size_t>(read)];
    }
};

// A linear ramp to a new value over 20 ms (no zipper noise when a level moves).
struct Ramp
{
    double value = 0.0, target = 0.0, step = 0.0;
    int left = 0;
    void set(double v)
    {
        value = target = v;
        left = 0;
    }
    void to(double v, int samples)
    {
        if (v == target)
            return;
        target = v;
        left = std::max(1, samples);
        step = (target - value) / left;
    }
    double next()
    {
        if (left > 0 && --left == 0)
            value = target;
        else if (left > 0)
            value += step;
        return value;
    }
};

// The side-chain EQ band: up to 16 second-order sections (a 192 dB/oct brickwall is 32nd order).
struct EqBand
{
    static constexpr int maxSections = 16;
    std::array<detail::Biquad, maxSections> s {};
    int count = 0;

    void design(const CompressorBand& b, double fs)
    {
        count = 0;
        const double f = std::clamp(static_cast<double>(b.freq), 10.0, 0.49 * fs);
        const double q = std::max(0.05, static_cast<double>(b.q));
        auto add = [&](int type, double freq, double gain, double qq) { s[static_cast<size_t>(count++)].design(type, freq, gain, qq, fs); };
        switch (b.type)
        {
            case CompressorBand::lowShelf: add(detail::Biquad::lowShelf, f, b.gainDb, q); break;
            case CompressorBand::highShelf: add(detail::Biquad::highShelf, f, b.gainDb, q); break;
            case CompressorBand::notch: add(detail::Biquad::notch, f, 0.0, q); break;
            case CompressorBand::bandPass: add(detail::Biquad::bandPass, f, 0.0, q); break;
            case CompressorBand::allPass: add(detail::Biquad::allPass, f, 0.0, q); break;
            case CompressorBand::tiltShelf:
                add(detail::Biquad::lowShelf, f, -0.5 * b.gainDb, 0.7071067811865476);
                add(detail::Biquad::highShelf, f, 0.5 * b.gainDb, 0.7071067811865476);
                break;
            case CompressorBand::lowCut:
            case CompressorBand::highCut:
            case CompressorBand::brickLow:
            case CompressorBand::brickHigh:
            {
                const bool high = b.type == CompressorBand::lowCut || b.type == CompressorBand::brickLow;   // a low cut is a high-pass
                const bool brick = b.type == CompressorBand::brickLow || b.type == CompressorBand::brickHigh;
                const int order = brick ? 32 : std::clamp(b.slope / 6, 1, 16);
                butterworth(high, order, f, brick ? 0.7071067811865476 : q, fs);
                break;
            }
            default: add(detail::Biquad::peak, f, b.gainDb, q); break;
        }
    }

    // Bilinear Butterworth of any order: a second-order section per pole pair, Q = 1 / (2 cos phi) with phi the
    // pair's angle from the negative real axis, (N - 1 - 2j) pi / 2N, and a first-order one when N is odd. A q other
    // than 0.7071 (the default) lifts the pair with the highest Q (j = 0): a resonant bump.
    void butterworth(bool high, int order, double f, double q, double fs)
    {
        const int pairs = order / 2;
        const double resonance = std::abs(q - 0.7071) < 1.0e-3 ? 1.0 : q / 0.7071067811865476;
        for (int k = 0; k < pairs; ++k)
        {
            double qk = 1.0 / (2.0 * std::cos((order - 1.0 - 2.0 * k) * pi / (2.0 * order)));
            if (k == 0)
                qk *= resonance;
            s[static_cast<size_t>(count++)].design(high ? detail::Biquad::highPass : detail::Biquad::lowPass, f, 0.0, qk, fs);
        }
        if (order % 2 == 1)
        {
            const double K = std::tan(pi * f / fs);
            auto& b = s[static_cast<size_t>(count++)];
            b.a1 = (K - 1.0) / (K + 1.0);
            b.a2 = 0.0;
            b.b2 = 0.0;
            if (high)
            {
                b.b0 = 1.0 / (1.0 + K);
                b.b1 = -b.b0;
            }
            else
            {
                b.b0 = K / (1.0 + K);
                b.b1 = b.b0;
            }
        }
    }

    float process(float x)
    {
        for (int i = 0; i < count; ++i)
            x = s[static_cast<size_t>(i)].process(x);
        return x;
    }
    void clear()
    {
        for (auto& b : s)
            b.clear();
    }
    double responseDb(double freq, double fs) const
    {
        double db = 0.0;
        for (int i = 0; i < count; ++i)
            db += s[static_cast<size_t>(i)].responseDb(freq, fs);
        return db;
    }
};

// Character (PLAN 19.2): f(0) = 0 and f'(0) = 1, so quiet sounds pass unchanged.
struct Saturation
{
    detail::Biquad emphasis, deEmphasis;
    double dcIn = 0.0, dcOut = 0.0, dcCoef = 0.0;
    static constexpr double tubeBias = 0.25;

    void prepare(double rate)
    {
        dcCoef = std::exp(-2.0 * pi * 2.0 / rate);   // 2 Hz DC blocker after the asymmetric tube
        emphasis.design(detail::Biquad::highShelf, 3000.0, 6.0, 0.7071067811865476, rate);
        // the exact inverse of the emphasis (a minimum-phase shelf: its inverse is stable)
        deEmphasis.b0 = 1.0 / emphasis.b0;
        deEmphasis.b1 = emphasis.a1 / emphasis.b0;
        deEmphasis.b2 = emphasis.a2 / emphasis.b0;
        deEmphasis.a1 = emphasis.b1 / emphasis.b0;
        deEmphasis.a2 = emphasis.b2 / emphasis.b0;
    }
    void clear()
    {
        emphasis.clear();
        deEmphasis.clear();
        dcIn = dcOut = 0.0;
    }
    static double tube(double x)
    {
        static const double tb = std::tanh(tubeBias), slope = 1.0 - tb * tb;
        return (std::tanh(x + tubeBias) - tb) / slope;
    }
    double blockDc(double x)
    {
        const double y = 0.5 * (1.0 + dcCoef) * (x - dcIn) + dcCoef * dcOut;   // (1 + R) / 2: exactly 1 at the top
        dcIn = x;
        dcOut = y;
        return y;
    }
    double process(double x, int type, double drive)
    {
        switch (type)
        {
            case CompressorParams::tube: return blockDc(tube(x * drive) / drive);
            case CompressorParams::diode:
            {
                const double v = x * drive;
                return v / std::pow(1.0 + std::pow(std::abs(v), 2.5), 1.0 / 2.5) / drive;
            }
            case CompressorParams::bright:
            {
                const double e = emphasis.process(static_cast<float>(x));
                return deEmphasis.process(static_cast<float>(blockDc(tube(e * drive) / drive)));
            }
            case CompressorParams::tape: return std::tanh(x * drive) / drive;
            default: return x;
        }
    }
};

// The level detector of one channel (and band).
struct DetectorState
{
    double power = 0.0, average = 0.0;
    MaxWindow window;
    void clear()
    {
        power = average = 0.0;
        window.clear();
    }
};

// The smoothing of one channel (and band). v is the "amount" (PLAN 19.2): it rises when the level rises (more
// reduction, less upward boost, or a more open expander). Release = v falling.
struct GainState
{
    double v = 0.0, v1 = 0.0, slow = 0.0, q = 1.0, q1 = 1.0;
    double hint = std::numeric_limits<double>::quiet_NaN();   // feedback: the last F^-1
    int hold = 0;
    void clear()
    {
        hint = std::numeric_limits<double>::quiet_NaN();
        v = v1 = slow = 0.0;
        q = q1 = 1.0;
        hold = 0;
    }
};

} // namespace

// ================================================================================================= Impl

struct CompressorEngine::Impl
{
    double fs = 48000.0;
    int channels = 2, maxBlock = 512, factor = 1;
    double maxLookaheadMs = 0.0;
    int maxLookaheadSamples = 0, padSamples = 0, latency = 0;
    CompressorParams p;
    bool paramsSet = false;

    // processing-rate values from the parameters
    CurveShape curve;
    const StyleSpec* spec = &styles[0];
    double aAttack = 0.0, aRelease = 0.0, aAttack2 = 0.0, aRelease2 = 0.0, aDetector = 0.0, aCharge = 0.0, aSlow = 0.0;
    int holdSamples = 0, lookahead = 0;
    Memory memory = noMemory;
    double driveGain = 1.0;
    double autoGain = 0.0;

    std::array<detail::Oversampler, maxChannels> audioOs, sideOs;
    std::array<Delay, maxChannels> audioDelay, sideDelay, pad;
    std::array<std::array<EqBand, CompressorParams::bands>, maxChannels> eq;
    std::array<CompressorBand, CompressorParams::bands> eqDesigned {};
    std::array<bool, CompressorParams::bands> eqOn {};
    std::array<std::array<DetectorState, bandsMax>, maxChannels> detector;
    std::array<std::array<MaxWindow, bandsMax>, maxChannels> ahead;   // lookahead: the loudest level coming
    int aheadLength = 1;
    std::array<std::array<GainState, bandsMax>, maxChannels> gain, upGainState;
    std::array<Saturation, maxChannels> saturation;

    // Multiband Max: Linkwitz-Riley 4 (two Butterworth sections) per crossover, for audio and side chain
    struct Split
    {
        std::array<detail::Biquad, 2> lp1, hp1, lp2, hp2;   // crossover 1 (90 Hz) and 2 (2.5 kHz), each twice
        detail::Biquad ap2;                                 // the low band gets crossover 2's all-pass
        detail::Biquad dryAp1, dryAp2;                      // the dry signal gets both
        void clear()
        {
            for (auto* a : { &lp1, &hp1, &lp2, &hp2 })
                for (auto& b : *a)
                    b.clear();
            ap2.clear();
            dryAp1.clear();
            dryAp2.clear();
        }
        static double run(std::array<detail::Biquad, 2>& c, double x)
        {
            return c[1].process(c[0].process(static_cast<float>(x)));
        }
        void bands(double x, double* out)
        {
            out[0] = ap2.process(static_cast<float>(run(lp1, x)));
            const double rest = run(hp1, x);
            out[1] = run(lp2, rest);
            out[2] = run(hp2, rest);
        }
        double dry(double x) { return dryAp2.process(dryAp1.process(static_cast<float>(x))); }
    };
    std::array<Split, maxChannels> audioSplit, sideSplit;

    // Auto gain Dynamic (PLAN 19.2): K-weighted power going in and coming out (before the Gain), 3 s, frozen while
    // the input is under -70 LUFS
    std::array<detail::KWeighting, maxChannels> kDry, kWet;
    double loudIn = 0.0, loudOut = 0.0, loudFast = 0.0, aLoud = 0.0, aLoudFast = 0.0, dynamicDb = 0.0;
    bool dynamic = false;
    static constexpr double loudGate = 1.1724e-7;   // -70 LUFS: 10^((-70 + 0.691) / 10)

    std::array<Ramp, maxChannels> inGain, outGain;
    Ramp wetGain, dryGain, mixRamp;

    // auto threshold (PLAN 19.2): long-term power of the side chain while it plays
    double longPower = 0.0, fastPower = 0.0, aLong = 0.0, aFast = 0.0;

    // Floor: followers of the input's peak and average power; floorWeight 0 = above the floor (all of the boost),
    // 1 = under it (none)
    double floorEnv = 0.0, floorPower = 0.0, floorWeight = 0.0, aFloorEnv = 0.0, aFloorPower = 0.0, aFloorOpen = 0.0, aFloorClose = 0.0;
    bool floorOn = false;

    std::vector<float> gainOut;
    float levelOut = static_cast<float>(floorDb);

    // --------------------------------------------------------------------------------------------- setup

    double rate() const { return fs * factor; }

    void allocate()
    {
        const int laMax = static_cast<int>(std::ceil(maxLookaheadLimitMs * 1e-3 * fs)) + 2;
        const int windowMax = static_cast<int>(std::ceil(maxHoldWindowMs * 1e-3 * fs * detail::Oversampler::maxFactor)) + 2;
        for (int c = 0; c < maxChannels; ++c)
        {
            audioDelay[static_cast<size_t>(c)].allocate(laMax);
            sideDelay[static_cast<size_t>(c)].allocate(laMax);
            pad[static_cast<size_t>(c)].allocate(detail::Oversampler::maxFactor);
            for (auto& d : detector[static_cast<size_t>(c)])
                d.window.allocate(windowMax);
            for (auto& w : ahead[static_cast<size_t>(c)])
                w.allocate(laMax * detail::Oversampler::maxFactor + 2);
        }
        gainOut.assign(static_cast<size_t>(std::max(1, maxBlock)), 0.0f);
    }

    void updateLatency()
    {
        maxLookaheadSamples = static_cast<int>(std::lround(std::clamp(maxLookaheadMs, 0.0, maxLookaheadLimitMs) * 1e-3 * fs));
        const double os = detail::Oversampler::latency(factor);
        const int whole = static_cast<int>(std::ceil(os - 1e-9));
        padSamples = static_cast<int>(std::lround((whole - os) * factor));   // whole at the processing rate (PLAN 19.2)
        latency = maxLookaheadSamples + whole;
    }

    void configureRate()
    {
        for (int c = 0; c < maxChannels; ++c)
        {
            audioOs[static_cast<size_t>(c)].setFactor(factor);
            sideOs[static_cast<size_t>(c)].setFactor(factor);
            saturation[static_cast<size_t>(c)].prepare(rate());
            kDry[static_cast<size_t>(c)].prepare(rate());
            kWet[static_cast<size_t>(c)].prepare(rate());
            for (auto* split : { &audioSplit[static_cast<size_t>(c)], &sideSplit[static_cast<size_t>(c)] })
            {
                for (int k = 0; k < 2; ++k)
                {
                    const double q = 0.7071067811865476;
                    split->lp1[static_cast<size_t>(k)].design(detail::Biquad::lowPass, crossovers[0], 0.0, q, rate());
                    split->hp1[static_cast<size_t>(k)].design(detail::Biquad::highPass, crossovers[0], 0.0, q, rate());
                    split->lp2[static_cast<size_t>(k)].design(detail::Biquad::lowPass, crossovers[1], 0.0, q, rate());
                    split->hp2[static_cast<size_t>(k)].design(detail::Biquad::highPass, crossovers[1], 0.0, q, rate());
                }
                // LR4 low + high = the second-order all-pass with Q 1/sqrt 2 (the same bilinear transform)
                split->ap2.design(detail::Biquad::allPass, crossovers[1], 0.0, 0.7071067811865476, rate());
                split->dryAp1.design(detail::Biquad::allPass, crossovers[0], 0.0, 0.7071067811865476, rate());
                split->dryAp2.design(detail::Biquad::allPass, crossovers[1], 0.0, 0.7071067811865476, rate());
            }
        }
        updateLatency();
        clear();
        if (paramsSet)
            applyParams(true);
    }

    void clear()
    {
        for (int c = 0; c < maxChannels; ++c)
        {
            audioOs[static_cast<size_t>(c)].clear();
            sideOs[static_cast<size_t>(c)].clear();
            audioDelay[static_cast<size_t>(c)].clear();
            sideDelay[static_cast<size_t>(c)].clear();
            pad[static_cast<size_t>(c)].clear();
            for (auto& e : eq[static_cast<size_t>(c)])
                e.clear();
            for (auto& d : detector[static_cast<size_t>(c)])
                d.clear();
            for (auto& w : ahead[static_cast<size_t>(c)])
                w.clear();
            for (auto& g : gain[static_cast<size_t>(c)])
                g.clear();
            for (auto& g : upGainState[static_cast<size_t>(c)])
                g.clear();
            saturation[static_cast<size_t>(c)].clear();
            audioSplit[static_cast<size_t>(c)].clear();
            sideSplit[static_cast<size_t>(c)].clear();
        }
        for (int c = 0; c < maxChannels; ++c)
        {
            kDry[static_cast<size_t>(c)].clear();
            kWet[static_cast<size_t>(c)].clear();
        }
        loudIn = loudOut = loudFast = dynamicDb = 0.0;
        floorEnv = floorPower = floorWeight = 0.0;
        longPower = std::pow(10.0, -18.0 / 10.0);
        fastPower = 0.0;
        levelOut = static_cast<float>(floorDb);
    }

    void applyParams(bool jump)
    {
        spec = &specOf(p.style);
        curve = CurveShape::of(p);
        const double r = rate();
        const double attack = std::max({ static_cast<double>(p.attackMs), spec->attackMinMs, 0.001 }) * 1e-3;
        const double release = std::max(static_cast<double>(p.releaseMs), 1.0) * 1e-3;
        aAttack = coefficient(attack, r);
        aRelease = coefficient(release, r);
        aAttack2 = coefficient(attack / twoPoleU(), r);
        aRelease2 = coefficient(release / twoPoleU(), r);
        aDetector = coefficient(spec->detectorMs * 1e-3, r);
        memory = spec->memory != noMemory ? spec->memory : p.autoRelease ? autoMemory : noMemory;
        aCharge = coefficient(memoryCharge[memory], r);
        aSlow = coefficient(release * memorySlow[memory], r);
        holdSamples = static_cast<int>(std::lround(std::clamp(static_cast<double>(p.holdMs), 0.0, 500.0) * 1e-3 * r));
        lookahead = std::clamp(static_cast<int>(std::lround(static_cast<double>(p.lookaheadMs) * 1e-3 * fs)), 0, maxLookaheadSamples);
        driveGain = std::pow(10.0, std::clamp(static_cast<double>(p.driveDb), 0.0, 36.0) / 20.0);
        autoGain = p.autoGain == CompressorParams::autoGainStatic ? autoGainDb(p) : 0.0;
        dynamic = p.autoGain == CompressorParams::autoGainDynamic;
        aLoud = coefficient(3.0, r);
        aLoudFast = coefficient(0.4, r);
        if (lookahead * factor + 1 != aheadLength)
        {
            aheadLength = lookahead * factor + 1;
            for (auto& lane : ahead)
                for (auto& w : lane)
                {
                    w.window = aheadLength;
                    w.clear();
                }
        }
        const int window = std::max(1, static_cast<int>(std::lround(spec->detectorMs * 1e-3 * r)));
        for (auto& lane : detector)
            for (auto& d : lane)
                if (d.window.window != window)
                {
                    d.window.window = window;
                    d.window.clear();
                }

        for (int b = 0; b < CompressorParams::bands; ++b)
        {
            const auto& band = p.sideChainEq[static_cast<size_t>(b)];
            eqOn[static_cast<size_t>(b)] = band.enabled;
            if (band.enabled && (jump || ! (band == eqDesigned[static_cast<size_t>(b)])))
            {
                for (auto& lane : eq)
                    lane[static_cast<size_t>(b)].design(band, fs);
                eqDesigned[static_cast<size_t>(b)] = band;
            }
        }

        auto balance = [](double db, double pan, bool right)
        {
            const double g = std::pow(10.0, db / 20.0);
            pan = std::clamp(pan, -1.0, 1.0);
            return g * (right ? std::min(1.0, 1.0 + pan) : std::min(1.0, 1.0 - pan));
        };
        const int ramp = static_cast<int>(0.02 * fs);
        const double targets[] = { balance(p.inputDb, p.inputPan, false), balance(p.inputDb, p.inputPan, true),
                                   balance(p.outputDb, p.outputPan, false), balance(p.outputDb, p.outputPan, true) };
        const double wet = std::pow(10.0, (static_cast<double>(p.wetDb) + autoGain) / 20.0);
        const double dry = p.dryDb <= -99.0f ? 0.0 : std::pow(10.0, static_cast<double>(p.dryDb) / 20.0);
        const double mix = std::clamp(static_cast<double>(p.mix), 0.0, 2.0);
        if (jump)
        {
            for (int c = 0; c < maxChannels; ++c)
            {
                inGain[static_cast<size_t>(c)].set(targets[c]);
                outGain[static_cast<size_t>(c)].set(targets[2 + c]);
            }
            wetGain.set(wet);
            dryGain.set(dry);
            mixRamp.set(mix);
        }
        else
        {
            for (int c = 0; c < maxChannels; ++c)
            {
                inGain[static_cast<size_t>(c)].to(targets[c], ramp);
                outGain[static_cast<size_t>(c)].to(targets[2 + c], ramp);
            }
            wetGain.to(wet, ramp);
            dryGain.to(dry, ramp);
            mixRamp.to(mix, ramp);
        }
        aLong = coefficient(3.0, fs);
        aFast = coefficient(0.05, fs);
        floorOn = p.noiseFloorDb > -99.0f;
        aFloorEnv = coefficient(0.05, fs);     // the peak follower lets go over 50 ms
        aFloorPower = coefficient(0.03, fs);   // the average over about 30 ms
        aFloorOpen = coefficient(0.001, fs);   // playing again: the boost is back at once
        aFloorClose = coefficient(0.15, fs);   // into the hiss: a soft fade, so note tails are not chopped
    }

    // --------------------------------------------------------------------------------------------- detection

    double level(DetectorState& d, double s) const
    {
        const double e = s * s;
        double power;
        switch (spec->detector)
        {
            case rmsDetector:
                d.power = e + aDetector * (d.power - e);
                power = d.power;
                break;
            case averageDetector:
            {
                const double a = std::abs(s);
                d.average = a + aDetector * (d.average - a);
                power = d.average * d.average;
                break;
            }
            case peakHoldDetector: power = d.window.push(static_cast<float>(e)); break;
            default: power = e; break;
        }
        return power > 1.0e-20 ? 10.0 * std::log10(power) : floorDb;
    }

    // --------------------------------------------------------------------------------------------- smoothing

    // Hold (PLAN 19.2): while the target is at or above the amount, the hold starts again; once the target falls,
    // the release waits holdSamples. True while it waits.
    bool holding(GainState& g, double target, double current) const
    {
        if (target > current - 1.0e-6)
        {
            g.hold = holdSamples;
            return false;
        }
        if (g.hold > 0)
        {
            --g.hold;
            return true;
        }
        return false;
    }

    // Feed-forward: from the target amount to the new amount.
    double smooth(GainState& g, double target)
    {
        double v;
        switch (spec->smoothing)
        {
            case decoupled:
            {
                // a release-only peak, then the attack one-pole both ways (Giannoulis et al., "smooth decoupled")
                if (! holding(g, target, g.v1))
                    g.v1 = target >= g.v1 ? target : target + aRelease * (g.v1 - target);
                v = g.v1 + aAttack * (g.v - g.v1);
                break;
            }
            case twoPole:
            {
                if (! holding(g, target, g.v1))
                    g.v1 = target + (target > g.v1 ? aAttack2 : aRelease2) * (g.v1 - target);
                const bool attack2 = g.v1 > g.v;
                v = g.v1 + (attack2 ? aAttack2 : aRelease2) * (g.v - g.v1);
                break;
            }
            case linearGain:
            {
                const double qt = std::exp(-target * ln10over20);
                if (! holding(g, target, g.v))
                    g.q = qt + (qt < g.q ? aAttack : aRelease) * (g.q - qt);
                v = -std::log(std::max(g.q, 1.0e-12)) / ln10over20;
                break;
            }
            case pumping:
            {
                // attack in dB; release as two poles on the linear gain (slow start, then a fast swell back)
                if (holding(g, target, g.v))
                    v = g.v;
                else if (target > g.v)
                {
                    v = target + aAttack * (g.v - target);
                    g.q = g.q1 = std::exp(-v * ln10over20);
                }
                else
                {
                    const double qt = std::exp(-target * ln10over20);
                    g.q1 = qt + aRelease2 * (g.q1 - qt);
                    g.q = g.q1 + aRelease2 * (g.q - g.q1);
                    v = -std::log(std::max(g.q, 1.0e-12)) / ln10over20;
                }
                break;
            }
            default:
            {
                v = holding(g, target, g.v) ? g.v : target + (target > g.v ? aAttack : aRelease) * (g.v - target);
                break;
            }
        }
        g.v = v;
        return withMemory(g, v, target);
    }

    // Auto release / opto memory (PLAN 19.2): the slow state charges toward the amount and releases toward the
    // target at its own, slower speed; the amount used is the larger of the two.
    double withMemory(GainState& g, double v, double target)
    {
        if (memory == noMemory)
            return v;
        if (v > g.slow)
            g.slow = v + aCharge * (g.slow - v);
        else if (target < g.slow)
            g.slow = target + aSlow * (g.slow - target);
        return std::max(v, g.slow);
    }

    // Feedback (PLAN 19.2): solve v = (1 - a) phi(max(v, slow)) + a v_prev for this very sample, where
    // phi(v) = F^-1(L - v) - (L - v) in [0, Range] is the target when the output is L - v. phi falls as v grows
    // (its slope is 1 - 1 / F' <= 0), so psi(v) = v - (1 - a) phi - a v_prev rises with a slope of at least 1: one
    // root. Newton on psi, kept inside a bracket; above the knee psi is a straight line, so one step lands on it.
    struct Phi
    {
        double value, slope;
    };
    Phi phi(GainState& g, double L, double v) const
    {
        const double y = L - v;
        const double x = curve.inverse(y, g.hint);
        if (! std::isfinite(x))
            return { curve.range, 0.0 };
        g.hint = x;
        const double d = x - y;
        if (d <= 0.0)
            return { 0.0, 0.0 };
        if (d >= curve.range)
            return { curve.range, 0.0 };
        return { d, 1.0 - 1.0 / std::max(curve.slope(x), 1.0e-300) };
    }

    double solveFeedback(GainState& g, double L)
    {
        const double prev = g.v;
        const double slowPrev = memory == noMemory ? -1.0e9 : g.slow;
        const double now = phi(g, L, std::max(prev, slowPrev)).value;
        const bool attack = now > prev;
        double v;
        if (holding(g, now, prev))
            v = prev;
        else
        {
            const double a = attack ? aAttack : aRelease;
            double lo = attack ? prev : a * prev;
            double hi = attack ? a * prev + (1.0 - a) * curve.range : prev;
            if (hi < lo)
                std::swap(lo, hi);
            v = std::clamp((1.0 - a) * now + a * prev, lo, hi);   // the answer if phi stayed where it is
            for (int i = 0; i < 60; ++i)
            {
                const bool above = v > slowPrev;
                const auto f = phi(g, L, above ? v : slowPrev);
                const double psi = v - (1.0 - a) * f.value - a * prev;
                if (std::abs(psi) < 1.0e-11)
                    break;
                if (psi < 0.0)
                    lo = v;
                else
                    hi = v;
                const double dpsi = 1.0 - (1.0 - a) * (above ? f.slope : 0.0);
                double next = v - psi / dpsi;
                if (! (next > lo && next < hi))
                    next = 0.5 * (lo + hi);
                const bool done = std::abs(next - v) < 1.0e-10 || hi - lo < 1.0e-10;
                v = next;
                if (done)
                    break;
            }
        }
        g.v = v;
        return memory == noMemory ? v : withMemory(g, v, phi(g, L, std::max(v, slowPrev)).value);
    }

    // The amount of a channel (and band) from its level: feed-forward or feedback.
    // Feedback styles: the loop is the style's curve, and the Upward stage runs feed-forward beside it (its own
    // smoothing, `up`), so a steady note still comes out on the sum of the two curves.
    double amount(GainState& g, GainState& up, double L, int band)
    {
        if (spec->feedback)
        {
            const double v = solveFeedback(g, L);
            if (! curve.upOn)
                return v;
            return std::clamp(v + smooth(up, -curve.upGain(L - v)), -curve.range, curve.range);
        }
        const double G = curve.gain(L, band);
        return smooth(g, spec->curve == expanderCurve ? G : -G);
    }
    double gainOf(double v) const { return spec->curve == expanderCurve ? v : -v; }

    // --------------------------------------------------------------------------------------------- one frame

    struct Lanes
    {
        bool ms = false;
        int procCount = 0, proc[2] {};   // the processed lanes
        int detOf[2] {};                 // the detector lane each processed lane listens to
        bool link = false;
    };

    Lanes lanes() const
    {
        Lanes l;
        if (channels < 2)
        {
            l.procCount = 1;
            l.proc[0] = 0;
            l.detOf[0] = 0;
            return l;
        }
        switch (p.channels)
        {
            case CompressorParams::midOnly: l = { true, 1, { 0, 0 }, { 0, 0 }, false }; break;
            case CompressorParams::sideOnly: l = { true, 1, { 1, 0 }, { 1, 0 }, false }; break;
            case CompressorParams::midToSide: l = { true, 1, { 1, 0 }, { 0, 0 }, false }; break;
            case CompressorParams::sideToMid: l = { true, 1, { 0, 0 }, { 1, 0 }, false }; break;
            case CompressorParams::midAndSide: l = { true, 2, { 0, 1 }, { 0, 1 }, true }; break;
            default: l = { false, 2, { 0, 1 }, { 0, 1 }, true }; break;
        }
        return l;
    }

    // a: the audio, s: the side chain (both late by their lookahead), at the processing rate. Returns the output in
    // o. gainDb / levelDb: for the meters.
    // floorBoost: how much of the boost (make-up and upward lift, in dB) the Floor takes back, 0 ... 1. wetDb: the
    // make-up in dB.
    void frame(const double* a, const double* s, double* o, const Lanes& lanes, double mix, double wet, double dry,
               double& meterGain, double& meterLevel, double floorBoost, double wetDb)
    {
        // the Floor: whatever the gain and the make-up lift above 0 dB, it takes back (as much as floorBoost says)
        auto underFloor = [floorBoost, wetDb](double g) { return floorBoost > 0.0 ? g - floorBoost * std::max(0.0, g + wetDb) : g; };
        double A[2] { a[0], channels > 1 ? a[1] : 0.0 }, S[2] { s[0], channels > 1 ? s[1] : 0.0 };
        if (lanes.ms)
        {
            const double am = 0.5 * (A[0] + A[1]), as = 0.5 * (A[0] - A[1]);
            const double sm = 0.5 * (S[0] + S[1]), ss = 0.5 * (S[0] - S[1]);
            A[0] = am, A[1] = as, S[0] = sm, S[1] = ss;
        }
        double out[2] { A[0], A[1] };   // lanes that are not processed pass unchanged
        double dryOf[2] { A[0], A[1] }, wetOf[2] { A[0], A[1] };   // for Auto gain Dynamic

        const bool multi = spec->curve == multibandCurve;
        const int nBands = multi ? bandsMax : 1;
        const double gainScale = mix > 1.0 ? mix : 1.0;
        const double wetShare = std::min(mix, 1.0);
        const bool characterOn = p.character != CompressorParams::off;

        // detector levels per detector lane and band, then the stereo link (in dB)
        double L[2][bandsMax] {};
        bool needed[2] { false, false };
        for (int i = 0; i < lanes.procCount; ++i)
            needed[lanes.detOf[i]] = true;
        for (int d = 0; d < 2; ++d)
        {
            if (! needed[d])
                continue;
            if (multi)
            {
                double sb[bandsMax];
                sideSplit[static_cast<size_t>(d)].bands(S[d], sb);
                for (int b = 0; b < bandsMax; ++b)
                    L[d][b] = level(detector[static_cast<size_t>(d)][static_cast<size_t>(b)], sb[b]);
            }
            else
                L[d][0] = level(detector[static_cast<size_t>(d)][0], S[d]);
            // lookahead (PLAN 19.2): the side chain runs D ahead, and the level is the loudest of those D, so the gain
            // is ready when a peak arrives and lets go only after it has passed
            if (aheadLength > 1)
                for (int b = 0; b < nBands; ++b)
                    L[d][b] = ahead[static_cast<size_t>(d)][static_cast<size_t>(b)].push(static_cast<float>(L[d][b]));
        }
        if (lanes.link && needed[0] && needed[1])
        {
            const double k = std::clamp(static_cast<double>(p.stereoLink), 0.0, 1.0);
            for (int b = 0; b < nBands; ++b)
            {
                const double top = std::max(L[0][b], L[1][b]);
                L[0][b] = (1.0 - k) * L[0][b] + k * top;
                L[1][b] = (1.0 - k) * L[1][b] + k * top;
            }
        }
        for (int d = 0; d < 2; ++d)
            if (needed[d])
                meterLevel = std::max(meterLevel, L[d][multi ? 1 : 0]);

        for (int i = 0; i < lanes.procCount; ++i)
        {
            const int c = lanes.proc[i], d = lanes.detOf[i];
            auto& sat = saturation[static_cast<size_t>(c)];
            double x = A[c];
            double compressed, dryLane, raw, measured;   // measured: without the Floor (for Auto gain Dynamic)
            if (multi)
            {
                double ab[bandsMax];
                audioSplit[static_cast<size_t>(c)].bands(x, ab);
                dryLane = audioSplit[static_cast<size_t>(c)].dry(x);
                compressed = 0.0;
                raw = 0.0;
                measured = 0.0;
                double strongest = 0.0;
                for (int b = 0; b < bandsMax; ++b)
                {
                    const double g = gainOf(amount(gain[static_cast<size_t>(c)][static_cast<size_t>(b)],
                                                   upGainState[static_cast<size_t>(c)][static_cast<size_t>(b)], L[d][b], b)) * gainScale;
                    const double heard = underFloor(g);
                    if (std::abs(heard) > std::abs(strongest))
                        strongest = heard;
                    const double hHeard = std::exp(heard * ln10over20);
                    const double shaped = characterOn && p.characterPre ? sat.process(ab[b], p.character, driveGain) : ab[b];
                    raw += ab[b] * hHeard;
                    compressed += shaped * hHeard;
                    measured += shaped * std::exp(g * ln10over20);
                }
                if (std::abs(strongest) > std::abs(meterGain))
                    meterGain = strongest;
            }
            else
            {
                dryLane = x;
                const double g = gainOf(amount(gain[static_cast<size_t>(c)][0], upGainState[static_cast<size_t>(c)][0], L[d][0], 1)) * gainScale;
                const double heard = underFloor(g);
                if (std::abs(heard) > std::abs(meterGain))
                    meterGain = heard;
                const double hHeard = std::exp(heard * ln10over20);
                const double shaped = characterOn && p.characterPre ? sat.process(x, p.character, driveGain) : x;
                raw = x * hHeard;
                compressed = shaped * hHeard;
                measured = shaped * std::exp(g * ln10over20);
            }
            if (characterOn && ! p.characterPre)
            {
                const double before = compressed;
                compressed = sat.process(compressed, p.character, driveGain);
                // one saturation state per lane: the measured path takes the same change (exact while no Floor acts)
                measured = measured == before ? compressed : before != 0.0 ? measured * (compressed / before) : measured;
            }
            dryOf[c] = dryLane;
            wetOf[c] = measured;

            if (p.audition && p.source != CompressorParams::trigger)
                out[c] = S[c];
            else if (p.delta)
                out[c] = dryLane - raw;
            else
                out[c] = wetShare * compressed * wet + (1.0 - wetShare) * dryLane + dry * dryLane;
        }
        // a lane that is not processed (Mid only: the side) passes unchanged, but Audition and Delta still apply
        for (int c = 0; c < channels; ++c)
        {
            const bool processed = lanes.proc[0] == c || (lanes.procCount > 1 && lanes.proc[1] == c);
            if (processed)
                continue;
            if (p.audition && p.source != CompressorParams::trigger)
                out[c] = S[c];
            else if (p.delta)
                out[c] = 0.0;
        }

        if (dynamic)
        {
            double in = 0.0, outPower = 0.0;
            for (int c = 0; c < channels; ++c)
            {
                const double di = kDry[static_cast<size_t>(c)].process(static_cast<float>(dryOf[c]));
                const double wo = kWet[static_cast<size_t>(c)].process(static_cast<float>(wetOf[c]));
                in += di * di;
                outPower += wo * wo;
            }
            loudFast = in + aLoudFast * (loudFast - in);
            if (loudFast > loudGate)
            {
                loudIn = in + aLoud * (loudIn - in);
                loudOut = outPower + aLoud * (loudOut - outPower);
            }
        }

        if (lanes.ms)
        {
            o[0] = out[0] + out[1];
            o[1] = out[0] - out[1];
        }
        else
        {
            o[0] = out[0];
            if (channels > 1)
                o[1] = out[1];
        }
    }

    // --------------------------------------------------------------------------------------------- block

    void process(const float* const* in, float* const* outPtr, int n, const float* const* sc, int scChannels)
    {
        if (static_cast<int>(gainOut.size()) < n)
            gainOut.resize(static_cast<size_t>(n));   // only if the host breaks its promise
        const Lanes ln = lanes();
        float up[2][detail::Oversampler::maxFactor], side[2][detail::Oversampler::maxFactor], res[2][detail::Oversampler::maxFactor];
        double blockLevel = floorDb;
        const bool useEq = p.source != CompressorParams::trigger;
        const double scGain = std::pow(10.0, std::clamp(static_cast<double>(p.sideChainDb), -60.0, 60.0) / 20.0);
        const double baseT = static_cast<double>(p.thresholdDb), baseTu = static_cast<double>(p.upThresholdDb);

        for (int i = 0; i < n; ++i)
        {
            float x[2] {}, s[2] {};
            for (int c = 0; c < channels; ++c)
                x[c] = static_cast<float>(in[c][i] * inGain[static_cast<size_t>(c)].next());
            for (int c = channels; c < maxChannels; ++c)
                inGain[static_cast<size_t>(c)].next();

            // side chain
            for (int c = 0; c < channels; ++c)
            {
                if (p.source == CompressorParams::internal)
                    s[c] = x[c];
                else if (sc != nullptr && scChannels > 0)
                    s[c] = sc[std::min(c, scChannels - 1)][i];
            }
            if (useEq)
                for (int b = 0; b < CompressorParams::bands; ++b)
                {
                    if (! eqOn[static_cast<size_t>(b)])
                        continue;
                    const int place = p.sideChainEq[static_cast<size_t>(b)].placement;
                    auto& e = eq;
                    if (channels < 2 || place == CompressorBand::stereo)
                    {
                        for (int c = 0; c < channels; ++c)
                            s[c] = e[static_cast<size_t>(c)][static_cast<size_t>(b)].process(s[c]);
                    }
                    else if (place == CompressorBand::left || place == CompressorBand::right)
                    {
                        const int c = place == CompressorBand::left ? 0 : 1;
                        s[c] = e[static_cast<size_t>(c)][static_cast<size_t>(b)].process(s[c]);
                    }
                    else
                    {
                        float m = 0.5f * (s[0] + s[1]), d = 0.5f * (s[0] - s[1]);
                        if (place == CompressorBand::mid)
                            m = e[0][static_cast<size_t>(b)].process(m);
                        else
                            d = e[1][static_cast<size_t>(b)].process(d);
                        s[0] = m + d;
                        s[1] = m - d;
                    }
                }
            for (int c = 0; c < channels; ++c)
                s[c] = static_cast<float>(s[c] * scGain);

            // auto threshold: the threshold follows the side chain's long-term level (only while it plays)
            if (p.autoThreshold)
            {
                double e = 0.0;
                for (int c = 0; c < channels; ++c)
                    e += static_cast<double>(s[c]) * s[c];
                e /= channels;
                fastPower = e + aFast * (fastPower - e);
                if (fastPower > 1.0e-6)
                    longPower = e + aLong * (longPower - e);
                const double shift = 10.0 * std::log10(std::max(longPower, 1.0e-20)) + 18.0;
                curve.T = baseT + shift;
                curve.Tu = baseTu + shift;
            }

            // lookahead: the audio waits the whole Max lookahead, the side chain the rest
            for (int c = 0; c < channels; ++c)
            {
                x[c] = audioDelay[static_cast<size_t>(c)].process(x[c], maxLookaheadSamples);
                s[c] = sideDelay[static_cast<size_t>(c)].process(s[c], maxLookaheadSamples - lookahead);
                audioOs[static_cast<size_t>(c)].upsample(x[c], up[c]);
                sideOs[static_cast<size_t>(c)].upsample(s[c], side[c]);
            }

            const double mix = mixRamp.next(), dry = dryGain.next();
            double wet = wetGain.next();
            if (dynamic)
            {
                if (loudIn > 1.0e-30 && loudOut > 1.0e-30)
                    dynamicDb = std::clamp(10.0 * std::log10(loudIn / loudOut), -24.0, 24.0);
                wet *= std::exp(dynamicDb * ln10over20);
            }

            // the Floor follows the input (the audio, not the side chain: the hiss is in the guitar)
            double floorBoost = 0.0;
            if (floorOn)
            {
                double peakIn = 0.0, powerIn = 0.0;
                for (int c = 0; c < channels; ++c)
                {
                    peakIn = std::max(peakIn, std::abs(static_cast<double>(x[c])));
                    powerIn = std::max(powerIn, static_cast<double>(x[c]) * x[c]);
                }
                floorEnv = peakIn > floorEnv ? peakIn : peakIn + aFloorEnv * (floorEnv - peakIn);
                floorPower = powerIn + aFloorPower * (floorPower - powerIn);
                // the hiss is judged by its average (its peaks are about 10 dB higher); a pick opens at once through
                // its peak, which jumps far more than that
                const double envDb = std::max(10.0 * std::log10(std::max(floorPower, 1.0e-20)),
                                              20.0 * std::log10(std::max(floorEnv, 1.0e-10)) - 12.0);
                // at the floor and under it: none of the boost; within 6 dB above it the boost fades in
                const double target = std::clamp((static_cast<double>(p.noiseFloorDb) + 6.0 - envDb) / 6.0, 0.0, 1.0);
                floorWeight = target + (target < floorWeight ? aFloorOpen : aFloorClose) * (floorWeight - target);
                if (target == 0.0 && floorWeight < 1.0e-6)
                    floorWeight = 0.0;   // above the floor the sound is exactly what it is without one
                floorBoost = floorWeight;
            }
            const double wetDb = 20.0 * std::log10(std::max(wet, 1.0e-10));
            double meterGain = 0.0;
            for (int k = 0; k < factor; ++k)
            {
                const double a[2] { up[0][k], channels > 1 ? up[1][k] : 0.0 };
                const double sd[2] { side[0][k], channels > 1 ? side[1][k] : 0.0 };
                double o[2] {};
                frame(a, sd, o, ln, mix, wet, dry, meterGain, blockLevel, floorBoost, wetDb);
                for (int c = 0; c < channels; ++c)
                    res[c][k] = pad[static_cast<size_t>(c)].process(static_cast<float>(o[c]), padSamples);
            }
            gainOut[static_cast<size_t>(i)] = static_cast<float>(meterGain);

            for (int c = 0; c < channels; ++c)
                outPtr[c][i] = static_cast<float>(audioOs[static_cast<size_t>(c)].downsample(res[c]) * outGain[static_cast<size_t>(c)].next());
            for (int c = channels; c < maxChannels; ++c)
                outGain[static_cast<size_t>(c)].next();
        }
        levelOut = static_cast<float>(blockLevel);
    }
};

// ================================================================================================= public

CompressorEngine::CompressorEngine() : impl(std::make_unique<Impl>()) {}
CompressorEngine::~CompressorEngine() = default;
CompressorEngine::CompressorEngine(CompressorEngine&&) noexcept = default;
CompressorEngine& CompressorEngine::operator=(CompressorEngine&&) noexcept = default;

void CompressorEngine::prepare(double sampleRate, int maxBlockSize, int channels, double maxLookaheadMs, int oversampling)
{
    impl->fs = sampleRate;
    impl->maxBlock = maxBlockSize;
    impl->channels = std::clamp(channels, 1, maxChannels);
    impl->maxLookaheadMs = maxLookaheadMs;
    impl->allocate();
    impl->factor = 0;   // force the new rate
    setOversampling(oversampling);
}

void CompressorEngine::setOversampling(int factor)
{
    factor = factor >= 32 ? 32 : factor >= 16 ? 16 : factor >= 8 ? 8 : factor >= 4 ? 4 : factor >= 2 ? 2 : 1;
    if (factor == impl->factor)
        return;
    impl->factor = factor;
    impl->configureRate();
}

void CompressorEngine::setMaxLookahead(double ms)
{
    if (ms == impl->maxLookaheadMs)
        return;
    impl->maxLookaheadMs = ms;
    impl->updateLatency();
    impl->clear();
    if (impl->paramsSet)
        impl->applyParams(true);
}

int CompressorEngine::oversampling() const { return impl->factor; }
int CompressorEngine::latencySamples() const { return impl->latency; }

void CompressorEngine::reset()
{
    impl->clear();
    if (impl->paramsSet)
        impl->applyParams(true);
}

void CompressorEngine::setParams(const CompressorParams& params)
{
    const bool first = ! impl->paramsSet;
    impl->p = params;
    impl->paramsSet = true;
    impl->applyParams(first);
}

void CompressorEngine::process(const float* const* in, float* const* out, int numSamples, const float* const* sideChain,
                               int sideChainChannels)
{
    if (! impl->paramsSet)
        setParams({});
    impl->process(in, out, numSamples, sideChain, sideChainChannels);
}

const float* CompressorEngine::gainDb() const { return impl->gainOut.data(); }
float CompressorEngine::sideChainLevelDb() const { return impl->levelOut; }

double CompressorEngine::staticCurve(const CompressorParams& params, double x)
{
    return x + CurveShape::of(params).gain(x, 1);
}

// Auto gain Static (PLAN 19.2): minus the average gain change for levels spread evenly from where the knee starts up to
// 0 dBFS (Simpson's rule). For a hard knee that is half the change at 0 dBFS. Lifts of the Upward stage below that
// are not counted: a fixed guess cannot know how quiet the playing gets (Dynamic measures it).
double CompressorEngine::autoGainDb(const CompressorParams& params)
{
    const auto c = CurveShape::of(params);
    const double lo = std::min(c.T - c.W / 2.0, 0.0);
    if (lo > -1.0e-9)
        return -c.gain(0.0, 1);
    constexpr int n = 4096;
    double sum = c.gain(lo, 1) + c.gain(0.0, 1);
    for (int i = 1; i < n; ++i)
        sum += (i % 2 == 1 ? 4.0 : 2.0) * c.gain(lo - lo * i / n, 1);
    return -sum / (3.0 * n);
}

float CompressorEngine::autoGainNowDb() const
{
    return static_cast<float>(impl->dynamic ? impl->dynamicDb : impl->autoGain);
}

double CompressorEngine::sideChainResponse(const CompressorParams& params, double freq, double sampleRate, int placement)
{
    double db = 0.0;
    for (const auto& band : params.sideChainEq)
        if (band.enabled && band.placement == placement)
        {
            EqBand e;
            e.design(band, sampleRate);
            db += e.responseDb(freq, sampleRate);
        }
    return db;
}

const char* CompressorEngine::styleName(int style) { return specOf(style).name; }
bool CompressorEngine::isFeedback(int style) { return specOf(style).feedback; }

void CompressorEngine::tempoGate(float* out, int numSamples, double sampleRate, double bpm, double beat, double period, double length)
{
    const double perSample = bpm / 60.0 / sampleRate;
    period = std::max(period, 1.0e-6);
    for (int i = 0; i < numSamples; ++i)
    {
        double phase = std::fmod((beat + i * perSample) / period, 1.0);
        if (phase < 0.0)
            phase += 1.0;
        out[i] = phase < length ? 1.0f : 0.0f;
    }
}

} // namespace tp
