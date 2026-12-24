#include "TestSignals.h"

#include "tp/DelayEngine.h"
#include "tp/SafetyLimiter.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include <chrono>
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

Stereo run(tp::DelayEngine& d, const Signal& inL, const Signal& inR, int blockSize = 256)
{
    Stereo out { Signal(inL.size()), Signal(inL.size()) };
    for (size_t start = 0; start < inL.size(); start += static_cast<size_t>(blockSize))
    {
        const int n = static_cast<int>(std::min<size_t>(static_cast<size_t>(blockSize), inL.size() - start));
        const float* i[] = { inL.data() + start, inR.data() + start };
        float* o[] = { out.left.data() + start, out.right.data() + start };
        d.process(i, o, n);
    }
    return out;
}

// Echoes only, clean: no saturation colour, no wobble, no cuts.
tp::DelayParams clean()
{
    tp::DelayParams p;
    tp::DelayEngine::applyStyle(p, 0);
    p.mix = 1.0f;
    p.feedback = 0.0f;
    return p;
}

Stereo impulse(const tp::DelayParams& p, double seconds, bool left = true, bool right = true)
{
    tp::DelayEngine d;
    d.prepare(fs, 256);
    d.setParams(p);
    Signal l(static_cast<size_t>(fs * seconds), 0.0f), r(l.size(), 0.0f);
    if (left)
        l[0] = 0.5f;
    if (right)
        r[0] = 0.5f;
    return run(d, l, r);
}

// The biggest sample in a window around a time, and where it is.
struct Peak
{
    double ms = 0.0;
    float level = 0.0f;
};

Peak peakNear(const Signal& x, double ms, double windowMs = 4.0)
{
    const auto from = static_cast<size_t>(std::max(0.0, (ms - windowMs) * fs / 1000.0));
    const auto to = std::min(x.size(), static_cast<size_t>((ms + windowMs) * fs / 1000.0));
    Peak p;
    for (size_t i = from; i < to; ++i)
        if (std::abs(x[i]) > p.level)
        {
            p.level = std::abs(x[i]);
            p.ms = static_cast<double>(i) * 1000.0 / fs;
        }
    return p;
}

double peakAll(const Stereo& s)
{
    double m = 0.0;
    for (auto* x : { &s.left, &s.right })
        for (float v : *x)
            m = std::max(m, static_cast<double>(std::abs(v)));
    return m;
}

bool finite(const Stereo& s)
{
    for (auto* x : { &s.left, &s.right })
        for (float v : *x)
            if (! std::isfinite(v))
                return false;
    return true;
}
} // namespace

TEST_CASE("Delay: echoes come at the time, and each repeat is quieter by the feedback")
{
    auto p = clean();
    p.timeMs = 250.0f;
    p.feedback = 0.5f;
    const auto out = impulse(p, 1.2);
    for (int k = 1; k <= 4; ++k)
    {
        const auto e = peakNear(out.left, 250.0 * k);
        INFO("echo " << k << " at " << e.ms << " ms, level " << e.level);
        CHECK(std::abs(e.ms - 250.0 * k) < 0.05);
        CHECK(std::abs(e.level - 0.5 * std::pow(0.5, k - 1)) < 0.02 * std::pow(0.5, k - 1) + 0.002);
    }
    // nothing between the echoes
    CHECK(peakNear(out.left, 125.0, 100.0).level < 1e-3f);
}

TEST_CASE("Delay: Ping-Pong starts on one side and bounces")
{
    auto p = clean();
    p.mode = tp::DelayParams::pingPong;
    p.timeMs = 200.0f;
    p.time2Ms = 100.0f;
    p.feedback = 0.7f;
    const bool startRight = GENERATE(false, true);
    p.startRight = startRight;
    const auto out = impulse(p, 1.0);
    const Signal& first = startRight ? out.right : out.left;
    const Signal& second = startRight ? out.left : out.right;
    // ping 200, pong 200 + 100, ping 500, pong 600
    CHECK(peakNear(first, 200.0).level > 0.2f);
    CHECK(peakNear(second, 200.0).level < 1e-3f);
    CHECK(peakNear(second, 300.0).level > 0.15f);
    CHECK(peakNear(first, 300.0).level < 1e-3f);
    CHECK(std::abs(peakNear(first, 500.0).ms - 500.0) < 0.05);
    CHECK(std::abs(peakNear(second, 600.0).ms - 600.0) < 0.05);
}

