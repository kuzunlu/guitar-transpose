#include "TestSignals.h"

#include "Biquad.h"
#include "tp/ReverbEngine.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>
#include <complex>
#include <cstdio>

using namespace tp::test;

namespace
{
constexpr double fs = 48000.0;

struct Stereo
{
    Signal left, right;
};

Stereo run(tp::ReverbEngine& r, const Signal& inL, const Signal& inR, int blockSize = 256)
{
    Stereo out { Signal(inL.size()), Signal(inL.size()) };
    for (size_t start = 0; start < inL.size(); start += static_cast<size_t>(blockSize))
    {
        const int n = static_cast<int>(std::min<size_t>(static_cast<size_t>(blockSize), inL.size() - start));
        const float* i[] = { inL.data() + start, inR.data() + start };
        float* o[] = { out.left.data() + start, out.right.data() + start };
        r.process(i, o, n);
    }
    return out;
}

tp::ReverbParams wetOnly()
{
    tp::ReverbParams p;
    p.mix = 1.0f;
    p.brightness = 1.0f;
    return p;
}

// Impulse response of both sides, from an impulse in both inputs.
Stereo impulse(const tp::ReverbParams& p, double seconds)
{
    tp::ReverbEngine r;
    r.prepare(fs, 256);
    r.setParams(p);
    Signal x(static_cast<size_t>(fs * seconds), 0.0f);
    x[0] = 1.0f;
    return run(r, x, x);
}

// Decay time (T60) of the late reverb in one band, by backward integration and a straight-line fit of the decay
// curve from -10 to -40 dB (the early reflections are left out). bandOctaves: 1 = octave band, 1/3 = third.
double decayTime(const Stereo& ir, double centre, double bandOctaves = 1.0)
{
    const double edge = std::pow(2.0, 0.5 * bandOctaves);
    tp::detail::Biquad h1, l1;
    h1.design(tp::detail::Biquad::highPass, centre / edge, 0, 0.7071, fs);
    l1.design(tp::detail::Biquad::lowPass, centre * edge, 0, 0.7071, fs);
    std::vector<double> e(ir.left.size());
    for (int ch = 0; ch < 2; ++ch)
    {
        // 8th order on each side (48 dB per octave), so neighbours that ring longer do not leak in
        std::array<tp::detail::Biquad, 8> f { h1, h1, h1, h1, l1, l1, l1, l1 };
        const auto& x = ch == 0 ? ir.left : ir.right;
        for (size_t n = 0; n < x.size(); ++n)
        {
            float v = x[n];
            for (auto& q : f)
                v = q.process(v);
            e[n] += static_cast<double>(v) * v;
        }
    }
    for (size_t n = e.size() - 1; n > 0; --n)   // Schroeder backward integral
        e[n - 1] += e[n];
    const double total = e[0];
    double sx = 0.0, sy = 0.0, sxx = 0.0, sxy = 0.0, count = 0.0;
    for (size_t n = 0; n < e.size(); n += 16)
    {
        const double db = 10.0 * std::log10(e[n] / total + 1e-30);
        if (db > -10.0)
            continue;
        if (db < -40.0)
            break;
        const double t = n / fs;
        sx += t; sy += db; sxx += t * t; sxy += t * db; count += 1.0;
    }
    const double slope = (count * sxy - sx * sy) / (count * sxx - sx * sx);   // dB per second
    return count > 4 ? -60.0 / slope : -1.0;
}
} // namespace

TEST_CASE("Reverb: safe before prepare(), and Mix 0 passes the input through untouched")
{
    tp::ReverbEngine r;
    Signal a(64, 0.5f), b(64, 0.25f);
    const float* i[] = { a.data(), a.data() };
    float* o[] = { b.data(), b.data() };
    r.process(i, o, 64);
    r.reset();
    CHECK(b[0] == 0.25f);

    r.prepare(fs, 256);
    auto p = wetOnly();
    p.mix = 0.0f;
    r.setParams(p);
    const auto in = noise(48000);
    const auto out = run(r, in, in);
    CHECK(out.left == in);
    CHECK(out.right == in);
}

TEST_CASE("Reverb: Mix keeps the dry whole up to 50 % and the reverb whole from 50 %, like the Delay")
{
    const auto in = noise(48000);
    auto at = [&in](float mix)
    {
        tp::ReverbEngine r;
        r.prepare(fs, 256);
        auto p = wetOnly();
        p.mix = mix;
        r.setParams(p);
        return run(r, in, in);
    };
    const auto wet = at(1.0f), quarter = at(0.25f), half = at(0.5f), threeQuarters = at(0.75f);
    double worst = 0.0;
    for (size_t n = 4800; n < in.size(); ++n)   // after the first 0.1 s (the controls ramp in)
    {
        worst = std::max(worst, std::abs((double) quarter.left[n] - (in[n] + 0.5 * wet.left[n])));
        worst = std::max(worst, std::abs((double) half.left[n] - (in[n] + wet.left[n])));
        worst = std::max(worst, std::abs((double) threeQuarters.right[n] - (0.5 * in[n] + wet.right[n])));
    }
    CHECK(worst < 1e-4);
}

