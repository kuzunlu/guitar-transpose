// The Fuzz against the formulas and promises of PLAN.md 22.

#include "TestSignals.h"
#include "tp/FuzzEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <complex>
#include <cstdio>

using tp::FuzzEngine;
using tp::FuzzParams;
using tp::test::Signal;
using tp::test::pi;

namespace
{
constexpr double fs = 48000.0;
const char* const voiceNames[] = { "Velvet", "Wool", "Rasp", "Octave" };

FuzzEngine make(const FuzzParams& p, double rate = fs, int channels = 1)
{
    FuzzEngine e;
    e.setParams(p);
    e.prepare(rate, channels);
    return e;
}

Signal run(FuzzEngine& e, const Signal& x, int block = 256)
{
    Signal y(x.size());
    for (size_t start = 0; start < x.size(); start += (size_t) block)
    {
        const int n = (int) std::min<size_t>((size_t) block, x.size() - start);
        const float* in[1] = { x.data() + start };
        float* out[1] = { y.data() + start };
        e.process(in, out, n);
    }
    return y;
}

Signal run(const FuzzParams& p, const Signal& x)
{
    auto e = make(p);
    return run(e, x);
}

// Only the clipping: every other part of the section does nothing.
FuzzParams bare(int voice = FuzzParams::velvet)
{
    FuzzParams p;
    p.voice = voice;
    p.warmth = p.bloom = p.touch = p.starve = p.clarity = p.body = p.load = 0.0f;
    p.tightHz = 20.0f;
    p.toneHz = 12000.0f;
    p.speaker = false;
    p.gateDb = -100.0f;
    return p;
}

// Amplitude of the tone at f in length samples from `from` (Blackman-Harris window).
double tone(const Signal& x, double f, size_t from, size_t length)
{
    std::complex<double> sum = 0.0;
    double total = 0.0;
    for (size_t i = 0; i < length; ++i)
    {
        const double p = 2.0 * pi * (double) i / (double) length;
        const double w = 0.35875 - 0.48829 * std::cos(p) + 0.14128 * std::cos(2.0 * p) - 0.01168 * std::cos(3.0 * p);
        sum += w * (double) x[from + i] * std::polar(1.0, -2.0 * pi * f * (double) i / fs);
        total += w;
    }
    return 2.0 * std::abs(sum) / total;
}

// A chord (or a note) of plucked strings, each with overtones; the peak is about -12 dBFS.
Signal strum(const std::vector<double>& notes, double seconds, double decay)
{
    Signal x((size_t) (seconds * fs));
    for (size_t i = 0; i < x.size(); ++i)
    {
        const double t = (double) i / fs;
        double v = 0.0;
        for (double f : notes)
            for (int h = 1; h < 16; ++h)
                v += 0.16 / (double) notes.size() / h * std::sin(2.0 * pi * h * f * t + h) * std::exp(-t / decay * (1.0 + 0.15 * h));
        x[i] = (float) v;
    }
    return x;
}

double levelDb(const Signal& x, double from, double to)
{
    return tp::test::toDb(tp::test::rms(x, (size_t) (from * fs), (size_t) (to * fs)));
}
} // namespace

TEST_CASE("Fuzz: Warmth sets the 2nd harmonic to 0.6 x Warmth of the note, at every playing level", "[fuzz]")
{
    // a sine clipped with the bias w x its peak is a pulse whose 2nd harmonic is w x the fundamental
    for (float warmth : { 0.25f, 0.5f, 1.0f })
        for (float level : { 0.5f, 0.1f, 0.03f })
        {
            auto p = bare();
            p.fuzz = 0.9f;
            p.warmth = warmth;
            const auto y = run(p, tp::test::sine(220.0, fs, 48000, level));
            const double share = tone(y, 440.0, 24000, 16384) / tone(y, 220.0, 24000, 16384);
            INFO("Warmth " << warmth << ", level " << level << ": " << share << ", formula " << 0.6 * warmth);
            CHECK(std::abs(share - 0.6 * warmth) < 0.03);
        }
    const auto y = run(bare(), tp::test::sine(220.0, fs, 48000, 0.25f));
    CHECK(tone(y, 440.0, 24000, 16384) < 0.001 * tone(y, 220.0, 24000, 16384));   // Warmth 0: only odd harmonics
}