TEST_CASE("Delay: Dual times, offset, feel and groove move the echoes")
{
    SECTION("Dual")
    {
        auto p = clean();
        p.mode = tp::DelayParams::dual;
        p.timeMs = 150.0f;
        p.time2Ms = 320.0f;
        const auto out = impulse(p, 0.5);
        CHECK(std::abs(peakNear(out.left, 150.0).ms - 150.0) < 0.05);
        CHECK(std::abs(peakNear(out.right, 320.0).ms - 320.0) < 0.05);
        CHECK(peakNear(out.right, 150.0).level < 1e-3f);
    }
    SECTION("Offset and feel")
    {
        auto p = clean();
        p.timeMs = 200.0f;
        p.offsetMs = 12.0f;
        p.feelMs = -20.0f;
        const auto out = impulse(p, 0.5);
        CHECK(std::abs(peakNear(out.left, 180.0).ms - 180.0) < 0.05);
        CHECK(std::abs(peakNear(out.right, 192.0).ms - 192.0) < 0.05);
    }
    SECTION("Groove: swing makes every first repeat of a pair late, up to a triplet")
    {
        auto p = clean();
        p.timeMs = 300.0f;
        p.groove = 1.0f;
        p.feedback = 0.8f;
        const auto out = impulse(p, 1.4);
        CHECK(std::abs(peakNear(out.left, 400.0).ms - 400.0) < 0.05);    // 300 x 4/3
        CHECK(std::abs(peakNear(out.left, 600.0).ms - 600.0) < 0.05);    // back on the beat
        CHECK(std::abs(peakNear(out.left, 1000.0).ms - 1000.0) < 0.05);
        CHECK(peakNear(out.left, 300.0, 2.0).level < 1e-3f);
    }
    SECTION("Accent: the second repeat of each pair is quieter")
    {
        auto p = clean();
        p.timeMs = 100.0f;
        p.feedback = 0.9f;
        p.accent = 1.0f;
        const auto out = impulse(p, 0.5);
        const float first = peakNear(out.left, 100.0).level, second = peakNear(out.left, 200.0).level,
                    third = peakNear(out.left, 300.0).level;
        CHECK(second < 0.15f * first);
        CHECK(third > 0.7f * first);
    }
}

TEST_CASE("Delay: cross feedback sends the repeats to the other side")
{
    auto p = clean();
    p.mode = tp::DelayParams::dual;
    p.timeMs = 100.0f;
    p.time2Ms = 150.0f;
    p.feedback = 0.8f;
    p.cross = 1.0f;
    const auto out = impulse(p, 0.6, true, false);   // input only on the left
    CHECK(peakNear(out.left, 100.0).level > 0.4f);
    CHECK(peakNear(out.right, 250.0).level > 0.3f);   // the left echo, fed to the right line
    CHECK(peakNear(out.left, 200.0).level < 1e-3f);   // nothing fed back to the left itself
}

TEST_CASE("Delay: taps and Rhythm patterns")
{
    auto p = clean();
    p.mode = tp::DelayParams::rhythm;
    p.timeMs = 400.0f;
    p.feedback = 0.5f;
    p.taps[0] = { true, 0.25f, -6.0f, 0.0f };
    p.taps[1] = { true, 0.5f, 0.0f, 1.0f };   // hard right
    const auto out = impulse(p, 1.0);
    CHECK(std::abs(peakNear(out.left, 100.0).level - 0.5f * 0.501f) < 0.01f);
    CHECK(peakNear(out.left, 200.0).level < 1e-3f);
    CHECK(peakNear(out.right, 200.0).level > 0.9f);   // both sides' echo moved to the right
    CHECK(std::abs(peakNear(out.left, 400.0).level - 0.5f) < 0.01f);
    // the whole pattern repeats with the feedback
    CHECK(std::abs(peakNear(out.left, 500.0).level - 0.25f * 0.501f) < 0.01f);
    CHECK(std::abs(peakNear(out.left, 800.0).level - 0.25f) < 0.01f);

    SECTION("Warp and Shape change positions and levels")
    {
        p.warp = -1.0f;
        p.tapShape = tp::DelayParams::decay;
        p.shapeAmount = 1.0f;
        const auto pos = tp::DelayEngine::warpedPositions(p);
        CHECK(pos[0] < 0.25 * 0.25);
        const auto gains = tp::DelayEngine::shapedGains(p);
        CHECK(gains[0] > gains[1]);
    }
}