TEST_CASE("Reverb: the measured decay time per octave follows the target, in every style")
{
    const auto style = GENERATE(0, 1, 2, 3, 4, 5, 6);   // Reverse has its own test: its swell is not a decay
    const auto space = GENERATE(0.2f, 0.5f, 0.8f);
    const char* names[] = { "Modern", "Vintage", "Plate", "Chamber", "Spring", "Shimmer", "Cloud" };
    auto p = wetOnly();
    p.style = style;
    p.space = space;
    p.shimmerAmount = 0.0f;   // the pitched share moves energy to other bands; its own test is below
    const double longest = tp::ReverbEngine::targetDecay(p, 125.0);
    const auto ir = impulse(p, 1.0 + 1.0 * longest);

    for (double f : { 125.0, 250.0, 500.0, 1000.0, 2000.0, 4000.0 })
    {
        const double target = tp::ReverbEngine::targetDecay(p, f);
        const double measured = decayTime(ir, f);
        std::printf("  %-7s Space %.0f %%, %5.0f Hz: target %.2f s, measured %.2f s (%+.0f %%)\n", names[style], 100.0 * space,
                    f, target, measured, 100.0 * (measured / target - 1.0));
        // a short ring of few cycles is hard to measure; so is a spring near its top, where the chirp is steepest
        const double tolerance = target * f < 60.0 || (style == tp::ReverbParams::spring && f > 3000.0) ? 0.3 : 0.2;
        CHECK(measured > (1.0 - tolerance) * target);
        CHECK(measured < (1.0 + tolerance) * target);
    }
}

TEST_CASE("Reverb: Decay Rate EQ and Brightness shape the decay")
{
    auto p = wetOnly();
    p.space = 0.6f;
    p.decayEq[0] = { true, tp::DecayBand::bell, 1000.0f, 0.4f, 0.7f };   // the mids die 2.5x faster
    auto ir = impulse(p, 6.0);
    const double mid = decayTime(ir, 1000.0, 1.0 / 3.0), low = decayTime(ir, 250.0, 1.0 / 3.0);
    std::printf("  bell 40 %% at 1 kHz: 1 kHz %.2f s (target %.2f), 250 Hz %.2f s (target %.2f)\n", mid,
                tp::ReverbEngine::targetDecay(p, 1000.0), low, tp::ReverbEngine::targetDecay(p, 250.0));
    CHECK(mid < 0.6 * low);
    CHECK(mid > 0.8 * tp::ReverbEngine::targetDecay(p, 1000.0));
    CHECK(mid < 1.2 * tp::ReverbEngine::targetDecay(p, 1000.0));

    p.decayEq[0].enabled = false;
    p.brightness = 0.0f;
    ir = impulse(p, 6.0);
    const double high = decayTime(ir, 4000.0), base = decayTime(ir, 250.0);
    std::printf("  brightness 0: 4 kHz %.2f s, 250 Hz %.2f s\n", high, base);
    CHECK(high < 0.4 * base);
}

TEST_CASE("Reverb: Freeze holds the tail, in every style")
{
    const auto style = GENERATE(0, 1, 2, 3, 4, 5, 6, 7);
    tp::ReverbEngine r;
    r.prepare(fs, 256);
    auto p = wetOnly();
    p.style = style;
    p.space = 0.5f;
    r.setParams(p);
    const auto burst = noise(static_cast<int>(fs), 0.3f);
    run(r, burst, burst);

    p.freeze = true;
    r.setParams(p);
    const Signal silence(static_cast<size_t>(fs * 5), 0.0f);
    const auto out = run(r, silence, silence);
    const double first = rms(out.left, static_cast<size_t>(fs * 0.5), static_cast<size_t>(fs * 1.5));
    const double last = rms(out.left, static_cast<size_t>(fs * 4.0), static_cast<size_t>(fs * 5.0));
    std::printf("  style %d frozen tail: %.1f dB after 1 s, %.1f dB after 4.5 s\n", style, toDb(first), toDb(last));
    REQUIRE(allFinite(out.left));
    CHECK(first > 1e-3);
    CHECK(std::abs(toDb(last / first)) < 3.0);
}

TEST_CASE("Reverb: Stereo Width 0 is mono, 100 % keeps the sides apart, 50 % cross-feeds")
{
    const auto left = noise(static_cast<int>(fs * 2), 0.3f);
    const Signal none(left.size(), 0.0f);
    auto measure = [&](float width)
    {
        tp::ReverbEngine r;
        r.prepare(fs, 256);
        auto p = wetOnly();
        p.width = width;
        r.setParams(p);
        return run(r, left, none);
    };

    auto out = measure(0.0f);
    CHECK(out.left == out.right);

    out = measure(1.0f);
    const double apart = toDb(rms(out.right, 0, left.size()) / rms(out.left, 0, left.size()));
    out = measure(0.5f);
    const double crossed = toDb(rms(out.right, 0, left.size()) / rms(out.left, 0, left.size()));
    std::printf("  left input only: right side %.1f dB at 100 %%, %.1f dB at 50 %%\n", apart, crossed);
    CHECK(apart < -60.0);
    CHECK(crossed > -3.0);
}