TEST_CASE("Fuzz: Bloom brings more of it in while a note rings, and starts again at a pick", "[fuzz]")
{
    auto p = bare();
    p.fuzz = 0.8f;
    p.warmth = 0.2f;
    p.bloom = 1.0f;
    p.bloomMs = 400.0f;
    // two notes of 1.5 s, the second one a new pick after a short stop
    Signal x(4800, 0.0f);
    for (int note = 0; note < 2; ++note)
    {
        const auto s = tp::test::sine(220.0, fs, 72000, 0.25f);
        x.insert(x.end(), s.begin(), s.end());
        x.insert(x.end(), 9600, 0.0f);
    }
    const auto y = run(p, x);
    auto share = [&](double at) { const auto from = (size_t) (at * fs); return tone(y, 440.0, from, 4096) / tone(y, 220.0, from, 4096); };
    const double early = share(0.13), late = share(1.45), again = share(1.83);
    INFO("early " << early << ", late " << late << ", at the next pick " << again);
    CHECK(early < 0.25);
    CHECK(late > 0.5);
    CHECK(again < 0.25);
}

TEST_CASE("Fuzz: Touch cleans it up for soft playing; Starve chokes a note as it fades", "[fuzz]")
{
    auto thirdDb = [](float touch, float level)
    {
        auto p = bare();
        p.touch = touch;
        const auto y = run(p, tp::test::sine(220.0, fs, 36000, level));
        return tp::test::toDb(tone(y, 660.0, 18000, 16384) / tone(y, 220.0, 18000, 16384));
    };
    CHECK(std::abs(thirdDb(0.0f, 0.25f) - thirdDb(1.0f, 0.25f)) < 0.5);   // a normal pick: the same fuzz
    CHECK(thirdDb(0.0f, 0.025f) > -20.0);                                 // 20 dB softer: still fuzz
    CHECK(thirdDb(1.0f, 0.025f) < -40.0);                                 // with Touch: clean

    FuzzParams p;
    p.gateDb = -100.0f;
    const auto note = strum({ 110.0 }, 2.0, 0.4);
    const auto normal = run(p, note);
    p.starve = 1.0f;
    const auto starved = run(p, note);
    INFO("at the pick " << levelDb(normal, 0.02, 0.06) << " / " << levelDb(starved, 0.02, 0.06) << " dB, after 1.5 s "
                        << levelDb(normal, 1.5, 1.7) << " / " << levelDb(starved, 1.5, 1.7) << " dB");
    CHECK(levelDb(starved, 0.02, 0.06) > levelDb(normal, 0.02, 0.06) - 8.0);
    CHECK(levelDb(starved, 1.5, 1.7) < levelDb(normal, 1.5, 1.7) - 20.0);
}

TEST_CASE("Fuzz: Clarity lowers the sound that belongs to no string of a chord", "[fuzz]")
{
    const std::vector<double> notes { 82.41, 123.6, 165.1, 207.9, 247.3, 330.0 };   // an open E chord
    const auto x = strum(notes, 1.0, 5.0);
    for (int voice = 0; voice < 3; ++voice)
    {
        auto mud = [&](float clarity)   // dB: between the strings' overtones against on them, 40 ... 1000 Hz
        {
            FuzzParams p;
            p.voice = voice;
            p.clarity = clarity;
            const auto y = run(p, x);
            double on = 0.0, between = 0.0;
            for (double f = 40.0; f < 1000.0; f += 5.9)
            {
                double nearest = 1.0e9;
                for (double note : notes)
                    nearest = std::min(nearest, std::abs(f - note * std::max(1.0, std::round(f / note))));
                const double a = tone(y, f, 14000, 32768);
                (nearest < 7.0 ? on : between) += a * a;
            }
            return 10.0 * std::log10(between / on);
        };
        const double normal = mud(0.0f), clear = mud(1.0f);
        std::printf("fuzz %s, open E chord: between the overtones %.1f dB, with Clarity 100 %% %.1f dB\n", voiceNames[voice], normal, clear);
        CHECK(clear < normal - 3.0);
    }
}