TEST_CASE("Delay: Prime Numbers puts every echo on a prime number of samples")
{
    auto p = clean();
    p.timeMs = 100.0f;   // 4800 samples
    p.primeNumbers = true;
    const auto out = impulse(p, 0.3);
    const auto e = peakNear(out.left, 100.0, 1.0);
    const auto n = static_cast<long>(std::lround(e.ms * fs / 1000.0));
    bool prime = n > 2;
    for (long d = 2; d * d <= n; ++d)
        prime = prime && n % d != 0;
    INFO("echo at sample " << n);
    CHECK(prime);
}

TEST_CASE("Delay: Feedback stops at 100 %: the repeats never grow")
{
    auto p = clean();
    p.timeMs = 100.0f;
    p.feedback = 1.0f;
    const auto full = impulse(p, 2.0);
    const float first = peakNear(full.left, 100.0).level;
    CHECK(first > 0.4f);
    for (double ms = 200.0; ms < 1950.0; ms += 100.0)
    {
        INFO("repeat at " << ms << " ms");
        CHECK(peakNear(full.left, ms).level <= first * 1.001f);
    }
    CHECK(peakNear(full.left, 1900.0).level > first * 0.9f);   // and at 100 % they do not fade

    p.feedback = 2.0f;   // more than 100 % is 100 %
    const auto over = impulse(p, 2.0);
    CHECK(peakAll(over) == peakAll(full));
}

TEST_CASE("Delay: feedback at the top stays bounded, in every style")
{
    const int style = GENERATE(range(0, tp::DelayEngine::styleCount));
    auto p = clean();
    tp::DelayEngine::applyStyle(p, style);
    p.timeMs = 90.0f;
    p.feedback = 1.0f;
    p.mode = tp::DelayParams::dual;
    p.time2Ms = 131.0f;
    p.cross = 0.3f;
    tp::DelayEngine d;
    d.prepare(fs, 256);
    d.setParams(p);
    const auto x = noise(static_cast<int>(fs * 6), 0.5f);
    const auto out = run(d, x, x);
    INFO("style " << tp::DelayEngine::style(style).name << ": peak " << peakAll(out));
    CHECK(finite(out));
    CHECK(peakAll(out) < 8.0);
}

TEST_CASE("Delay: Freeze keeps the loop going and lets nothing new in")
{
    auto p = clean();
    tp::DelayEngine::applyStyle(p, 2);   // tape: the loop normally darkens and saturates
    p.timeMs = 300.0f;
    p.feedback = 0.5f;
    tp::DelayEngine d;
    d.prepare(fs, 256);
    d.setParams(p);
    const auto x = noise(static_cast<int>(fs * 0.3), 0.3f);
    run(d, x, x);
    p.freeze = true;
    d.setParams(p);
    const Signal quiet(static_cast<size_t>(fs * 0.1), 0.0f);   // the input fades out over a few ms
    run(d, quiet, quiet);
    // new input while frozen; the frozen loop is 2 x 300 ms, so compare whole turns
    const auto loud = noise(static_cast<int>(fs * 4), 0.9f, 999);
    const auto out = run(d, loud, loud);
    const double a = rms(out.left, static_cast<size_t>(fs * 0.6), static_cast<size_t>(fs * 1.8));
    const double b = rms(out.left, static_cast<size_t>(fs * 2.4), static_cast<size_t>(fs * 3.6));
    INFO("rms " << a << " then " << b);
    CHECK(a > 0.05);
    CHECK(std::abs(20.0 * std::log10(b / a)) < 0.5);
    CHECK(peakAll(out) < 0.8);   // the loud new input never got in
}

TEST_CASE("Delay: the filters in the loop shape the first echo as the curve says")
{
    auto p = clean();
    p.timeMs = 50.0f;
    p.filters[0] = { true, tp::DelayFilter::lowPass, tp::DelayFilter::clean, 1000.0f, 0.0f, 0.7071f, 12, 0.0f };
    p.filters[1] = { true, tp::DelayFilter::bell, tp::DelayFilter::clean, 3000.0f, 6.0f, 1.0f, 12, 0.0f };
    for (double f : { 300.0, 1000.0, 2000.0, 3000.0 })
    {
        tp::DelayEngine d;
        d.prepare(fs, 256);
        d.setParams(p);
        const auto x = sine(f, fs, static_cast<int>(fs * 0.5), 0.1f);
        const auto out = run(d, x, x);
        const double measured = 20.0 * std::log10(rms(out.left, static_cast<size_t>(fs * 0.2), static_cast<size_t>(fs * 0.5)) / (0.1 / std::sqrt(2.0)));
        const double curve = tp::DelayEngine::filterResponseDb(p, f, fs, 0);
        INFO(f << " Hz: measured " << measured << " dB, curve " << curve << " dB");
        CHECK(std::abs(measured - curve) < 0.3);
    }
    p.filters[1].enabled = false;
    CHECK(std::abs(tp::DelayEngine::filterResponseDb(p, 1000.0, fs, 0) + 3.01) < 0.05);
}