TEST_CASE("Reverb: stays stable at the extremes, and short and long spaces are about as loud")
{
    const auto in = noise(static_cast<int>(fs * 8), 1.0f);
    tp::ReverbEngine r;
    r.prepare(fs, 256);
    auto p = wetOnly();
    p.space = 1.0f;
    p.decayRate = 4.0f;
    p.thickness = 1.0f;
    p.character = 1.0f;
    p.decayEq[0] = { true, tp::DecayBand::lowShelf, 200.0f, 4.0f, 0.7f };
    r.setParams(p);
    const auto out = run(r, in, in);
    REQUIRE(allFinite(out.left));
    double peak = 0.0;
    for (float v : out.left)
        peak = std::max(peak, static_cast<double>(std::abs(v)));
    std::printf("  extremes: peak %.2f\n", peak);
    CHECK(peak < 20.0);

    for (int style = 0; style < tp::ReverbParams::styles; ++style)
    {
        double level[2];
        for (int k = 0; k < 2; ++k)
        {
            tp::ReverbEngine e;
            e.prepare(fs, 256);
            auto q = wetOnly();
            q.style = style;
            q.space = k == 0 ? 0.1f : 0.9f;
            e.setParams(q);
            const auto o = run(e, in, in);
            level[k] = toDb(rms(o.left, static_cast<size_t>(fs * 4), o.left.size()) / rms(in, 0, in.size()));
        }
        std::printf("  style %d, wet level for noise: Space 10 %% %.1f dB, Space 90 %% %.1f dB\n", style, level[0], level[1]);
        CHECK(std::abs(level[0] - level[1]) < 9.0);
        CHECK(std::abs(level[0]) < 3.0);   // the styles are about equally loud
    }
}

// Pink noise (-3 dB per octave, closer to a guitar than white noise), Paul Kellet's filter.
Signal pink(int length, float amplitude)
{
    const auto white = noise(length, 1.0f, 999);
    Signal x(white.size());
    double b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0;
    for (size_t n = 0; n < white.size(); ++n)
    {
        const double w = white[n];
        b0 = 0.99886 * b0 + w * 0.0555179; b1 = 0.99332 * b1 + w * 0.0750759; b2 = 0.96900 * b2 + w * 0.1538520;
        b3 = 0.86650 * b3 + w * 0.3104856; b4 = 0.55000 * b4 + w * 0.5329522; b5 = -0.7616 * b5 - w * 0.0168980;
        x[n] = static_cast<float>(amplitude * 0.11 * (b0 + b1 + b2 + b3 + b4 + b5 + b6 + w * 0.5362));
        b6 = w * 0.115926;
    }
    return x;
}

TEST_CASE("Reverb EQ: a cut works on the reverb sound, and on the side only it leaves the mid alone")
{
    const auto in = pink(static_cast<int>(fs * 3), 0.3f);
    auto render = [&](const tp::ReverbParams& p)
    {
        tp::ReverbEngine r;
        r.prepare(fs, 256);
        r.setParams(p);
        return run(r, in, in);
    };
    auto p = wetOnly();
    const auto plain = render(p);
    p.outputEq[0] = { true, tp::OutputEqBand::highCut, 2000.0f, 0.0f, 0.7071f, 48, tp::OutputEqBand::stereo };
    const auto cut = render(p);
    const double plainDb = toDb(rms(plain.left, static_cast<size_t>(fs), in.size()));
    const double cutDb = toDb(rms(cut.left, static_cast<size_t>(fs), in.size()));
    std::printf("  high cut 2 kHz 48 dB/oct, %.1f dB against %.1f dB\n", cutDb, plainDb);
    CHECK(cutDb < plainDb - 1.5);   // no level correction; most of pink noise's power is below 2 kHz (about -2 dB)

    // an EQ on the side only: the mid stays exactly the same, the side drops
    p.outputEq[0] = { true, tp::OutputEqBand::highCut, 300.0f, 0.0f, 0.7071f, 48, tp::OutputEqBand::side };
    const auto sideCut = render(p);
    double mm = 0.0, mp = 0.0, pp = 0.0, sidePlain = 0.0, sideCutEnergy = 0.0;
    for (size_t n = static_cast<size_t>(fs); n < in.size(); ++n)
    {
        const double a = plain.left[n] + plain.right[n], b = sideCut.left[n] + sideCut.right[n];
        mm += b * b; mp += a * b; pp += a * a;
        sidePlain += std::pow(plain.left[n] - plain.right[n], 2.0);
        sideCutEnergy += std::pow(sideCut.left[n] - sideCut.right[n], 2.0);
    }
    const double g = mp / pp;                      // 1: nothing changes the level of the mid
    const double midError = 10.0 * std::log10(std::max(mm - 2.0 * g * mp + g * g * pp, 1e-30) / mm);
    const double sideDrop = 10.0 * std::log10(sideCutEnergy / (g * g * sidePlain));
    std::printf("  side-only high cut: mid unchanged to %.0f dB, side %.1f dB lower\n", midError, sideDrop);
    CHECK(midError < -60.0);
    CHECK(sideDrop < -3.0);   // about a third of the side's energy is below 300 Hz
}

