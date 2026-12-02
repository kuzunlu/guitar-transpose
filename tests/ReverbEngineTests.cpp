#include "TestSignals.h"

#include "Biquad.h"
#include "tp/ReverbEngine.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>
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

TEST_CASE("Reverb: the measured decay time per octave follows the target, in every style")
{
    const auto style = GENERATE(0, 1, 2, 3, 4, 5);
    const auto space = GENERATE(0.2f, 0.5f, 0.8f);
    const char* names[] = { "Modern", "Vintage", "Plate", "Chamber", "Spring", "Shimmer" };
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
    const auto style = GENERATE(0, 1, 2, 3, 4, 5);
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

    for (int style = 0; style < 6; ++style)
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

TEST_CASE("Reverb Post EQ: cut slopes from 6 to 96 dB per octave, bells and shelves")
{
    for (int slope : { 6, 12, 18, 24, 48, 96 })
    {
        tp::ReverbParams p;
        p.postEq[0] = { true, tp::PostBand::lowCut, 1000.0f, 0.0f, 0.7071f, slope, tp::PostBand::stereo };
        const double at = tp::ReverbEngine::postEqResponse(p, 1000.0, fs);
        const double octave = tp::ReverbEngine::postEqResponse(p, 250.0, fs) - tp::ReverbEngine::postEqResponse(p, 125.0, fs);
        std::printf("  low cut %2d dB/oct: %.1f dB at the cutoff, %.1f dB per octave below\n", slope, at, octave);
        CHECK(std::abs(at + 3.0) < 0.2);                 // Butterworth: -3 dB at the cutoff
        CHECK(std::abs(octave - slope) < 0.08 * slope + 0.5);
    }
    tp::ReverbParams p;
    p.postEq[0] = { true, tp::PostBand::bell, 2000.0f, -9.0f, 1.0f, 12, tp::PostBand::stereo };
    p.postEq[1] = { true, tp::PostBand::highShelf, 8000.0f, 6.0f, 0.7071f, 12, tp::PostBand::stereo };
    CHECK(std::abs(tp::ReverbEngine::postEqResponse(p, 2000.0, fs) + 9.0) < 0.3);
    CHECK(std::abs(tp::ReverbEngine::postEqResponse(p, 18000.0, fs) - 6.0) < 0.5);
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

TEST_CASE("Reverb Post EQ: a cut works on the sound, keeps the level, and on the side only leaves the mid alone")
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
    p.postEq[0] = { true, tp::PostBand::highCut, 2000.0f, 0.0f, 0.7071f, 48, tp::PostBand::stereo };
    const auto cut = render(p);
    const double plainDb = toDb(rms(plain.left, static_cast<size_t>(fs), in.size()));
    const double cutDb = toDb(rms(cut.left, static_cast<size_t>(fs), in.size()));
    std::printf("  high cut 2 kHz 48 dB/oct, level compensated: %.1f dB against %.1f dB\n", cutDb, plainDb);
    CHECK(std::abs(cutDb - plainDb) < 4.0);

    // an EQ on the side only: the mid stays the same (apart from the level compensation), the side drops
    p.postEq[0] = { true, tp::PostBand::highCut, 300.0f, 0.0f, 0.7071f, 48, tp::PostBand::side };
    const auto sideCut = render(p);
    double mm = 0.0, mp = 0.0, pp = 0.0, sidePlain = 0.0, sideCutEnergy = 0.0;
    for (size_t n = static_cast<size_t>(fs); n < in.size(); ++n)
    {
        const double a = plain.left[n] + plain.right[n], b = sideCut.left[n] + sideCut.right[n];
        mm += b * b; mp += a * b; pp += a * a;
        sidePlain += std::pow(plain.left[n] - plain.right[n], 2.0);
        sideCutEnergy += std::pow(sideCut.left[n] - sideCut.right[n], 2.0);
    }
    const double g = mp / pp;                      // the compensation gain between the two renders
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
