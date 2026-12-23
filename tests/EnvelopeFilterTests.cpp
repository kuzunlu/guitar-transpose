// The Envelope filter against the formulas of PLAN.md 21.2. Every expected number comes from a formula.

#include "tp/EnvelopeFilterEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

using tp::EnvelopeFilterEngine;
using tp::EnvelopeFilterParams;

namespace
{
constexpr double fs = 48000.0;
constexpr double pi = 3.14159265358979323846;
using Signal = std::vector<float>;

struct Stereo
{
    Signal l, r;
};

Stereo run(EnvelopeFilterEngine& e, const Signal& l, const Signal& r, EnvelopeFilterEngine::Transport t = {}, int block = 256,
           std::vector<float>* freqs = nullptr, std::vector<float>* rightFreqs = nullptr)
{
    Stereo out { Signal(l.size()), Signal(r.size()) };
    for (size_t start = 0; start < l.size(); start += (size_t) block)
    {
        const int n = (int) std::min<size_t>((size_t) block, l.size() - start);
        const float* in[2] = { l.data() + start, r.data() + start };
        float* o[2] = { out.l.data() + start, out.r.data() + start };
        e.process(in, o, n, t);
        if (freqs != nullptr)
            freqs->push_back(e.frequencyNow(0));
        if (rightFreqs != nullptr)
            rightFreqs->push_back(e.frequencyNow(1));
        t.beats += n * t.bpm / 60.0 / fs;
    }
    return out;
}

Signal sine(double freq, int length, float amp = 0.25f)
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

EnvelopeFilterEngine make(const EnvelopeFilterParams& p, int channels = 2)
{
    EnvelopeFilterEngine e;
    e.setParams(p);
    e.prepare(fs, channels);
    return e;
}

// A pedal parked at 1 kHz: From = To = 1000.
EnvelopeFilterParams parked(int type, bool steep = false)
{
    EnvelopeFilterParams p;
    p.control = EnvelopeFilterParams::pedal;
    p.type = type;
    p.steep = steep;
    p.fromHz = p.toHz = 1000.0f;
    return p;
}
} // namespace

TEST_CASE("Envelope filter: the measured response matches the formula", "[envfilter]")
{
    for (int type = 0; type < EnvelopeFilterParams::typeCount; ++type)
        for (bool steep : { false, true })
        {
            const auto p = parked(type, steep);
            for (double f : { 200.0, 700.0, 1000.0, 1400.0, 4000.0 })
            {
                auto e = make(p);
                const auto x = sine(f, 24000, 0.01f);   // quiet, and Drive 0: a plain filter
                const auto out = run(e, x, x);
                const double measured = rmsDb(out.l, 12000, 24000) - rmsDb(x, 12000, 24000);
                const double expected = EnvelopeFilterEngine::responseDb(p, 1000.0, f, fs);
                INFO("type " << type << " steep " << steep << " at " << f << " Hz: " << measured << " vs " << expected);
                if (expected < -40.0)
                    CHECK(measured < -37.0);   // far down: the test tone's own rounding sets the floor
                else
                    CHECK(std::abs(measured - expected) < 0.2);
            }
        }
    // what the formulas say: a low pass peaks at Q at its frequency, a notch takes it out
    const auto low = parked(EnvelopeFilterParams::lowPass);
    CHECK(std::abs(EnvelopeFilterEngine::responseDb(low, 1000.0, 1000.0, fs) - 20.0 * std::log10(EnvelopeFilterEngine::qOf(0.6))) < 0.01);
    CHECK(EnvelopeFilterEngine::responseDb(parked(EnvelopeFilterParams::notch), 1000.0, 1000.0, fs) < -100.0);
    CHECK(std::abs(EnvelopeFilterEngine::qOf(0.0) - 0.5) < 1e-12);
    CHECK(std::abs(EnvelopeFilterEngine::qOf(1.0) - 12.0) < 1e-12);
}

TEST_CASE("Envelope filter: the sweep goes From ... To on a log scale", "[envfilter]")
{
    EnvelopeFilterParams p;
    p.fromHz = 200.0f;
    p.toHz = 3200.0f;
    CHECK(std::abs(EnvelopeFilterEngine::frequencyAt(p, 0.0) - 200.0) < 1e-9);
    CHECK(std::abs(EnvelopeFilterEngine::frequencyAt(p, 0.5) - 800.0) < 1e-9);
    CHECK(std::abs(EnvelopeFilterEngine::frequencyAt(p, 1.0) - 3200.0) < 1e-9);
    CHECK(std::abs(EnvelopeFilterEngine::positionOf(-54.0)) < 1e-12);
    CHECK(std::abs(EnvelopeFilterEngine::positionOf(-6.0) - 1.0) < 1e-12);
}