TEST_CASE("Fuzz: Octave plays the octave", "[fuzz]")
{
    const auto y = run(bare(FuzzParams::octave), tp::test::sine(440.0, fs, 36000, 0.25f));
    CHECK(tone(y, 880.0, 18000, 16384) > 2.0 * tone(y, 440.0, 18000, 16384));
}

TEST_CASE("Fuzz: the gate keeps the pauses silent; a note comes out about as loud as it went in", "[fuzz]")
{
    auto hiss = tp::test::noise(48000, 0.0009f);   // about -66 dBFS
    FuzzParams p;
    CHECK(levelDb(run(p, hiss), 0.5, 1.0) < -100.0);
    p.gateDb = -100.0f;
    CHECK(levelDb(run(p, hiss), 0.5, 1.0) > -60.0);   // without it the fuzz lifts the hiss

    const auto note = strum({ 110.0 }, 1.0, 1.2);
    for (int voice = 0; voice < FuzzParams::voiceCount; ++voice)
        for (float amount : { 0.0f, 0.3f, 0.6f, 1.0f })
        {
            FuzzParams q;
            q.voice = voice;
            q.fuzz = amount;
            const double change = levelDb(run(q, note), 0.0, 1.0) - levelDb(note, 0.0, 1.0);
            INFO(voiceNames[voice] << ", Fuzz " << amount << ": " << change << " dB");
            CHECK(std::abs(change) < 6.0);
        }
}

TEST_CASE("Fuzz: little folds back into the sound, even at full Fuzz", "[fuzz]")
{
    // 1244.5 Hz: the note's own overtones never land near these gaps; what is there has folded back
    const double f = 1244.5;
    for (int voice = 0; voice < FuzzParams::voiceCount; ++voice)
    {
        auto p = bare(voice);
        p.fuzz = 1.0f;
        p.warmth = 0.5f;
        const auto y = run(p, tp::test::sine(f, fs, 48000, 0.25f));
        const double top = std::max(tone(y, f, 24000, 16384), tone(y, 2.0 * f, 24000, 16384));
        double worst = 0.0;
        for (double q = 100.0; q < 15000.0; q += 11.7)
            if (std::abs(q - f * std::round(q / f)) > 30.0)
                worst = std::max(worst, tone(y, q, 24000, 16384));
        std::printf("fuzz %s at full: worst folded tone %.1f dB\n", voiceNames[voice], tp::test::toDb(worst / top));
        CHECK(tp::test::toDb(worst / top) < -60.0);
    }
}

