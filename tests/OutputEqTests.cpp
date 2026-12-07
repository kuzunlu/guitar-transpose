#include "TestSignals.h"

#include "tp/DelayEngine.h"
#include "tp/OutputEq.h"
#include "tp/ReverbEngine.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>

using namespace tp::test;

namespace
{
constexpr double fs = 48000.0;

struct Stereo
{
    Signal left, right;
};

Stereo runEq(tp::OutputEq& eq, Signal l, Signal r)
{
    for (size_t i = 0; i < l.size(); ++i)
        eq.process(l[i], r[i]);
    return { l, r };
}

// The level change in dB of a sine through the EQ, measured after it settled.
double gainAt(const tp::OutputEqBand& band, double freq)
{
    tp::OutputEq eq;
    eq.prepare(fs);
    tp::OutputEq::Bands bands {};
    bands[0] = band;
    eq.setBands(bands);
    eq.reset();
    const auto x = sine(freq, fs, static_cast<int>(fs));
    const auto out = runEq(eq, x, x);
    return toDb(rms(out.left, x.size() / 2, x.size()) / rms(x, x.size() / 2, x.size()));
}

tp::OutputEqBand band(int type, float freq, float gainDb = 0.0f, float q = 0.7071f, int slope = 12)
{
    tp::OutputEqBand b;
    b.enabled = true;
    b.type = type;
    b.freq = freq;
    b.gainDb = gainDb;
    b.q = q;
    b.slope = slope;
    return b;
}
} // namespace

TEST_CASE("Output EQ: with every band off the sound passes exactly")
{
    tp::OutputEq eq;
    eq.prepare(fs);
    eq.setBands({});
    const auto x = noise(4800);
    const auto out = runEq(eq, x, x);
    CHECK(out.left == x);
    CHECK(out.right == x);
    CHECK(! eq.active());
}

TEST_CASE("Output EQ: a bell lifts its frequency and leaves the others, as the curve shows")
{
    const auto b = band(tp::OutputEqBand::bell, 1000.0f, 12.0f, 1.0f);
    CHECK(std::abs(gainAt(b, 1000.0) - 12.0) < 0.2);
    CHECK(std::abs(gainAt(b, 100.0)) < 0.5);
    CHECK(std::abs(gainAt(b, 10000.0)) < 0.5);
    for (double f : { 300.0, 1000.0, 3000.0 })
        CHECK(std::abs(gainAt(b, f) - tp::OutputEq::responseDb(b, f, fs)) < 0.2);
}

TEST_CASE("Output EQ: cuts fall at their slope")
{
    const int slope = GENERATE(12, 24, 48);
    const auto low = band(tp::OutputEqBand::lowCut, 400.0f, 0.0f, 0.7071f, slope);
    INFO(slope << " dB/oct");
    CHECK(std::abs(gainAt(low, 400.0) + 3.0) < 0.3);                    // -3 dB at the frequency
    CHECK(std::abs(gainAt(low, 100.0) + 2.0 * slope) < 0.15 * slope);   // two octaves below
    CHECK(std::abs(gainAt(low, 4000.0)) < 0.3);
    const auto high = band(tp::OutputEqBand::highCut, 2000.0f, 0.0f, 0.7071f, slope);
    CHECK(std::abs(gainAt(high, 8000.0) + 2.0 * slope) < 0.2 * slope);
    CHECK(std::abs(gainAt(high, 200.0)) < 0.3);
}

TEST_CASE("Output EQ: every slope from 6 to 96 dB per octave, as the curve shows")
{
    for (int slope : { 6, 12, 18, 24, 30, 36, 48, 72, 96 })
    {
        const auto b = band(tp::OutputEqBand::lowCut, 1000.0f, 0.0f, 0.7071f, slope);
        const double at = tp::OutputEq::responseDb(b, 1000.0, fs);
        const double octave = tp::OutputEq::responseDb(b, 250.0, fs) - tp::OutputEq::responseDb(b, 125.0, fs);
        INFO("low cut " << slope << " dB/oct: " << at << " dB at the cutoff, " << octave << " dB per octave below");
        CHECK(std::abs(at + 3.0) < 0.2);   // Butterworth: -3 dB at the cutoff
        CHECK(std::abs(octave - slope) < 0.08 * slope + 0.5);
    }
    const auto shelf = band(tp::OutputEqBand::highShelf, 8000.0f, 6.0f);
    CHECK(std::abs(tp::OutputEq::responseDb(shelf, 18000.0, fs) - 6.0) < 0.5);
}