TEST_CASE("Reverb: ducking lowers the reverb while the input plays, the Auto Gate cuts it after")
{
    Signal in(static_cast<size_t>(fs * 4), 0.0f);
    const auto burst = noise(static_cast<int>(fs * 2), 0.3f);
    std::copy(burst.begin(), burst.end(), in.begin());   // 2 s of playing, then 2 s of silence
    auto render = [&](const tp::ReverbParams& p)
    {
        tp::ReverbEngine r;
        r.prepare(fs, 256);
        r.setParams(p);
        return run(r, in, in);
    };
    auto p = wetOnly();
    p.space = 0.7f;
    const auto plain = render(p);
    p.ducking = 1.0f;
    const auto ducked = render(p);
    const auto during = [&](const Stereo& s) { return toDb(rms(s.left, static_cast<size_t>(fs), static_cast<size_t>(fs * 2))); };
    const auto after = [&](const Stereo& s) { return toDb(rms(s.left, static_cast<size_t>(fs * 2.6), static_cast<size_t>(fs * 3))); };
    std::printf("  ducking: while playing %.1f dB (plain %.1f), after %.1f dB (plain %.1f)\n", during(ducked), during(plain),
                after(ducked), after(plain));
    CHECK(during(ducked) < during(plain) - 10.0);
    CHECK(after(ducked) > after(plain) - 3.0);

    p.ducking = 0.0f;
    p.gate = true;
    p.gateHoldMs = 100.0f;
    const auto gated = render(p);
    std::printf("  gate: while playing %.1f dB, 0.5 s after %.1f dB (plain %.1f)\n", during(gated),
                toDb(rms(gated.left, static_cast<size_t>(fs * 2.5), static_cast<size_t>(fs * 3))),
                toDb(rms(plain.left, static_cast<size_t>(fs * 2.5), static_cast<size_t>(fs * 3))));
    CHECK(std::abs(during(gated) - during(plain)) < 1.0);
    CHECK(rms(gated.left, static_cast<size_t>(fs * 2.5), static_cast<size_t>(fs * 3)) < 1e-2 * rms(plain.left, static_cast<size_t>(fs * 2.5), static_cast<size_t>(fs * 3)));
}

TEST_CASE("Reverb: input and output level and pan")
{
    tp::ReverbEngine r;
    r.prepare(fs, 256);
    auto p = wetOnly();
    p.mix = 0.0f;
    p.inputDb = -6.0f;
    p.outputPan = 1.0f;   // all to the right
    r.setParams(p);
    const auto in = noise(4800, 0.5f);
    const auto out = run(r, in, in);
    CHECK(rms(out.left, 0, in.size()) < 1e-9);
    CHECK(std::abs(toDb(rms(out.right, 0, in.size()) / rms(in, 0, in.size())) + 6.0) < 0.01);
}

TEST_CASE("Reverb Spring: every echo is a chirp, the highs come later than the lows")
{
    auto p = wetOnly();
    p.style = tp::ReverbParams::spring;
    p.space = 1.0f;   // the longest spring: its first echo comes after 55 ms
    const auto ir = impulse(p, 0.3);
    // where the energy of the first echo sits in time, in a low and a high band
    auto arrival = [&](double centre)
    {
        tp::detail::Biquad h, l;
        h.design(tp::detail::Biquad::highPass, centre / 1.41, 0, 0.7071, fs);
        l.design(tp::detail::Biquad::lowPass, centre * 1.41, 0, 0.7071, fs);
        std::array<tp::detail::Biquad, 8> f { h, h, h, h, l, l, l, l };
        double sum = 0.0, weighted = 0.0;
        const auto first = static_cast<size_t>(fs * 0.05);   // the direct chirp, before the first echo
        for (size_t n = 0; n < first; ++n)
        {
            float v = ir.left[n];
            for (auto& q : f)
                v = q.process(v);
            sum += static_cast<double>(v) * v;
            weighted += static_cast<double>(v) * v * n;
        }
        return 1000.0 * weighted / sum / fs;   // ms
    };
    const double low = arrival(500.0), high = arrival(4000.0);
    std::printf("  spring direct chirp: 500 Hz at %.1f ms, 4 kHz at %.1f ms\n", low, high);
    CHECK(high > low + 8.0);
}