TEST_CASE("Fuzz: any block size, one side or two, every rate, any level", "[fuzz]")
{
    const auto x = strum({ 110.0, 164.8 }, 0.5, 1.0);
    auto a = make({}), b = make({});
    CHECK(run(a, x, 256) == run(b, x, 37));

    // both sides the same: worked out once. When they part, the right side goes on without a jump.
    auto mono = make({}), stereo = make({}, fs, 2), apart = make({}, fs, 2);
    const auto one = run(mono, x);
    Signal l(x.size()), r(x.size()), l2(x.size()), r2(x.size()), right = x;
    for (size_t i = right.size() / 2; i < right.size(); ++i)
        right[i] += 1.0e-7f;
    for (size_t s = 0; s < x.size(); s += 100)
    {
        const float* in[2] = { x.data() + s, x.data() + s };
        float* out[2] = { l.data() + s, r.data() + s };
        stereo.process(in, out, 100);
        const float* in2[2] = { x.data() + s, right.data() + s };
        float* out2[2] = { l2.data() + s, r2.data() + s };
        apart.process(in2, out2, 100);
    }
    CHECK(l == one);
    CHECK(r == one);
    float diff = 0.0f;
    for (size_t i = 0; i < x.size(); ++i)
        diff = std::max(diff, std::abs(r2[i] - one[i]));
    INFO("right side against mono: " << diff);
    CHECK(diff < 0.002f);

    for (double rate : { 44100.0, 88200.0, 96000.0, 192000.0 })
        for (int voice = 0; voice < FuzzParams::voiceCount; ++voice)
        {
            FuzzParams p;
            p.voice = voice;
            auto e = make(p, rate);
            const auto y = run(e, tp::test::sine(220.0, rate, (int) rate / 2, 0.25f));
            INFO(rate << " Hz, " << voiceNames[voice]);
            CHECK(tp::test::allFinite(y));
            CHECK(std::abs(tp::test::toDb(tp::test::rms(y, y.size() / 2, y.size())) + 20.0) < 5.0);
        }
    for (float level : { 0.0f, 1.0e-30f, 1.0e-6f, 1.0f, 1.0e4f })
        for (int voice = 0; voice < FuzzParams::voiceCount; ++voice)
        {
            FuzzParams p;
            p.voice = voice;
            p.fuzz = p.warmth = p.bloom = p.starve = p.clarity = p.body = 1.0f;
            auto e = make(p);
            const auto y = run(e, tp::test::noise(12000, level));
            INFO(voiceNames[voice] << ", level " << level);
            CHECK(tp::test::allFinite(y));
            CHECK(*std::max_element(y.begin(), y.end()) < 2.0f);
        }
}

TEST_CASE("Fuzz: changing the voice does not click", "[fuzz]")
{
    // the steepest step of the fuzz itself, against the steepest while the voices change
    const auto x = tp::test::sine(110.0, fs, 4800, 0.25f);
    double steady = 0.0, changing = 0.0;
    auto steepest = [](const Signal& y) { double m = 0.0; for (size_t i = 1; i < y.size(); ++i) m = std::max(m, (double) std::abs(y[i] - y[i - 1])); return m; };
    FuzzParams p;
    for (int voice = 0; voice < FuzzParams::voiceCount; ++voice)
    {
        p.voice = voice;
        auto e = make(p);
        run(e, x);
        steady = std::max(steady, steepest(run(e, x)));
    }
    p.voice = 0;
    auto e = make(p);
    run(e, x);
    for (int voice : { 1, 2, 3, 0, 2 })
    {
        p.voice = voice;
        e.setParams(p);
        changing = std::max(changing, steepest(run(e, x)));
    }
    INFO("steady " << steady << ", changing " << changing);
    CHECK(changing < 1.5 * steady);
}

TEST_CASE("Fuzz: CPU", "[fuzz][cpu]")
{
    for (double rate : { 48000.0, 96000.0 })
    {
        FuzzParams p;
        p.voice = FuzzParams::wool;
        auto e = make(p, rate, 2);
        auto l = tp::test::sine(110.0, rate, (int) rate * 2, 0.25f), r = tp::test::sine(165.0, rate, (int) rate * 2, 0.25f);
        const auto t0 = std::chrono::steady_clock::now();
        for (size_t s = 0; s + 256 <= l.size(); s += 256)
        {
            const float* in[2] = { l.data() + s, r.data() + s };
            float* out[2] = { l.data() + s, r.data() + s };
            e.process(in, out, 256);
        }
        const double part = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() / 2.0;
        std::printf("fuzz CPU, two different sides, %.0f Hz: %.1f %% of one core\n", rate, 100.0 * part);
        CHECK(part < 0.5);   // wall-clock time: the limit leaves room for a busy machine
    }
}
