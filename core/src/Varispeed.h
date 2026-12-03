#pragma once

// The varispeed delay line (PLAN.md 5.2, class Varispeed in reference/tp_ref.py): it reads the input slower
// (down-shift) or faster (up-shift) and jumps back at picks, in quiet moments, and where the delay runs out (a
// matched splice). Internal to tp_core; the Live and the Studio engine use it. Several channels share one read head.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace tp::detail
{

namespace varispeed
{
constexpr double pi = 3.14159265358979323846;

// Names as in Params of reference/tp_ref.py. Sizes in samples are for 48 kHz and scale with the rate.
constexpr int dMin = 12;            // smallest delay the interpolator allows (not scaled: it is the filter's reach)
constexpr int dMax = 960;           // forced splice above this (down-shift)
constexpr int rUp = 240;            // runway for up-shifts
constexpr int restA = 96;           // rest delay
constexpr int onsetFade = 48;
constexpr int spliceFade = 192;
constexpr int corrLen = 480;
constexpr int search = 1200;
constexpr int minJump = 240;
constexpr int idleTol = 96;

constexpr int taps = 16;
constexpr int phases = 64;

inline double besselI0(double x)
{
    double sum = 1.0, term = 1.0;
    for (int k = 1; k < 40; ++k)
    {
        term *= (x / (2.0 * k)) * (x / (2.0 * k));
        sum += term;
    }
    return sum;
}

inline int nextPow2(int n)
{
    int p = 1;
    while (p < n)
        p *= 2;
    return p;
}
} // namespace varispeed

using namespace varispeed;

struct Varispeed
{
    // sizes for this sample rate
    int dMaxS = dMax, rUpS = rUp, restS = restA, onsetFadeS = onsetFade, spliceFadeS = spliceFade;
    int corrLenS = corrLen, searchS = search, minJumpS = minJump, idleTolS = idleTol;

    double r = 1.0, rest = restA, d = restA, dOld = 0.0, dmaxEff = dMax;
    int fadeLeft = 0, fadeLen = 1;
    bool fadeEq = true;
    int jumpCount = 0;
    int untilCheck = 0;

    int channels = 0;
    int size = 1, mask = 0;                       // each ring is stored twice, so a window never wraps
    std::vector<std::vector<float>> rings;        // one per channel, and the channels' average when there are several
    std::vector<float> table;                     // interpolator: (phases + 1) rows of 16 taps
    std::vector<double> corr, energy;             // scratch for the splice search

    void prepare(double fs, int numChannels)
    {
        using namespace varispeed;
        const double k = fs / 48000.0;
        auto sc = [k](int n) { return std::max(1, static_cast<int>(std::lround(n * k))); };
        dMaxS = sc(dMax);
        rUpS = sc(rUp);
        restS = sc(restA);
        onsetFadeS = sc(onsetFade);
        spliceFadeS = sc(spliceFade);
        corrLenS = sc(corrLen);
        searchS = sc(search);
        minJumpS = sc(minJump);
        idleTolS = sc(idleTol);

        channels = numChannels;
        size = nextPow2(dMaxS * 2 + rUpS + searchS + corrLenS + 4 * taps);
        mask = size - 1;
        rings.assign(static_cast<size_t>(channels > 1 ? channels + 1 : 1), std::vector<float>(static_cast<size_t>(2 * size), 0.0f));
        corr.assign(static_cast<size_t>(searchS + 2), 0.0);
        energy.assign(static_cast<size_t>(searchS + corrLenS + 2), 0.0);

        table.assign(static_cast<size_t>((phases + 1) * taps), 0.0f);
        for (int p = 0; p <= phases; ++p)
        {
            const double fr = static_cast<double>(p) / phases;
            double row[taps], sum = 0.0;
            for (int t = 0; t < taps; ++t)
            {
                const double u = (t - (taps / 2 - 1)) - fr;
                const double q = u / (taps / 2);
                const double win = besselI0(8.0 * std::sqrt(std::clamp(1.0 - q * q, 0.0, 1.0))) / besselI0(8.0);
                const double sinc = u == 0.0 ? 1.0 : std::sin(pi * u) / (pi * u);
                row[t] = sinc * win;
                sum += row[t];
            }
            for (int t = 0; t < taps; ++t)
                table[static_cast<size_t>(p * taps + t)] = static_cast<float>(row[t] / sum);
        }
    }

    void setRatio(double ratio)
    {
        r = ratio;
        rest = restS + (r > 1.0 ? rUpS : 0);
    }

    void reset()
    {
        for (auto& ring : rings)
            std::fill(ring.begin(), ring.end(), 0.0f);
        d = rest;
        dOld = 0.0;
        dmaxEff = dMaxS;
        fadeLeft = 0;
        fadeLen = 1;
        fadeEq = true;
        jumpCount = 0;
        untilCheck = 0;
    }

    const float* ring(int ch) const { return rings[static_cast<size_t>(ch)].data(); }
    const float* searchRing() const { return rings.back().data(); }   // the average (or the only channel)

    void write(int ring, int64_t s, float v)
    {
        auto& b = rings[static_cast<size_t>(ring)];
        const auto i = static_cast<size_t>(s & mask);
        b[i] = v;
        b[i + static_cast<size_t>(size)] = v;
    }

    float read(const float* buf, double pos) const
    {
        const double ip = std::floor(pos);
        const double fp = (pos - ip) * phases;
        const int ph = std::min(static_cast<int>(fp), phases - 1);
        const float a = static_cast<float>(fp - ph);
        const float* t0 = table.data() + ph * taps;
        const float* t1 = t0 + taps;
        const float* x = buf + ((static_cast<int64_t>(ip) - (taps / 2 - 1)) & mask);
        float sum = 0.0f;
        for (int t = 0; t < taps; ++t)
            sum += x[t] * (t0[t] + a * (t1[t] - t0[t]));
        return sum;
    }

    void jumpTo(double target, int fade, bool eq = true)
    {
        if (std::abs(d - target) < 4.0)
            return;
        dOld = d;
        d = target;
        fadeLen = fadeLeft = fade;
        fadeEq = eq;
        ++jumpCount;
    }

    // Jump to where the past just before the new read point matches the past just before the old one.
    void forcedSplice(int64_t s)
    {
        const int di = static_cast<int>(std::nearbyint(d));
        int lo, hi;
        if (r < 1.0)
        {
            lo = dMin;
            hi = std::min(dMin + searchS, di - minJumpS);
        }
        else
        {
            lo = static_cast<int>(rest);
            hi = lo + searchS;
        }
        if (hi <= lo)
        {
            jumpTo(rest, onsetFadeS);
            return;
        }
        const int lc = corrLenS;
        const float* buf = searchRing();
        const float* ref = buf + ((s - di - lc) & mask);
        const float* strip = buf + ((s - hi - lc) & mask);
        const int count = hi - lo + 1;              // candidate j <-> d' = hi - j

        double refEnergy = 0.0;
        for (int i = 0; i < lc; ++i)
            refEnergy += static_cast<double>(ref[i]) * ref[i];
        double e = 0.0;
        for (int i = 0; i < lc; ++i)
            e += static_cast<double>(strip[i]) * strip[i];
        double best = -1e30;
        for (int j = 0; j < count; ++j)
        {
            if (j > 0)
                e += static_cast<double>(strip[j + lc - 1]) * strip[j + lc - 1] - static_cast<double>(strip[j - 1]) * strip[j - 1];
            double num = 0.0;
            const float* a = strip + j;
            for (int i = 0; i < lc; ++i)
                num += static_cast<double>(a[i]) * ref[i];
            const double c = num / std::sqrt(refEnergy * std::max(e, 0.0) + 1e-20);
            corr[static_cast<size_t>(j)] = c;
            best = std::max(best, c);
        }
        // only true peaks of the match curve count; a point on the slope of a peak would shift the phase a little
        // at every splice (a pitch error). Among near-equal ones the smallest delay wins.
        int pick = count - 1;
        for (int j = count - 1; j >= 0; --j)
        {
            const double c = corr[static_cast<size_t>(j)];
            const bool isMax = j == 0 || j == count - 1
                            || (c >= corr[static_cast<size_t>(j - 1)] && c >= corr[static_cast<size_t>(j + 1)]);
            if (isMax && c >= best - 0.02)
            {
                pick = j;
                break;
            }
        }
        double frac = 0.0;
        if (pick > 0 && pick < count - 1)
        {
            const double c0 = corr[static_cast<size_t>(pick - 1)], c1 = corr[static_cast<size_t>(pick)], c2 = corr[static_cast<size_t>(pick + 1)];
            const double curve = c0 - 2.0 * c1 + c2;
            if (curve < 0.0)
                frac = 0.5 * (c0 - c2) / curve;
        }
        dOld = d;
        d = d - (di - (hi - (pick + frac)));       // keeps the fractional part
        fadeLen = fadeLeft = spliceFadeS;
        fadeEq = corr[static_cast<size_t>(pick)] < 0.5;
        ++jumpCount;
    }

    // Up-shifts splice early enough that the old head, still moving during the crossfade, stays dMin behind
    // "now". (The reference lets it run on into samples that have not arrived; it had the whole block.)
    double lowest() const { return r > 1.0 ? dMin + spliceFadeS * (r - 1.0) : dMin; }

    // The checks the reference makes at the start of each of its segments. hopLeft: samples to the end of the step.
    void checkpoint(int64_t s, bool onset, bool idle, int hopLeft)
    {
        const double step = 1.0 - r;
        if (onset)
            jumpTo(rest, onsetFadeS);
        else if (fadeLeft == 0)
        {
            if ((step > 0.0 && d > dmaxEff) || (step < 0.0 && d < lowest()))
                forcedSplice(s);
            else if (idle && std::abs(d - rest) > idleTolS)
                jumpTo(rest, onsetFadeS);
        }
        double seg = hopLeft;
        if (fadeLeft > 0)
            seg = std::min(seg, static_cast<double>(fadeLeft));
        else if (step > 0.0)
            seg = std::min(seg, std::ceil((dmaxEff - d) / step) + 1.0);
        else if (step < 0.0)
            seg = std::min(seg, std::ceil((d - lowest()) / -step) + 1.0);
        untilCheck = std::max(static_cast<int>(seg), 1);
    }

    float output(int ch, int64_t s) const
    {
        const float* buf = ring(ch);
        float out = read(buf, static_cast<double>(s) - d);
        if (fadeLeft > 0)
        {
            const float old = read(buf, static_cast<double>(s) - dOld);
            const double g = static_cast<double>(fadeLen - fadeLeft + 1) / fadeLen;
            if (fadeEq)
                out = static_cast<float>(std::sin(0.5 * pi * g) * out + std::cos(0.5 * pi * g) * old);
            else
                out = static_cast<float>(g * out + (1.0 - g) * old);
        }
        return out;
    }

    void advance()
    {
        const double step = 1.0 - r;
        if (fadeLeft > 0)
        {
            dOld += step;
            --fadeLeft;
        }
        d += step;
        --untilCheck;
    }
};

} // namespace tp::detail