TEST_CASE("Reverb Shimmer: the tail climbs by the pitch, and Shimmer 0 does not")
{
    const auto tone = sine(220.0, fs, static_cast<int>(fs * 0.5), 0.3f);
    // energy near a frequency in the tail, after the input stops
    auto tailAt = [&](float amount, double freq)
    {
        tp::ReverbEngine r;
        r.prepare(fs, 256);
        auto p = wetOnly();
        p.style = tp::ReverbParams::shimmer;
        p.space = 0.7f;
        p.shimmerAmount = amount;
        p.shimmerPitch = 12.0f;
        r.setParams(p);
        Signal x(static_cast<size_t>(fs * 3), 0.0f);
        std::copy(tone.begin(), tone.end(), x.begin());
        const auto out = run(r, x, x);
        tp::detail::Biquad h, l;
        h.design(tp::detail::Biquad::highPass, freq / 1.2, 0, 0.7071, fs);
        l.design(tp::detail::Biquad::lowPass, freq * 1.2, 0, 0.7071, fs);
        std::array<tp::detail::Biquad, 8> f { h, h, h, h, l, l, l, l };
        double e = 0.0;
        for (size_t n = 0; n < out.left.size(); ++n)
        {
            float v = out.left[n];
            for (auto& q : f)
                v = q.process(v);
            if (n > static_cast<size_t>(fs * 1.0))
                e += static_cast<double>(v) * v;
        }
        REQUIRE(allFinite(out.left));
        return e;
    };
    const double without = toDb(std::sqrt(tailAt(0.0f, 440.0) / tailAt(0.0f, 220.0)));
    const double with = toDb(std::sqrt(tailAt(1.0f, 440.0) / tailAt(1.0f, 220.0)));
    std::printf("  shimmer: octave above against the note in the tail: %.1f dB at Shimmer 0, %.1f dB at 100 %%\n", without, with);
    CHECK(without < -20.0);
    CHECK(with > without + 15.0);

    // stays bounded at the extremes: full shimmer, an octave up and two, the longest space
    for (float pitch : { 12.0f, 24.0f, -12.0f })
    {
        tp::ReverbEngine r;
        r.prepare(fs, 256);
        auto p = wetOnly();
        p.style = tp::ReverbParams::shimmer;
        p.space = 1.0f;
        p.decayRate = 4.0f;
        p.shimmerAmount = 1.0f;
        p.shimmerPitch = pitch;
        r.setParams(p);
        const auto in = noise(static_cast<int>(fs * 8), 1.0f);
        const auto out = run(r, in, in);
        REQUIRE(allFinite(out.left));
        const double first = rms(out.left, static_cast<size_t>(fs * 2), static_cast<size_t>(fs * 4));
        const double last = rms(out.left, static_cast<size_t>(fs * 6), static_cast<size_t>(fs * 8));
        std::printf("  shimmer %+.0f st at the extremes: %.1f dB, then %.1f dB\n", pitch, toDb(first), toDb(last));
        CHECK(toDb(last / first) < 3.0);   // not growing
        CHECK(toDb(last) < 12.0);
    }
}

namespace
{
// How much the tones of the tail stick out: the spectrum from 300 to 3000 Hz against its own local mean, as a spread in
// dB. Smooth noise, the best a tail can be, gives 5.6; a tail of separate ringing tones gives much more.
double ringing(const tp::ReverbParams& params)
{
    const auto ir = impulse(params, 1.0);
    const double t60 = tp::ReverbEngine::targetDecay(params, 1000.0);
    constexpr int n = 32768;
    std::vector<std::complex<double>> a(n);
    for (int i = 0; i < n; ++i)   // from 0.12 s, with the decay taken out
        a[static_cast<size_t>(i)] = ir.left[static_cast<size_t>(0.12 * fs) + static_cast<size_t>(i)] * std::pow(10.0, 3.0 * i / fs / t60)
                                    * (0.5 - 0.5 * std::cos(6.283185307179586 * i / n));
    for (int i = 1, j = 0; i < n; ++i)   // FFT
    {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
            std::swap(a[static_cast<size_t>(i)], a[static_cast<size_t>(j)]);
    }
    for (int len = 2; len <= n; len *= 2)
        for (int k = 0; k < len / 2; ++k)
        {
            const auto w = std::polar(1.0, -6.283185307179586 * k / len);
            for (int i = k; i < n; i += len)
            {
                const auto u = a[static_cast<size_t>(i)], v = a[static_cast<size_t>(i + len / 2)] * w;
                a[static_cast<size_t>(i)] = u + v;
                a[static_cast<size_t>(i + len / 2)] = u - v;
            }
        }
    const int from = static_cast<int>(300.0 * n / fs), to = static_cast<int>(3000.0 * n / fs);
    std::vector<double> sums { 0.0 };
    for (int k = 0; k < to + 300; ++k)
        sums.push_back(sums.back() + std::norm(a[static_cast<size_t>(k)]));
    double mean = 0.0, square = 0.0;
    for (int k = from; k < to; ++k)
    {
        const int lo = std::max(0, k - 200), hi = k + 200;
        const double local = (sums[static_cast<size_t>(hi)] - sums[static_cast<size_t>(lo)]) / (hi - lo);
        const double db = 10.0 * std::log10(std::norm(a[static_cast<size_t>(k)]) / local + 1e-12);
        mean += db / (to - from);
        square += db * db / (to - from);
    }
    return std::sqrt(square - mean * mean);
}

double energy(const Signal& x, double fromMs, double toMs)
{
    return std::pow(rms(x, static_cast<size_t>(fromMs * 1e-3 * fs), static_cast<size_t>(toMs * 1e-3 * fs)), 2.0);
}
} // namespace