TEST_CASE("Envelope filter: playing harder moves it up, or down", "[envfilter]")
{
    for (bool down : { false, true })
    {
        EnvelopeFilterParams p;
        p.fromHz = 200.0f;
        p.toHz = 3200.0f;
        p.down = down;
        for (float amp : { 0.004f, 0.5f })   // -48 dBFS and -6 dBFS
        {
            auto e = make(p);
            std::vector<float> freqs;
            const auto x = sine(220.0, 24000, amp);
            run(e, x, x, {}, 256, &freqs);
            const double position = EnvelopeFilterEngine::positionOf(20.0 * std::log10(amp));
            const double expected = EnvelopeFilterEngine::frequencyAt(p, down ? 1.0 - position : position);
            INFO("amp " << amp << " down " << down << ": " << freqs.back() << " Hz, expected about " << expected);
            // a peak follower on a sine sits a little under the peak between the peaks
            CHECK(std::abs(std::log2(freqs.back() / expected)) < 0.15);
        }
    }
}

TEST_CASE("Envelope filter: Release sets how fast it falls back", "[envfilter]")
{
    EnvelopeFilterParams p;
    p.fromHz = 200.0f;
    p.toHz = 3200.0f;
    p.attackMs = 1.0f;
    p.releaseMs = 100.0f;
    auto e = make(p);
    Signal x = sine(220.0, 72000, 0.5f);
    std::fill(x.begin() + 24000, x.end(), 0.0f);
    std::vector<float> freqs;
    run(e, x, x, {}, 48, &freqs);
    // after one Release time the level has fallen to 1/e: 8.7 dB, so the position drops by 8.7 / 48
    const double top = EnvelopeFilterEngine::positionOf(20.0 * std::log10(0.5));
    const double expected = EnvelopeFilterEngine::frequencyAt(p, top - 8.69 / 48.0);
    const double measured = freqs[(24000 + 4800) / 48];
    INFO(measured << " Hz, expected about " << expected);
    CHECK(std::abs(std::log2(measured / expected)) < 0.15);
    CHECK(freqs.back() < 205.0f);   // after 1 s of silence (10 Release times): back at From
}

TEST_CASE("Envelope filter: the LFO sweeps, and the right side can run ahead", "[envfilter]")
{
    EnvelopeFilterParams p;
    p.control = EnvelopeFilterParams::lfoControl;
    p.fromHz = 200.0f;
    p.toHz = 3200.0f;
    p.lfoRateHz = 2.0f;
    p.stereoPhase = 0.5f;
    auto e = make(p);
    std::vector<float> left, right;
    const Signal x(48000, 0.0f);
    run(e, x, x, {}, 48, &left, &right);
    const auto [lo, hi] = std::minmax_element(left.begin(), left.end());
    CHECK(*lo < 220.0f);
    CHECK(*hi > 2900.0f);
    // opposite sides of the cycle: the product of the two frequencies stays at From x To (log middle squared)
    for (size_t i = 10; i < left.size(); ++i)
        CHECK(std::abs(std::log2((double) left[i] * right[i] / (200.0 * 3200.0))) < 0.2);

    // Sync: at 120 bpm 1/4 is 2 Hz, and the wave sits on the song position (beat 0.5 = the bottom)
    p.lfoSyncBeats = 1.0;
    p.stereoPhase = 0.0f;
    auto synced = make(p);
    std::vector<float> f;
    run(synced, x, x, { 120.0, 0.5, true }, 48, &f);
    CHECK(f[0] < 230.0f);
    CHECK(f[(size_t) (0.25 * fs) / 48] > 2900.0f);   // half a beat later: the top
}

TEST_CASE("Envelope filter: LFO smooth 0 steps, more glides", "[envfilter]")
{
    for (float smooth : { 0.0f, 0.5f, 1.0f })
    {
        EnvelopeFilterParams p;
        p.control = EnvelopeFilterParams::lfoControl;
        p.fromHz = 200.0f;
        p.toHz = 3200.0f;
        p.lfoShape = tp::lfo::random;
        p.lfoSmooth = smooth;
        p.lfoRateHz = 2.0f;
        auto e = make(p);
        std::vector<float> freqs;
        const Signal x(96000, 0.0f);
        run(e, x, x, {}, 48, &freqs);
        // each reading is the last sample of its block; the wave's formula there, a little late from the 2 ms smoothing
        for (size_t b = 0; b < freqs.size(); ++b)
        {
            const double cycles = 2.0 * (double) ((b + 1) * 48 - 1) / fs;
            const double place = cycles - std::floor(cycles);
            if (place < 0.05)
                continue;   // right after a step the smoothing still catches up
            const double expected = EnvelopeFilterEngine::frequencyAt(p, tp::lfo::wave(tp::lfo::random, cycles, smooth, 0.0));
            INFO("smooth " << smooth << " at cycle " << cycles << ": " << freqs[b] << " Hz, expected " << expected);
            CHECK(std::abs(std::log2(freqs[b] / expected)) < 0.1);
        }
    }
}

