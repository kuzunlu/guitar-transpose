// The delay and the reverb at every common sample rate and block size, and the delay's oversampled saturation.

#include "TestSignals.h"

#include "Biquad.h"

#include "tp/DelayEngine.h"
#include "tp/Modulation.h"
#include "tp/ReverbEngine.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace tp::test;

namespace
{
struct Stereo
{
    Signal left, right;
};

template <typename Engine>
Stereo run(Engine& e, const Signal& inL, const Signal& inR, int blockSize)
{
    Stereo out { Signal(inL.size()), Signal(inL.size()) };
    for (size_t start = 0; start < inL.size(); start += static_cast<size_t>(blockSize))
    {
        const int n = static_cast<int>(std::min<size_t>(static_cast<size_t>(blockSize), inL.size() - start));
        const float* i[] = { inL.data() + start, inR.data() + start };
        float* o[] = { out.left.data() + start, out.right.data() + start };
        e.process(i, o, n);
    }
    return out;
}

// Where the biggest sample is in a window, with the parabola through its neighbours (sub-sample).
double peakPosition(const Signal& x, size_t from, size_t to)
{
    size_t best = from;
    for (size_t i = from; i < to; ++i)
        if (std::abs(x[i]) > std::abs(x[best]))
            best = i;
    const double a = std::abs(x[best - 1]), b = std::abs(x[best]), c = std::abs(x[best + 1]);
    const double d = a - 2.0 * b + c;
    return static_cast<double>(best) + (d != 0.0 ? 0.5 * (a - c) / d : 0.0);
}

// Power of one frequency (Goertzel, Hann window).
double power(const Signal& x, size_t from, size_t to, double freq, double fs)
{
    double s1 = 0.0, s2 = 0.0;
    const double coef = 2.0 * std::cos(2.0 * pi * freq / fs);
    const double n = static_cast<double>(to - from);
    for (size_t i = from; i < to; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos(2.0 * pi * static_cast<double>(i - from) / n);
        const double s = w * x[i] + coef * s1 - s2;
        s2 = s1;
        s1 = s;
    }
    return s1 * s1 + s2 * s2 - coef * s1 * s2;
}

tp::DelayParams cleanDelay()
{
    tp::DelayParams p;
    tp::DelayEngine::applyStyle(p, 0);
    p.mix = 1.0f;
    p.feedback = 0.0f;
    return p;
}
} // namespace

TEST_CASE("Rates: delay echoes are on time and at their level at every sample rate and oversampling")
{
    const double fs = GENERATE(44100.0, 48000.0, 88200.0, 96000.0, 192000.0);
    const int factor = GENERATE(1, 2, 4, 8);
    auto p = cleanDelay();
    p.timeMs = 125.0f;
    p.feedback = 0.5f;
    p.oversampling = factor;

    // timing: an impulse
    {
        tp::DelayEngine d;
        d.prepare(fs, 512);
        d.setParams(p);
        Signal x(static_cast<size_t>(fs * 0.4), 0.0f);
        x[100] = 0.5f;
        const auto out = run(d, x, x, 512);
        for (int k = 1; k <= 2; ++k)
        {
            const double expected = 100.0 + k * 0.125 * fs;
            const double got = peakPosition(out.left, static_cast<size_t>(expected - 50), static_cast<size_t>(expected + 50));
            INFO(fs << " Hz, " << factor << "x, echo " << k << ": " << got - expected << " samples off");
            CHECK(std::abs(got - expected) < 0.5);
        }
    }
    // level: a 500 Hz tone, first echo at full level, the second at half
    {
        tp::DelayEngine d;
        d.prepare(fs, 512);
        p.feedback = 0.5f;
        d.setParams(p);
        Signal x = sine(500.0, fs, static_cast<int>(fs * 0.1), 0.2f);
        x.resize(static_cast<size_t>(fs * 0.4), 0.0f);
        const auto out = run(d, x, x, 512);
        const double in = rms(x, static_cast<size_t>(fs * 0.02), static_cast<size_t>(fs * 0.08));
        const double first = rms(out.left, static_cast<size_t>(fs * 0.145), static_cast<size_t>(fs * 0.205));
        const double second = rms(out.left, static_cast<size_t>(fs * 0.27), static_cast<size_t>(fs * 0.33));
        INFO(fs << " Hz, " << factor << "x: first " << 20.0 * std::log10(first / in) << " dB, second " << 20.0 * std::log10(second / in) << " dB");
        CHECK(std::abs(20.0 * std::log10(first / in)) < 0.1);
        CHECK(std::abs(20.0 * std::log10(second / in) + 6.02) < 0.1);
    }
}