TEST_CASE("Reverb: the tail is smooth, not a set of ringing tones")
{
    // before 0.8.0, at Space 50 %: Modern 18.7, Plate 21.5, Chamber 20.1, Shimmer 8.6
    for (int style : { 0, 2, 3, 5, 6 })
        for (float space : { 0.5f, 0.8f })
        {
            auto p = wetOnly();
            p.style = style;
            p.space = space;
            p.shimmerAmount = 0.0f;
            const double spread = ringing(p);
            std::printf("  style %d, Space %.0f %%: spread %.1f dB (noise 5.6)\n", style, 100.0 * space, spread);
            CHECK(spread < 9.0);
        }
}

TEST_CASE("Reverb: the highs ring as long as they should")
{
    // before 0.8.0 at Space 80 %: 8 kHz 12 to 24 % too short, 12 kHz 33 to 53 %
    for (int style : { 0, 2, 3, 5, 6 })
    {
        auto p = wetOnly();
        p.style = style;
        p.space = 0.8f;
        p.shimmerAmount = 0.0f;
        const auto ir = impulse(p, 1.0 + 1.0 * tp::ReverbEngine::targetDecay(p, 1000.0));
        for (double f : { 8000.0, 12000.0 })
        {
            const double off = 100.0 * (decayTime(ir, f, 0.5) / tp::ReverbEngine::targetDecay(p, f) - 1.0);
            std::printf("  style %d, %.0f Hz: %+.0f %%\n", style, f, off);
            CHECK(std::abs(off) < 18.0);
        }
    }
}

TEST_CASE("Reverb: the tone is even, no style booms or hisses")
{
    const auto in = pink(static_cast<int>(fs * 5), 0.3f);
    for (int style : { 0, 2, 3, 5, 6, 7 })
    {
        auto p = wetOnly();
        p.style = style;
        p.brightness = 0.6f;   // the shelf on the output is flat here
        p.shimmerAmount = 0.0f;
        tp::ReverbEngine r;
        r.prepare(fs, 256);
        r.setParams(p);
        const auto out = run(r, in, in);
        double lowest = 1e9, highest = -1e9;
        for (double f : { 80.0, 160.0, 320.0, 640.0, 1280.0 })
        {
            auto level = [f](const Signal& x)
            {
                tp::detail::Biquad a, b;
                a.design(tp::detail::Biquad::bandPass, f, 0, 1.4, fs);
                b = a;
                double e = 0.0;
                for (float v : x)
                    e += std::pow(b.process(a.process(v)), 2.0);
                return 10.0 * std::log10(e);
            };
            const double gain = level(out.left) - level(in);
            lowest = std::min(lowest, gain);
            highest = std::max(highest, gain);
        }
        std::printf("  style %d: 80 to 1280 Hz within %.1f dB\n", style, highest - lowest);
        CHECK(highest - lowest < 7.0);
    }
}

TEST_CASE("Reverb Vintage: every type and era rings as long as it should")
{
    const int type = GENERATE(0, 1, 2, 3), era = GENERATE(0, 1, 2);
    auto p = wetOnly();
    p.style = tp::ReverbParams::vintage;
    p.vintageType = type;
    p.era = era;
    p.brightness = 0.6f;
    for (float space : { 0.35f, 0.7f })
    {
        p.space = space;
        const auto ir = impulse(p, 1.0 + 1.0 * tp::ReverbEngine::targetDecay(p, 125.0));
        for (double f : { 250.0, 1000.0, 4000.0 })
        {
            const double off = 100.0 * (decayTime(ir, f) / tp::ReverbEngine::targetDecay(p, f) - 1.0);
            std::printf("  type %d, era %d, Space %.0f %%, %.0f Hz: %+.0f %%\n", type, era, 100.0 * space, f, off);
            CHECK(std::abs(off) < 20.0);
        }
    }
}