TEST_CASE("Delay: Pitch in the loop climbs on every repeat")
{
    auto p = clean();
    p.timeMs = 300.0f;
    p.feedback = 0.9f;
    p.pitch = 12.0f;
    tp::DelayEngine d;
    d.prepare(fs, 256);
    d.setParams(p);
    Signal x = sine(220.0, fs, static_cast<int>(fs * 0.15), 0.3f);
    x.resize(static_cast<size_t>(fs * 0.9), 0.0f);
    const auto out = run(d, x, x);
    // the strongest frequency in the middle of the first and second echo
    auto frequency = [&out](double fromMs, double toMs)
    {
        const auto a = static_cast<size_t>(fromMs * fs / 1000.0), b = static_cast<size_t>(toMs * fs / 1000.0);
        double best = 0.0, bestLevel = 0.0;
        for (double f = 300.0; f < 1200.0; f += 1.0)
        {
            double re = 0.0, im = 0.0;
            for (size_t i = a; i < b; ++i)
            {
                const double w = std::sin(pi * static_cast<double>(i - a) / static_cast<double>(b - a));
                re += w * out.left[i] * std::cos(2.0 * pi * f * static_cast<double>(i) / fs);
                im += w * out.left[i] * std::sin(2.0 * pi * f * static_cast<double>(i) / fs);
            }
            if (re * re + im * im > bestLevel)
            {
                bestLevel = re * re + im * im;
                best = f;
            }
        }
        return best;
    };
    const double first = frequency(340.0, 420.0), second = frequency(640.0, 720.0);
    INFO("first echo " << first << " Hz, second " << second << " Hz");
    CHECK(std::abs(first - 440.0) < 5.0);
    CHECK(std::abs(second - 880.0) < 10.0);
}

TEST_CASE("Delay: time changes are smooth in Tape and Fade mode")
{
    const int mode = GENERATE(tp::DelayParams::tape, tp::DelayParams::fade);
    auto p = clean();
    p.timeChange = mode;
    p.glideMs = 100.0f;
    p.timeMs = 200.0f;
    p.feedback = 0.6f;
    tp::DelayEngine d;
    d.prepare(fs, 256);
    d.setParams(p);
    const auto x = sine(200.0, fs, static_cast<int>(fs * 3), 0.3f);
    Stereo out { Signal(x.size()), Signal(x.size()) };
    for (size_t start = 0; start < x.size(); start += 32)
    {
        if (start == static_cast<size_t>(fs))
        {
            p.timeMs = 450.0f;
            d.setParams(p);
        }
        const float* i[] = { x.data() + start, x.data() + start };
        float* o[] = { out.left.data() + start, out.right.data() + start };
        d.process(i, o, 32);
    }
    float jump = 0.0f;
    for (size_t i = static_cast<size_t>(fs * 0.5); i + 1 < out.left.size(); ++i)
        jump = std::max(jump, std::abs(out.left[i + 1] - out.left[i]));
    INFO("largest step " << jump);
    CHECK(finite(out));
    CHECK(jump < 0.15f);   // a 200 Hz sine of this size steps at most ~0.03 per sample; a click would be far more
}