TEST_CASE("Output EQ: a band works only on its part of the stereo sound")
{
    auto measure = [](int placement, const Signal& l, const Signal& r)
    {
        tp::OutputEq eq;
        eq.prepare(fs);
        tp::OutputEq::Bands bands {};
        bands[0] = band(tp::OutputEqBand::bell, 1000.0f, -18.0f, 1.0f);
        bands[0].placement = placement;
        eq.setBands(bands);
        eq.reset();
        const auto out = runEq(eq, l, r);
        const size_t from = l.size() / 2;
        return std::pair { toDb(rms(out.left, from, l.size()) / rms(l, from, l.size())),
                           toDb(rms(out.right, from, l.size()) / rms(r, from, l.size())) };
    };
    const auto x = sine(1000.0, fs, static_cast<int>(fs));
    Signal minus(x.size());
    for (size_t i = 0; i < x.size(); ++i)
        minus[i] = -x[i];

    const auto left = measure(tp::OutputEqBand::left, x, x);
    CHECK(left.first < -17.0);
    CHECK(std::abs(left.second) < 0.01);
    const auto right = measure(tp::OutputEqBand::right, x, x);
    CHECK(std::abs(right.first) < 0.01);
    CHECK(right.second < -17.0);
    // the same sound on both sides is all mid: a Side band leaves it, a Mid band cuts it
    CHECK(std::abs(measure(tp::OutputEqBand::side, x, x).first) < 0.01);
    CHECK(measure(tp::OutputEqBand::mid, x, x).first < -17.0);
    // opposite sides are all side
    CHECK(std::abs(measure(tp::OutputEqBand::mid, x, minus).first) < 0.01);
    CHECK(measure(tp::OutputEqBand::side, x, minus).first < -17.0);
}

TEST_CASE("Output EQ: switching a band on or off fades without a click")
{
    tp::OutputEq eq;
    eq.prepare(fs);
    const auto x = sine(200.0, fs, static_cast<int>(fs * 0.4));
    Signal out(x.size()), r(x.size());
    tp::OutputEq::Bands bands {};
    bands[0] = band(tp::OutputEqBand::bell, 200.0f, -24.0f, 2.0f);
    for (size_t i = 0; i < x.size(); ++i)
    {
        if (i == x.size() / 4)
            bands[0].enabled = true;
        if (i == 3 * x.size() / 4)
            bands[0].enabled = false;
        eq.setBands(bands);
        out[i] = x[i];
        r[i] = x[i];
        eq.process(out[i], r[i]);
    }
    float biggestStep = 0.0f, sineStep = 0.0f;
    for (size_t i = 1; i < x.size(); ++i)
    {
        biggestStep = std::max(biggestStep, std::abs(out[i] - out[i - 1]));
        sineStep = std::max(sineStep, std::abs(x[i] - x[i - 1]));
    }
    CHECK(biggestStep <= sineStep * 1.05f);
    CHECK(rms(out, x.size() / 2 - 2400, x.size() / 2) < 0.1 * rms(x, 0, x.size()));   // and it did cut
}

TEST_CASE("Output EQ on the Delay: only the echoes change, never the dry guitar")
{
    tp::DelayParams p;
    tp::DelayEngine::applyStyle(p, 0);
    p.timeMs = 100.0f;
    p.feedback = 0.0f;
    p.mix = 0.5f;   // the dry at full level, the echo too
    auto render = [&](bool eq)
    {
        auto q = p;
        q.outputEq[0] = band(tp::OutputEqBand::highCut, 300.0f, 0.0f, 0.7071f, 48);
        q.outputEq[0].enabled = eq;
        tp::DelayEngine d;
        d.prepare(fs, 256);
        d.setParams(q);
        auto x = noise(static_cast<int>(fs * 0.05), 0.5f);
        x.resize(static_cast<size_t>(fs * 0.3), 0.0f);
        Signal outL(x.size()), outR(x.size());
        for (size_t start = 0; start < x.size(); start += 256)
        {
            const int n = static_cast<int>(std::min<size_t>(256, x.size() - start));
            const float* in[] = { x.data() + start, x.data() + start };
            float* out[] = { outL.data() + start, outR.data() + start };
            d.process(in, out, n);
        }
        return outL;
    };
    const auto plain = render(false), shaped = render(true);
    const size_t echoStart = static_cast<size_t>(fs * 0.1);
    for (size_t i = 0; i < echoStart; ++i)   // before the first echo: only the dry guitar, untouched
        REQUIRE(shaped[i] == plain[i]);
    CHECK(rms(shaped, echoStart, echoStart + 2400) < 0.5 * rms(plain, echoStart, echoStart + 2400));
}

TEST_CASE("Output EQ on the Reverb: only the reverb sound changes, never the dry guitar")
{
    tp::ReverbParams p;
    p.mix = 0.5f;
    p.predelayMs = 100.0f;
    auto render = [&](bool eq)
    {
        auto q = p;
        q.outputEq[0] = band(tp::OutputEqBand::highCut, 300.0f, 0.0f, 0.7071f, 48);
        q.outputEq[0].enabled = eq;
        tp::ReverbEngine r;
        r.prepare(fs, 256);
        r.setParams(q);
        auto x = noise(static_cast<int>(fs * 0.05), 0.5f);
        x.resize(static_cast<size_t>(fs * 0.6), 0.0f);
        Signal outL(x.size()), outR(x.size());
        for (size_t start = 0; start < x.size(); start += 256)
        {
            const int n = static_cast<int>(std::min<size_t>(256, x.size() - start));
            const float* in[] = { x.data() + start, x.data() + start };
            float* out[] = { outL.data() + start, outR.data() + start };
            r.process(in, out, n);
        }
        return outL;
    };
    const auto plain = render(false), shaped = render(true);
    const size_t reverbStart = static_cast<size_t>(fs * 0.1);   // the predelay: before it only the dry guitar
    for (size_t i = 0; i < reverbStart; ++i)
        REQUIRE(std::abs(shaped[i] - plain[i]) < 1e-6f);
    const size_t later = static_cast<size_t>(fs * 0.2);
    CHECK(rms(shaped, later, later + 9600) < 0.6 * rms(plain, later, later + 9600));
}