TEST_CASE("Reverb Vintage: smooth in every type, with both movements")
{
    // Classic, the only Vintage before 0.8.0: 7.3 dB at Space 50 %
    for (int type : { 0, 1, 2 })
        for (int movement : { 0, 1 })
            for (float space : { 0.5f, 0.8f })
            {
                auto p = wetOnly();
                p.style = tp::ReverbParams::vintage;
                p.vintageType = type;
                p.movement = movement;
                p.space = space;
                const double spread = ringing(p);
                std::printf("  type %d, movement %d, Space %.0f %%: spread %.1f dB (noise 5.6)\n", type, movement, 100.0 * space, spread);
                CHECK(spread < 8.0);
            }
}

TEST_CASE("Reverb Vintage: each type is about as loud as the other styles, and Freeze holds its tail")
{
    const int type = GENERATE(0, 1, 2, 3);
    const auto in = pink(static_cast<int>(fs * 4), 0.3f);
    auto level = [&in](const tp::ReverbParams& p)
    {
        tp::ReverbEngine r;
        r.prepare(fs, 256);
        r.setParams(p);
        const auto out = run(r, in, in);
        return toDb(rms(out.left, static_cast<size_t>(fs * 2), out.left.size()));
    };
    auto p = wetOnly();
    p.brightness = 0.6f;
    const double modern = level(p);
    p.style = tp::ReverbParams::vintage;
    p.vintageType = type;
    const double own = level(p) - modern;
    std::printf("  type %d: %+.1f dB against Modern\n", type, own);
    CHECK(std::abs(own) < 3.0);

    tp::ReverbEngine r;
    r.prepare(fs, 256);
    r.setParams(p);
    run(r, in, in);
    p.freeze = true;
    r.setParams(p);
    const Signal silence(static_cast<size_t>(fs * 8), 0.0f);
    const auto out = run(r, silence, silence);
    const double first = rms(out.left, static_cast<size_t>(fs * 0.5), static_cast<size_t>(fs * 2.5));
    const double last = rms(out.left, static_cast<size_t>(fs * 6.0), static_cast<size_t>(fs * 8.0));
    CHECK(first > 1e-3);
    CHECK(std::abs(toDb(last / first)) < 3.0);
}

TEST_CASE("Reverb Vintage Era: Dark has no top, and its grain follows the tail down")
{
    // the tail of a 500 Hz note: the note, and the sound above 2 kHz (there is no note there: it is the grain)
    auto tone = sine(500.0, fs, static_cast<int>(fs), 0.3f);
    for (int i = 0; i < 4800; ++i)   // soft ends: a hard one is a click with highs of its own
    {
        tone[static_cast<size_t>(i)] *= i / 4800.0f;
        tone[tone.size() - 1 - static_cast<size_t>(i)] *= i / 4800.0f;
    }
    tone.resize(static_cast<size_t>(fs * 8), 0.0f);
    double grain[3][2];
    for (int era : { 0, 1, 2 })
    {
        auto p = wetOnly();
        p.style = tp::ReverbParams::vintage;
        p.era = era;
        p.space = 0.7f;
        tp::ReverbEngine r;
        r.prepare(fs, 256);
        r.setParams(p);
        const auto out = run(r, tone, tone);
        auto high = out.left;
        std::array<tp::detail::Biquad, 4> f;
        for (auto& q : f)
            q.design(tp::detail::Biquad::highPass, 2000.0, 0, 0.7071, fs);
        for (auto& v : high)
            for (auto& q : f)
                v = q.process(v);
        for (int k = 0; k < 2; ++k)
        {
            const auto from = static_cast<size_t>(fs * (k == 0 ? 1.5 : 3.0)), to = from + static_cast<size_t>(fs * 0.5);
            grain[era][k] = toDb(rms(high, from, to) / rms(out.left, from, to));
        }
        std::printf("  era %d: grain %.0f dB under the note, 1.5 s later %.0f dB; the end %.0f dB\n", era, -grain[era][0], -grain[era][1],
                    toDb(rms(out.left, out.left.size() - 4800, out.left.size())));
    }
    CHECK(grain[0][0] > grain[1][0] + 5.0);   // Dark: more grain than Bright, Bright more than Clean
    CHECK(grain[1][0] > grain[2][0] + 20.0);
    CHECK(grain[0][0] < -45.0);               // but only a little
    CHECK(std::abs(grain[0][1] - grain[0][0]) < 3.0);

    // the top: 14 kHz against 1 kHz
    auto top = [](int era)
    {
        auto p = wetOnly();
        p.style = tp::ReverbParams::vintage;
        p.era = era;
        const auto ir = impulse(p, 1.0);
        auto band = [&ir](double hz)
        {
            tp::detail::Biquad a, b;
            a.design(tp::detail::Biquad::bandPass, hz, 0, 2.0, fs);
            b = a;
            double e = 0.0;
            for (float v : ir.left)
                e += std::pow(b.process(a.process(v)), 2.0);
            return 10.0 * std::log10(e);
        };
        return band(14000.0) - band(1000.0);
    };
    CHECK(top(0) < top(2) - 15.0);
}