TEST_CASE("Delay: Reverse plays every echo backwards")
{
    // a sweep that rises from 300 to 1500 Hz over 150 ms comes back falling. With a 200 ms time, the first
    // backward head plays the input from 150 ms down to 0 between 250 and 400 ms.
    auto change = [](bool reverse)
    {
        auto p = clean();
        p.timeMs = 200.0f;
        p.reverse = reverse;
        tp::DelayEngine d;
        d.prepare(fs, 256);
        d.setParams(p);
        Signal x(static_cast<size_t>(fs * 0.6), 0.0f);
        double phase = 0.0;
        for (size_t i = 0; i < static_cast<size_t>(fs * 0.15); ++i)
        {
            phase += 2.0 * pi * (300.0 + 1200.0 * static_cast<double>(i) / (fs * 0.15)) / fs;
            x[i] = 0.4f * static_cast<float>(std::sin(phase));
        }
        const auto out = run(d, x, x);
        auto crossings = [&out](double fromMs, double toMs)
        {
            int n = 0;
            for (auto i = static_cast<size_t>(fromMs * fs / 1000.0); i < static_cast<size_t>(toMs * fs / 1000.0); ++i)
                if ((out.left[i - 1] < 0.0f) != (out.left[i] < 0.0f))
                    ++n;
            return n / 2.0 / ((toMs - fromMs) / 1000.0);
        };
        const double early = crossings(255.0, 270.0), late = crossings(330.0, 345.0);
        INFO((reverse ? "reverse" : "forward") << ": " << early << " Hz, then " << late << " Hz");
        CHECK(finite(out));
        return late - early;
    };
    CHECK(change(false) > 300.0);   // forwards the sweep still rises
    CHECK(change(true) < -300.0);
}

TEST_CASE("Delay: Mid/Side keeps a mono input's echoes in the middle")
{
    auto p = clean();
    p.channels = tp::DelayParams::midSide;
    p.mode = tp::DelayParams::dual;
    p.timeMs = 150.0f;
    p.time2Ms = 250.0f;
    const auto out = impulse(p, 0.4);
    CHECK(std::abs(peakNear(out.left, 150.0).level - 0.5f) < 0.01f);
    CHECK(std::abs(peakNear(out.right, 150.0).level - 0.5f) < 0.01f);
    CHECK(peakNear(out.left, 250.0).level < 1e-3f);   // the side line had nothing to repeat
}

TEST_CASE("Delay: Ducking lowers the echoes while the input plays")
{
    auto p = clean();
    p.timeMs = 100.0f;
    p.feedback = 0.8f;
    auto measure = [&p](float ducking)
    {
        p.ducking = ducking;
        tp::DelayEngine d;
        d.prepare(fs, 256);
        d.setParams(p);
        const auto x = sine(300.0, fs, static_cast<int>(fs * 1.0), 0.5f);
        const auto out = run(d, x, x);
        return rms(out.left, static_cast<size_t>(fs * 0.5), static_cast<size_t>(fs * 1.0));
    };
    const double plain = measure(0.0f), ducked = measure(1.0f);
    INFO("plain " << plain << ", ducked " << ducked);
    CHECK(ducked < plain);
}

TEST_CASE("Delay: a clean echo keeps its highs, repeat after repeat")
{
    // the time falls between two samples; before 0.8.0 the 10th repeat had lost 10.7 dB at 12 kHz
    auto p = clean();
    p.timeMs = 100.0104f;
    p.feedback = 0.9f;
    Signal x(static_cast<size_t>(fs * 1.5), 0.0f);
    x[0] = 0.1f;
    tp::DelayEngine d;
    d.prepare(fs, 256);
    d.setParams(p);
    const auto y = run(d, x, x);
    auto level = [&](int repeat, double f)
    {
        const auto at = static_cast<size_t>(repeat * 0.1000104 * fs);
        double re = 0.0, im = 0.0;
        for (size_t i = at - 200; i < at + 200; ++i)
        {
            re += y.left[i] * std::cos(2.0 * 3.14159265358979 * f * static_cast<double>(i) / fs);
            im += y.left[i] * std::sin(2.0 * 3.14159265358979 * f * static_cast<double>(i) / fs);
        }
        return 10.0 * std::log10(re * re + im * im);
    };
    for (double f : { 8000.0, 12000.0 })
    {
        const double lost = level(10, 1000.0) - level(10, f);
        std::printf("  10th repeat, %.0f Hz: %.2f dB under 1 kHz\n", f, lost);
        CHECK(std::abs(lost) < 1.5);
    }
}