TEST_CASE("Rates: the delay sounds the same whatever the block size")
{
    const double fs = GENERATE(44100.0, 96000.0);
    auto p = cleanDelay();
    tp::DelayEngine::applyStyle(p, 9);   // oil can: wobble, flutter, diffusion, saturation
    p.mode = tp::DelayParams::pingPong;
    p.feedback = 0.7f;
    p.oversampling = 4;
    p.pitch = 5.0f;
    p.taps[0] = { true, 0.3f, -3.0f, -0.5f };
    p.filters[0] = { true, tp::DelayFilter::bandPass, tp::DelayFilter::raw, 900.0f, 0.0f, 4.0f, 24, 0.3f };
    const auto x = noise(static_cast<int>(fs * 1.5), 0.3f);
    Stereo reference;
    for (int block : { 4096, 1, 7, 37, 256, 1000 })
    {
        tp::DelayEngine d;
        d.prepare(fs, block);
        d.setParams(p);
        const auto out = run(d, x, x, block);
        if (block == 4096)
        {
            reference = out;
            continue;
        }
        double diff = 0.0;
        for (size_t i = 0; i < x.size(); ++i)
            diff = std::max({ diff, static_cast<double>(std::abs(out.left[i] - reference.left[i])),
                              static_cast<double>(std::abs(out.right[i] - reference.right[i])) });
        INFO(fs << " Hz, block " << block << ": largest difference " << diff);
        CHECK(diff < 1e-6);
    }
}

TEST_CASE("Rates: the reverb sounds the same whatever the block size")
{
    const int style = GENERATE(range(0, tp::ReverbParams::styles + 3));   // the last three: Vintage Plate, Room and Classic
    tp::ReverbParams p;
    p.style = style;
    if (style >= tp::ReverbParams::styles)
    {
        p.style = tp::ReverbParams::vintage;
        p.vintageType = style - tp::ReverbParams::styles + 1;
    }
    p.mix = 1.0f;
    p.character = 0.5f;
    constexpr double fs = 48000.0;
    const auto x = noise(static_cast<int>(fs * 1.0), 0.3f);
    Stereo reference;
    for (int block : { 4096, 1, 7, 37, 256 })
    {
        tp::ReverbEngine r;
        r.prepare(fs, block);
        r.setParams(p);
        const auto out = run(r, x, x, block);
        if (block == 4096)
        {
            reference = out;
            continue;
        }
        double diff = 0.0;
        for (size_t i = 0; i < x.size(); ++i)
            diff = std::max({ diff, static_cast<double>(std::abs(out.left[i] - reference.left[i])),
                              static_cast<double>(std::abs(out.right[i] - reference.right[i])) });
        INFO("style " << style << ", block " << block << ": largest difference " << diff);
        CHECK(diff < 1e-5);
    }
}

TEST_CASE("Rates: the reverb rings as long at every sample rate")
{
    const int style = GENERATE(range(0, tp::ReverbParams::styles + 3));   // the last three: Vintage Plate, Room and Classic
    tp::ReverbParams p;
    p.style = style;
    if (style >= tp::ReverbParams::styles)
    {
        p.style = tp::ReverbParams::vintage;
        p.vintageType = style - tp::ReverbParams::styles + 1;
    }
    p.mix = 1.0f;
    p.space = 0.5f;
    p.shimmerAmount = 0.0f;
    // the decay time in the 1 kHz octave from the impulse response (backward integration, -5 ... -35 dB). Not the
    // whole band: at 192 kHz an impulse also holds energy up to 96 kHz, which dies fast and would shorten the number.
    auto decay = [&p](double fs)
    {
        tp::ReverbEngine r;
        r.prepare(fs, 512);
        r.setParams(p);
        Signal x(static_cast<size_t>(fs * 6.0), 0.0f);
        x[0] = 1.0f;
        auto out = run(r, x, x, 512);
        for (auto* side : { &out.left, &out.right })
        {
            tp::detail::Biquad a, b;
            // two band passes at 1 kHz (RBJ, Q 1.41): about one octave
            const double w = 2.0 * pi * 1000.0 / fs, alpha = std::sin(w) / (2.0 * 1.41);
            const double a0 = 1.0 + alpha;
            for (auto* f : { &a, &b })
            {
                f->b0 = alpha / a0;
                f->b1 = 0.0;
                f->b2 = -alpha / a0;
                f->a1 = -2.0 * std::cos(w) / a0;
                f->a2 = (1.0 - alpha) / a0;
            }
            for (auto& v : *side)
                v = b.process(a.process(v));
        }
        std::vector<double> energy(out.left.size() + 1, 0.0);
        for (size_t i = out.left.size(); i-- > 0;)
            energy[i] = energy[i + 1] + static_cast<double>(out.left[i]) * out.left[i] + static_cast<double>(out.right[i]) * out.right[i];
        double t5 = -1.0, t35 = -1.0;
        for (size_t i = 0; i < out.left.size(); ++i)
        {
            const double db = 10.0 * std::log10(energy[i] / energy[0] + 1e-30);
            if (t5 < 0.0 && db < -5.0)
                t5 = static_cast<double>(i) / fs;
            if (t35 < 0.0 && db < -35.0)
                t35 = static_cast<double>(i) / fs;
        }
        bool finite = true;
        for (float v : out.left)
            finite = finite && std::isfinite(v);
        CHECK(finite);
        return 2.0 * (t35 - t5);   // 30 dB of decay, doubled = 60 dB
    };
    const double at48 = decay(48000.0);
    for (double fs : { 44100.0, 96000.0, 192000.0 })
    {
        const double t = decay(fs);
        INFO("style " << style << ": " << t << " s at " << fs << " Hz, " << at48 << " s at 48 kHz");
        CHECK(std::abs(t / at48 - 1.0) < 0.1);
    }
}