TEST_CASE("Envelope filter: Mix 0 is the input, and it stays stable", "[envfilter]")
{
    EnvelopeFilterParams p;
    p.mix = 0.0f;
    auto e = make(p);
    const auto x = sine(440.0, 24000);
    const auto out = run(e, x, x);
    double worst = 0.0;
    for (size_t i = 0; i < x.size(); ++i)
        worst = std::max(worst, std::abs((double) out.l[i] - x[i]));
    CHECK(worst < 1e-6);

    // full resonance, the fastest square sweep over the whole range, loud noise, every type: finite and bounded
    for (int type = 0; type < EnvelopeFilterParams::typeCount; ++type)
    {
        EnvelopeFilterParams q;
        q.control = EnvelopeFilterParams::lfoControl;
        q.type = type;
        q.steep = true;
        q.resonance = 1.0f;
        q.driveDb = 24.0f;
        q.lfoShape = tp::lfo::square;
        q.lfoSmooth = 0.0f;   // hard jumps
        q.lfoRateHz = 20.0f;
        q.fromHz = 20.0f;
        q.toHz = 20000.0f;
        auto f = make(q);
        Signal noise(48000);
        uint32_t seed = 1;
        for (auto& v : noise)
        {
            seed = seed * 1664525u + 1013904223u;
            v = (float) (seed >> 8) / 8388608.0f - 1.0f;
        }
        const auto y = run(f, noise, noise);
        float peak = 0.0f;
        for (float v : y.l)
        {
            REQUIRE(std::isfinite(v));
            peak = std::max(peak, std::abs(v));
        }
        CHECK(peak < 40.0f);
    }
}

TEST_CASE("Envelope filter works on a mono track", "[envfilter]")
{
    EnvelopeFilterParams p;
    p.control = EnvelopeFilterParams::lfoControl;
    auto e = make(p, 1);
    const auto x = sine(440.0, 4800);
    Signal y(x.size());
    const float* in[1] = { x.data() };
    float* out[1] = { y.data() };
    e.process(in, out, (int) x.size(), {});
    CHECK(std::isfinite(y.back()));
    CHECK(e.frequencyNow(1) == e.frequencyNow(0));
}

TEST_CASE("Envelope filter: Drive makes no out-of-tune tones; Mix stays in line with it", "[envfilter]")
{
    // 3520.7 Hz at full Drive: its overtones pass half the sample rate and used to fold back, 33 dB under the note
    auto p = parked(EnvelopeFilterParams::peak);
    p.resonance = 0.0f;
    p.driveDb = 24.0f;
    const double f = 3520.7;
    auto e = make(p, 1);
    const auto x = sine(f, 48000, 0.35f);
    const auto y = run(e, x, x).l;
    auto tone = [&](double freq)
    {
        double re = 0.0, im = 0.0;
        const int n = 16384;
        for (int i = 0; i < n; ++i)
        {
            const double a = 2.0 * pi * i / n;
            const double w = 0.35875 - 0.48829 * std::cos(a) + 0.14128 * std::cos(2.0 * a) - 0.01168 * std::cos(3.0 * a);
            re += w * y[(size_t) (24000 + i)] * std::cos(2.0 * pi * freq * i / fs);
            im += w * y[(size_t) (24000 + i)] * std::sin(2.0 * pi * freq * i / fs);
        }
        return std::sqrt(re * re + im * im);
    };
    double worst = 0.0;
    for (int h = 7; h < 20; h += 2)   // where each overtone above 24 kHz would land, as far as it can be heard
        if (const double lands = std::abs(h * f - fs * std::round(h * f / fs)); lands < 20000.0)
            worst = std::max(worst, tone(lands));
    INFO("worst folded tone " << 20.0 * std::log10(worst / tone(f)) << " dB");
    CHECK(20.0 * std::log10(worst / tone(f)) < -80.0);

    // soft notes pass Drive cleanly, so at Mix 50 % the two halves must add up, high notes too
    p.type = EnvelopeFilterParams::lowPass;
    p.fromHz = p.toHz = 20000.0f;
    p.driveDb = 6.0f;
    for (double freq : { 200.0, 5000.0 })
    {
        const auto soft = sine(freq, 24000, 0.001f);
        double level[2];
        for (int half = 0; half < 2; ++half)
        {
            p.mix = half == 0 ? 0.0f : 0.5f;
            auto g = make(p, 1);
            level[half] = rmsDb(run(g, soft, soft).l, 12000, 24000);
        }
        INFO(freq << " Hz: " << level[0] << " dB dry, " << level[1] << " dB at 50 %");
        CHECK(level[1] > level[0] - 1.0);
    }
}
