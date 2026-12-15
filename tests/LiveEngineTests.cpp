#include "TestSignals.h"

#include "tp/LiveEngine.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>
#include <cstdio>

using namespace tp::test;
using Kind = tp::LiveEngine::Kind;

// The C++ engine against the Python reference (wobble, pitch, distance to the perfect answer on the synthetic
// guitar) is measured outside these tests, with tools/render; see PLAN.md 5.6.6.

namespace
{
constexpr double fs = 48000.0;

const char* name(Kind k)
{
    return k == Kind::Predictive ? "Live" : "Varispeed";
}

// Frequency from the positive-going zero crossings in x[from ... to), with sub-sample crossing times.
double frequency(const Signal& x, size_t from, size_t to, double rate)
{
    double first = -1.0, last = -1.0;
    int count = 0;
    for (size_t i = from + 1; i < to; ++i)
        if (x[i - 1] < 0.0f && x[i] >= 0.0f)
        {
            const double t = static_cast<double>(i - 1) + x[i - 1] / static_cast<double>(x[i - 1] - x[i]);
            if (first < 0.0)
                first = t;
            last = t;
            ++count;
        }
    return count > 1 ? (count - 1) * rate / (last - first) : 0.0;
}

double cents(double f, double target)
{
    return 1200.0 * std::log2(f / target);
}

// A note made of a few harmonics, like a plucked string held still.
Signal note(double f0, int length, double rate, int harmonics = 4)
{
    Signal x(static_cast<size_t>(length), 0.0f);
    for (int k = 1; k <= harmonics; ++k)
    {
        const auto h = sine(f0 * k, rate, length, 0.2f / static_cast<float>(k));
        for (size_t i = 0; i < x.size(); ++i)
            x[i] += h[i];
    }
    return x;
}

// Level wobble of one partial at frequency f over x[from ... to): half of largest minus smallest level, in dB,
// measured in 100 ms Hann windows every 5 ms (partial_track in reference/metrics.py).
double wobbleDb(const Signal& x, size_t from, size_t to, double f, double rate)
{
    const auto w = static_cast<size_t>(0.1 * rate);
    double lo = 1e9, hi = -1e9;
    for (size_t i = from; i + w <= to; i += static_cast<size_t>(0.005 * rate))
    {
        double re = 0.0, im = 0.0, sum = 0.0;
        for (size_t n = 0; n < w; ++n)
        {
            const double win = 0.5 - 0.5 * std::cos(2.0 * pi * static_cast<double>(n) / static_cast<double>(w - 1));
            const double ph = 2.0 * pi * f * static_cast<double>(i + n) / rate;
            re += x[i + n] * win * std::cos(ph);
            im -= x[i + n] * win * std::sin(ph);
            sum += win;
        }
        const double db = toDb(2.0 * std::sqrt(re * re + im * im) / sum);
        lo = std::min(lo, db);
        hi = std::max(hi, db);
    }
    return 0.5 * (hi - lo);
}
} // namespace

TEST_CASE("Live: an attack comes out after the reported latency")
{
    // At the pick the delay jumps to the reported latency, then grows (down) or shrinks (up) with the shift,
    // so the impulse itself is read latency / ratio samples later.
    const auto kind = GENERATE(Kind::Predictive, Kind::Varispeed);
    for (double semitones : { -12.0, -5.0, -2.0, 2.0, 7.0, 12.0 })
    {
        const double ratio = std::pow(2.0, semitones / 12.0);
        tp::LiveEngine engine(kind);
        engine.setRatio(ratio);
        engine.prepare(fs, 64, 1);
        Signal in(24000, 0.0f);
        const size_t at = 12000;
        in[at] = 0.8f;
        const auto out = processMono(engine, in, 64);
        size_t peak = 0;
        for (size_t i = 0; i < out.size(); ++i)
            if (std::abs(out[i]) > std::abs(out[peak]))
                peak = i;
        const double expected = engine.latencySamples() / ratio;
        std::printf("  %-9s %+5.0f st: latency %3d, impulse after %5zu samples (expected %.1f)\n",
                    name(kind), semitones, engine.latencySamples(), peak - at, expected);
        CAPTURE(name(kind), semitones);
        CHECK(engine.latencySamples() == (ratio > 1.0 ? 336 : 96));
        CHECK(std::abs(static_cast<double>(peak - at) - expected) <= 2.0);
    }
}

TEST_CASE("Live: a held tone comes out at the right pitch and level")
{
    const auto freq = GENERATE(110.0, 440.0, 1500.0);
    for (double semitones : { -12.0, -7.0, -2.0, -1.0, 2.0, 5.0, 12.0 })
    {
        const double ratio = std::pow(2.0, semitones / 12.0);
        tp::LiveEngine engine;
        engine.setRatio(ratio);
        engine.prepare(fs, 64, 1);
        const auto in = sine(freq, fs, static_cast<int>(fs * 2));
        const auto out = processMono(engine, in, 64);

        const double c = cents(frequency(out, 48000, 96000, fs), freq * ratio);
        const double levelDb = toDb(rms(out, 48000, 96000) / rms(in, 48000, 96000));
        std::printf("  %6.0f Hz %+3.0f st: pitch %+6.3f cents, level %+5.2f dB\n", freq, semitones, c, levelDb);
        CAPTURE(freq, semitones);
        CHECK(std::abs(c) < 1.0);
        CHECK(std::abs(levelDb) < 0.5);
    }
}