TEST_CASE("Reverb Vintage: jumps of Space, Era, Movement and Thickness do not click")
{
    const int type = GENERATE(0, 1, 2, 3);
    // the loudest sound above 6 kHz while a 200 Hz note plays. Classic's Space gave -20 dB before 0.8.0.
    for (int knob = 0; knob < 4; ++knob)
    {
        auto p = wetOnly();
        p.style = tp::ReverbParams::vintage;
        p.vintageType = type;
        p.era = tp::ReverbParams::cleanEra;
        p.brightness = 0.6f;
        auto set = [&p, knob](bool second)
        {
            if (knob == 0) p.space = second ? 0.8f : 0.3f;
            if (knob == 1) p.era = second ? tp::ReverbParams::darkEra : tp::ReverbParams::cleanEra;
            if (knob == 2) p.movement = second ? tp::ReverbParams::random : tp::ReverbParams::chorus;
            if (knob == 3) p.thickness = second ? 1.0f : 0.0f;
        };
        set(false);
        tp::ReverbEngine r;
        r.prepare(fs, 256);
        std::array<tp::detail::Biquad, 4> f;
        for (auto& q : f)
            q.design(tp::detail::Biquad::highPass, 6000.0, 0, 0.7071, fs);
        double worst = 0.0, phase = 0.0;
        for (int part = 0; part < 7; ++part)   // half a second each; it jumps from the third on
        {
            if (part >= 2)
                set(part % 2 == 0);
            r.setParams(p);
            Signal x(static_cast<size_t>(fs * 0.5));
            for (size_t n = 0; n < x.size(); ++n, phase += 6.283185307179586 * 200.0 / fs)
                x[n] = static_cast<float>(0.3 * std::sin(phase) * (part == 0 ? static_cast<double>(n) / x.size() : 1.0));
            const auto out = run(r, x, x);
            for (float v : out.left)
            {
                for (auto& q : f)
                    v = q.process(v);
                if (part >= 2)
                    worst = std::max(worst, static_cast<double>(std::abs(v)));
            }
        }
        std::printf("  type %d, knob %d: %.0f dB\n", type, knob, toDb(worst));
        CHECK(toDb(worst) < -50.0);
    }
}

TEST_CASE("Reverb Plate: the highs arrive before the lows, as in steel")
{
    auto p = wetOnly();
    p.style = tp::ReverbParams::plate;
    p.thickness = 0.0f;
    p.distance = 0.0f;
    const auto ir = impulse(p, 0.5);
    auto rise = [&](double f)   // when the band has reached a tenth of the energy of its first 60 ms
    {
        tp::detail::Biquad a, b;
        a.design(tp::detail::Biquad::bandPass, f, 0, 1.0, fs);
        b = a;
        std::vector<double> sum { 0.0 };
        for (size_t n = 0; n < static_cast<size_t>(0.06 * fs); ++n)
            sum.push_back(sum.back() + std::pow(b.process(a.process(ir.left[n])), 2.0));
        size_t n = 0;
        while (sum[n] < 0.1 * sum.back())
            ++n;
        return 1000.0 * static_cast<double>(n) / fs;
    };
    const double low = rise(300.0), high = rise(5000.0);
    std::printf("  plate: 300 Hz after %.1f ms, 5 kHz after %.1f ms\n", low, high);
    CHECK(low > high + 5.0);
}

TEST_CASE("Reverb Cloud swells up slowly; Reverse grows, then stops")
{
    auto p = wetOnly();
    p.style = tp::ReverbParams::cloud;
    auto ir = impulse(p, 2.0);
    const double start = energy(ir.left, 0, 50), later = energy(ir.left, 200, 250), end = energy(ir.left, 1500, 1550);
    std::printf("  cloud: %.0f dB at the start, %.0f dB after 200 ms, %.0f dB after 1.5 s\n", 10 * std::log10(start), 10 * std::log10(later), 10 * std::log10(end));
    CHECK(later > 10.0 * start);
    CHECK(end < 0.1 * later);

    p.style = tp::ReverbParams::reverse;
    for (float rate : { 1.0f, 2.0f })   // Decay makes the swell longer
    {
        p.decayRate = rate;
        ir = impulse(p, 2.5);
        const double length = 150.0 * std::sqrt(8.0) * rate;
        const double first = energy(ir.left, 0.2 * length, 0.3 * length), top = energy(ir.left, 0.9 * length, 1.0 * length);
        const double after = energy(ir.left, length + 200.0, length + 250.0);
        std::printf("  reverse %.0f ms: %.0f dB early, %.0f dB at the top, %.0f dB 200 ms after\n", length, 10 * std::log10(first),
                    10 * std::log10(top), 10 * std::log10(after));
        CHECK(top > 30.0 * first);
        CHECK(after < 0.001 * top);
    }
}