TEST_CASE("Delay: Flutter moves the pitch as a tape machine does, at every sample rate")
{
    for (double rate : { 44100.0, 96000.0 })
        for (float amount : { 0.5f, 1.0f })
        {
            auto p = clean();
            p.feedback = 0.0f;
            p.flutter = amount;
            tp::DelayEngine d;
            d.prepare(rate, 256);
            d.setParams(p);
            const auto x = sine(1000.0, rate, static_cast<int>(rate * 5), 0.3f);
            Signal l(x.size()), r(x.size());
            for (size_t s = 0; s + 256 <= x.size(); s += 256)
            {
                const float* i[] = { x.data() + s, x.data() + s };
                float* o[] = { l.data() + s, r.data() + s };
                d.process(i, o, 256);
            }
            // the time between the upward zero crossings, averaged over 10 periods (10 ms)
            std::vector<double> crossings;
            for (size_t n = static_cast<size_t>(rate); n < x.size() - 256; ++n)
                if (l[n - 1] < 0.0f && l[n] >= 0.0f)
                    crossings.push_back(static_cast<double>(n) - l[n] / static_cast<double>(l[n] - l[n - 1]));
            double sum = 0.0;
            size_t count = 0;
            for (size_t k = 10; k < crossings.size(); k += 10, ++count)
                sum += std::pow((crossings[k] - crossings[k - 10]) / (10.0 * rate / 1000.0) - 1.0, 2.0);
            const double percent = 100.0 * std::sqrt(sum / static_cast<double>(count));
            std::printf("  flutter %.0f %% at %.0f Hz: the pitch moves by %.2f %%\n", 100.0 * amount, rate, percent);
            const double wanted = amount * amount;   // about 1 % at the top
            CHECK(percent > 0.6 * wanted);
            CHECK(percent < 1.5 * wanted);
        }
}

TEST_CASE("Delay: CPU with everything on", "[.cpu]")
{
    auto p = clean();
    tp::DelayEngine::applyStyle(p, 9);   // oil can: wobble, flutter, diffusion
    p.mode = tp::DelayParams::dual;
    p.feedback = 0.8f;
    p.pitch = 7.0f;
    p.lofi = 0.2f;
    p.dynamics = 0.3f;
    p.ducking = 0.5f;
    p.reverse = true;
    p.oversampling = 8;
    p.outSaturation = 0.5f;
    for (int k = 0; k < tp::DelayParams::maxTaps; ++k)
        p.taps[static_cast<size_t>(k)] = { true, (k + 1) / 17.0f, -6.0f, 0.0f };
    for (int k = 0; k < tp::DelayParams::maxFilters; ++k)
        p.filters[static_cast<size_t>(k)] = { true, k % 2 == 0 ? tp::DelayFilter::lowPass : tp::DelayFilter::bell, tp::DelayFilter::raw,
                                             800.0f + 500.0f * k, 3.0f, 2.0f, 48, 0.3f };
    tp::DelayEngine d;
    d.prepare(fs, 32);
    const auto x = noise(static_cast<int>(fs * 10), 0.3f);
    Stereo out { Signal(x.size()), Signal(x.size()) };
    const auto t0 = std::chrono::steady_clock::now();
    for (size_t start = 0; start < x.size(); start += 32)
    {
        p.filters[0].freq = 800.0f + 400.0f * static_cast<float>(std::sin(static_cast<double>(start) / fs));   // modulated
        d.setParams(p);
        const float* i[] = { x.data() + start, x.data() + start };
        float* o[] = { out.left.data() + start, out.right.data() + start };
        d.process(i, o, 32);
    }
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("Delay, everything on, setParams every 32 samples: %.1f %% of one core\n", 100.0 * seconds / 10.0);
    CHECK(finite(out));
}

TEST_CASE("Safety limiter: nothing above the ceiling, nothing changed below it, broken samples silenced")
{
    tp::SafetyLimiter limiter;
    limiter.prepare(fs);
    auto quiet = sine(440.0, fs, 4800, 0.9f);
    auto copy = quiet;
    CHECK(limiter.process(quiet.data(), copy.data(), 4800) == 1.0f);
    CHECK(quiet == sine(440.0, fs, 4800, 0.9f));
    auto loud = noise(48000, 4.0f), loudR = noise(48000, 4.0f, 7);
    CHECK(limiter.process(loud.data(), loudR.data(), 48000) < 0.5f);
    float most = 0.0f;
    for (size_t i = 0; i < loud.size(); ++i)
        most = std::max ({ most, std::abs (loud[i]), std::abs (loudR[i]) });
    CHECK(most <= tp::SafetyLimiter::ceiling + 1e-6f);
    float bad[2] = { std::nanf(""), 0.5f }, other[2] = { 0.1f, INFINITY };
    limiter.process(bad, other, 2);
    CHECK((bad[0] == 0.0f && other[0] == 0.0f && other[1] == 0.0f));
}