TEST_CASE("Live: a held chord does not warble (the varispeed alone does)")
{
    // E2 + B2, two harmonics each: partials 41 Hz apart, the hard case of PLAN 3.1. (More harmonics would put two
    // partials 0.3 Hz apart, which beat slowly in the input itself.)
    const int length = static_cast<int>(fs * 2.5);
    auto in = note(82.41, length, fs, 2);
    const auto b = note(123.47, length, fs, 2);
    for (size_t i = 0; i < in.size(); ++i)
        in[i] += b[i];

    for (double semitones : { -2.0, -5.0 })
    {
        const double ratio = std::pow(2.0, semitones / 12.0);
        double wob[2] = { 0.0, 0.0 };
        for (const auto kind : { Kind::Predictive, Kind::Varispeed })
        {
            tp::LiveEngine engine(kind);
            engine.setRatio(ratio);
            engine.prepare(fs, 64, 1);
            const auto out = processMono(engine, in, 64);
            for (double f : { 82.41, 123.47, 164.82, 246.94 })   // the worst partial
                wob[kind == Kind::Predictive ? 0 : 1] = std::max(wob[kind == Kind::Predictive ? 0 : 1], wobbleDb(out, 60000, 120000, f * ratio, fs));
        }
        std::printf("  %+3.0f st: worst partial wobbles %.2f dB (varispeed alone %.2f dB)\n", semitones, wob[0], wob[1]);
        CHECK(wob[0] < 0.6);
        CHECK(wob[0] < 0.5 * wob[1]);
    }
}

TEST_CASE("Live: bends and vibrato follow the moving pitch without dropping the fundamental")
{
    const double rate = GENERATE(44100.0, 48000.0, 96000.0);
    for (double semitones : { -5.0, -2.0, 2.0 })
    {
        const double ratio = std::exp2(semitones / 12.0);
        tp::LiveEngine engine;
        engine.setRatio(ratio);
        engine.prepare(rate, 37, 1);
        Signal x(static_cast<size_t>(1.6 * rate));
        std::vector<double> phase(x.size());
        double angle = 0;
        for (size_t i = 0; i < x.size(); ++i)
        {
            const double t = i / rate;
            const double bend = std::clamp(std::min(t - 0.2, 1.4 - t) / 0.3, 0.0, 1.0);
            const double motion = 200 * bend + 40 * std::sin(2 * pi * 5.5 * t);
            angle += 2 * pi * 330.0 * std::exp2(motion / 1200) / rate;
            phase[i] = ratio * angle;
            for (int h = 1; h <= 9; ++h)
                x[i] += static_cast<float>(0.22 / h * std::sin(angle * h));
        }
        const auto y = processMono(engine, x, 37);
        const auto latency = static_cast<size_t>(engine.latencySamples());
        const auto win = static_cast<size_t>(0.032 * rate), step = static_cast<size_t>(0.005 * rate);
        std::vector<double> errors;
        double last = 0.0, weakest = 1.0;
        // Mix down by the intended moving frequency. A perfect bend leaves a fixed phase.
        const auto from = static_cast<size_t>(0.15 * rate);
        for (size_t i = from; i + win + latency < y.size(); i += step)
        {
            double re = 0, im = 0;
            for (size_t k = 0; k < win; ++k)
            {
                const double v = y[i + k + latency] * (1 - std::cos(2 * pi * k / win));
                re += v * std::cos(phase[i + k]);
                im -= v * std::sin(phase[i + k]);
            }
            weakest = std::min(weakest, 2 * std::hypot(re, im) / win);
            const double now = std::atan2(im, re);
            const double expected = phase[i + win / 2] - phase[i + win / 2 - step];
            if (i != from)
                errors.push_back(std::abs(1200 * std::log2(1 + std::remainder(now - last, 2 * pi) / expected)));
            last = now;
        }
        std::sort(errors.begin(), errors.end());
        const double p95 = errors[errors.size() * 95 / 100];
        CAPTURE(rate, semitones, p95, weakest);
        CHECK(p95 < 8.0);
        CHECK(weakest > 0.17);
    }
}

TEST_CASE("Live: the same output for every host block size")
{
    const auto in = note(110.0, static_cast<int>(fs), fs);
    Signal ref;
    for (int block : { 64, 1, 37, 4096 })
    {
        tp::LiveEngine engine;
        engine.setRatio(0.84);
        engine.prepare(fs, block, 1);
        const auto out = processMono(engine, in, block);
        if (ref.empty())
            ref = out;
        CAPTURE(block);
        CHECK(out == ref);
    }
}