TEST_CASE("Rates: oversampling keeps the distortion's overtones from folding back down")
{
    constexpr double fs = 48000.0, f0 = 4700.0;
    auto aliasDb = [](int factor)
    {
        tp::DelayParams p;
        tp::DelayEngine::applyStyle(p, 26);   // Distorted
        p.mix = 1.0f;
        p.feedback = 0.0f;
        p.timeMs = 20.0f;
        p.noise = 0.0f;
        p.wobbleDepth = p.flutter = 0.0f;
        p.highCutHz = 20000.0f;
        p.oversampling = factor;
        tp::DelayEngine d;
        d.prepare(fs, 512);
        d.setParams(p);
        const auto x = sine(f0, fs, static_cast<int>(fs * 0.5), 0.5f);
        const auto out = run(d, x, x, 512);
        const auto a = static_cast<size_t>(fs * 0.1), b = static_cast<size_t>(fs * 0.5);
        // every overtone above half the sample rate (the 6th ... 200th) folds back to some frequency below it; add
        // up what is there (each place once, and not on the real overtones 1 ... 5)
        double folded = 0.0;
        std::vector<double> seen;
        for (int k = 6; k <= 200; ++k)
        {
            double f = std::fmod(k * f0, fs);
            if (f > fs / 2.0)
                f = fs - f;
            bool skip = f < 50.0 || f > fs / 2.0 - 50.0;
            for (int h = 1; h <= 5; ++h)
                skip = skip || std::abs(f - h * f0) < 30.0;
            for (double g : seen)
                skip = skip || std::abs(f - g) < 30.0;
            if (skip)
                continue;
            seen.push_back(f);
            folded += power(out.left, a, b, f, fs);
        }
        return 10.0 * std::log10(folded / power(out.left, a, b, f0, fs));
    };
    const double x1 = aliasDb(1), x2 = aliasDb(2), x4 = aliasDb(4), x8 = aliasDb(8);
    std::printf("aliasing against the note: off %.1f dB, 2x %.1f dB, 4x %.1f dB, 8x %.1f dB\n", x1, x2, x4, x8);
    CHECK(x2 < x1 - 30.0);
    CHECK(x4 < x2 - 5.0);
    CHECK(x8 < x4 - 5.0);
    CHECK(x8 < -80.0);
}

TEST_CASE("Rates: modulation sources keep their timing at every sample rate")
{
    const double fs = GENERATE(44100.0, 96000.0, 192000.0);
    tp::mod::Settings st;
    st.xlfo[0].on = true;
    st.xlfo[0].rateHz = 2.0f;
    tp::mod::Sources s;
    s.prepare(fs);
    // 125 ms = a quarter cycle at 2 Hz: the default wave is in the middle
    for (int n = 0; n < static_cast<int>(0.125 * fs / 16); ++n)
        s.advance(st, 16, 0.0f, {}, nullptr, 0);
    INFO(fs << " Hz: " << s.output(0));
    CHECK(std::abs(s.output(0)) < 0.02f);
}