TEST_CASE("Live: stereo shares one set of decisions")
{
    const int length = static_cast<int>(fs);
    const auto in = note(98.0, length, fs);
    tp::LiveEngine mono;
    mono.setRatio(0.89);
    mono.prepare(fs, 64, 1);
    const auto ref = processMono(mono, in, 64);

    SECTION("the same signal on both sides gives the mono result on both")
    {
        tp::LiveEngine engine;
        engine.setRatio(0.89);
        engine.prepare(fs, 64, 2);
        Signal l(in.size()), r(in.size());
        const float* ins[] = { in.data(), in.data() };
        float* outs[] = { l.data(), r.data() };
        engine.process(ins, outs, length);
        CHECK(l == ref);
        CHECK(r == ref);
    }
    SECTION("a signal on the left only stays on the left")
    {
        tp::LiveEngine engine;
        engine.setRatio(0.89);
        engine.prepare(fs, 64, 2);
        Signal silence(in.size(), 0.0f), l(in.size()), r(in.size());
        const float* ins[] = { in.data(), silence.data() };
        float* outs[] = { l.data(), r.data() };
        engine.process(ins, outs, length);
        const double leak = toDb(rms(r, 24000, 48000) / rms(l, 24000, 48000));
        std::printf("  left only: right side %.1f dB below the left\n", -leak);
        CHECK(leak < -40.0);
        CHECK(std::abs(cents(frequency(l, 24000, 48000, fs), 98.0 * 0.89)) < 1.0);
    }
}

TEST_CASE("Live: every common sample rate")
{
    const auto rate = GENERATE(44100.0, 48000.0, 88200.0, 96000.0, 192000.0);
    tp::LiveEngine engine;
    engine.setRatio(std::pow(2.0, -3.0 / 12.0));
    engine.prepare(rate, 512, 1);
    const auto in = sine(330.0, rate, static_cast<int>(rate * 2));
    const auto out = processMono(engine, in, 512);
    const double c = cents(frequency(out, static_cast<size_t>(rate), static_cast<size_t>(rate * 1.5), rate), 330.0 * std::pow(2.0, -3.0 / 12.0));
    const double latencyMs = engine.latencySamples() * 1000.0 / rate;
    std::printf("  %6.0f Hz: latency %.2f ms, pitch %+6.3f cents\n", rate, latencyMs, c);
    CAPTURE(rate);
    CHECK(std::abs(latencyMs - 2.0) < 0.05);
    CHECK(std::abs(c) < 1.0);
    CHECK(allFinite(out));
}

TEST_CASE("Live: changing the shift while playing")
{
    tp::LiveEngine engine;
    engine.setRatio(std::pow(2.0, -2.0 / 12.0));
    engine.prepare(fs, 64, 1);
    const auto in = sine(220.0, fs, static_cast<int>(fs * 3));
    Signal out(in.size());
    for (size_t start = 0; start < in.size(); start += 64)
    {
        if (start == 48000)
            engine.setRatio(std::pow(2.0, -5.0 / 12.0));
        if (start == 96000)
            engine.setRatio(std::pow(2.0, 3.0 / 12.0));   // across zero: the latency changes too
        const float* ip = in.data() + start;
        float* op = out.data() + start;
        engine.process(&ip, &op, 64);
    }
    CHECK(allFinite(out));
    CHECK(engine.latencySamples() == 336);
    CHECK(std::abs(cents(frequency(out, 36000, 48000, fs), 220.0 * std::pow(2.0, -2.0 / 12.0))) < 1.0);
    CHECK(std::abs(cents(frequency(out, 84000, 96000, fs), 220.0 * std::pow(2.0, -5.0 / 12.0))) < 1.0);
    CHECK(std::abs(cents(frequency(out, 132000, 144000, fs), 220.0 * std::pow(2.0, 3.0 / 12.0))) < 1.0);
}

TEST_CASE("Live: odd host calls and difficult signals")
{
    SECTION("calls before prepare, zero channels, zero-length blocks")
    {
        tp::LiveEngine engine;
        engine.reset();
        engine.setRatio(0.9);
        engine.process(nullptr, nullptr, 0);
        engine.prepare(fs, 512, 0);
        engine.process(nullptr, nullptr, 256);
        engine.prepare(fs, 512, 1);
        float v = 0.0f;
        const float* ip = &v;
        float* op = &v;
        engine.process(&ip, &op, 0);
        CHECK(std::isfinite(v));
    }
    SECTION("no NaN or Inf")
    {
        Signal silence(48000, 0.0f), dc(48000, 0.9f), square(48000), loud = noise(48000, 1.0f);
        for (size_t i = 0; i < square.size(); ++i)
            square[i] = (i / 50) % 2 ? 1.0f : -1.0f;
        for (const auto* sig : { &silence, &dc, &square, &loud })
            for (double ratio : { 0.5, 0.89, 1.12, 2.0 })
                for (const auto kind : { Kind::Predictive, Kind::Varispeed })
                {
                    tp::LiveEngine engine(kind);
                    engine.setRatio(ratio);
                    engine.prepare(fs, 128, 1);
                    const auto out = processMono(engine, *sig, 128);
                    CHECK(allFinite(out));
                    CHECK(rms(out, 0, out.size()) < 2.0);
                }
    }
}
