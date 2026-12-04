// The loudness meter against EBU Tech 3341 (PLAN 19.4, test 11). The test signals are built here as Tech 3341
// describes them (stereo 1 kHz sines; a sine at A dBFS on both channels reads A LUFS), so the expected numbers come
// from the standard, not from the meter.

#include "tp/LoudnessMeter.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

namespace
{
constexpr double pi = 3.14159265358979323846;

struct Part
{
    double dbfs, seconds;
};

// Stereo 1 kHz sine, the parts one after the other (the phase runs on).
tp::LoudnessMeter measure(const std::vector<Part>& parts, double fs, int channels = 2, double freq = 1000.0)
{
    tp::LoudnessMeter m;
    m.prepare(fs, channels);
    double phase = 0.0;
    std::vector<float> l(4800);
    for (const auto& p : parts)
    {
        const double a = std::pow(10.0, p.dbfs / 20.0);
        long long left = std::llround(p.seconds * fs);
        while (left > 0)
        {
            const int n = static_cast<int>(std::min<long long>(left, static_cast<long long>(l.size())));
            for (int i = 0; i < n; ++i)
            {
                l[static_cast<size_t>(i)] = static_cast<float>(a * std::sin(phase));
                phase += 2.0 * pi * freq / fs;
            }
            const float* x[2] { l.data(), l.data() };
            m.process(x, n);
            left -= n;
        }
    }
    return m;
}
} // namespace

TEST_CASE("Loudness: EBU Tech 3341 cases 1-5 at every rate", "[loudness]")
{
    for (double fs : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        INFO("fs " << fs);
        // 1, 2: a steady tone: Momentary, Short-term and Integrated are its level
        for (double level : { -23.0, -33.0 })
        {
            const auto m = measure({ { level, 20.0 } }, fs);
            CHECK(std::abs(m.momentary() - level) < 0.1);
            CHECK(std::abs(m.shortTerm() - level) < 0.1);
            CHECK(std::abs(m.integrated() - level) < 0.1);
        }
        // 3: -36, -23, -36: the relative gate removes the quiet parts
        CHECK(std::abs(measure({ { -36, 10 }, { -23, 60 }, { -36, 10 } }, fs).integrated() + 23.0) < 0.1);
        // 4: -72 (under the absolute gate), -36, -23, -36, -72
        CHECK(std::abs(measure({ { -72, 10 }, { -36, 10 }, { -23, 60 }, { -36, 10 }, { -72, 10 } }, fs).integrated() + 23.0) < 0.1);
        // 5: -26, -20, -26: every part counts
        CHECK(std::abs(measure({ { -26, 20 }, { -20, 20.1 }, { -26, 20 } }, fs).integrated() + 23.0) < 0.1);
    }
}

TEST_CASE("Loudness: the windows are 400 ms and 3 s, and silence reads nothing", "[loudness]")
{
    const double fs = 48000.0;
    // 1 s of -20, then silence: 0.4 s later Momentary has fallen by more than 40 dB (only the K filters' few ms of
    // ringing after the abrupt stop is left in the window), and Short-term after 3 s
    auto m = measure({ { -20.0, 1.0 }, { -300.0, 0.4 } }, fs);
    CHECK(m.momentary() < -60.0);
    CHECK(m.shortTerm() > -40.0);
    m = measure({ { -20.0, 1.0 }, { -300.0, 3.0 } }, fs);
    CHECK(m.shortTerm() < -60.0);
    // half of a 3 s window loud: Short-term is 3 dB under the tone
    m = measure({ { -300.0, 5.0 }, { -20.0, 1.5 } }, fs);
    CHECK(std::abs(m.shortTerm() - (-20.0 - 10.0 * std::log10(2.0))) < 0.1);
    CHECK(std::abs(m.momentary() + 20.0) < 0.1);
    // only quiet: Integrated has nothing above -70 LUFS
    CHECK(measure({ { -75.0, 5.0 } }, fs).integrated() <= tp::LoudnessMeter::silence);
    // mono: one channel (BS.1770 sums the channels there are)
    CHECK(std::abs(measure({ { -20.0, 5.0 } }, fs, 1).integrated() - (-20.0 - 10.0 * std::log10(2.0))) < 0.1);
}

TEST_CASE("Loudness: true peak finds the peaks between the samples", "[loudness]")
{
    const double fs = 48000.0;
    // fs/4 at 45 degrees: every sample is at 0.707 of the peak (-3 dB), the waveform reaches 0 dBFS
    // (Tech 3341 allows +0.2 / -0.4 dB)
    struct Case
    {
        double freq, phase;
    };
    for (const auto& c : { Case { fs / 4.0, pi / 4.0 }, Case { fs / 6.0, pi / 6.0 }, Case { fs / 8.0, pi / 8.0 }, Case { 997.0, 0.3 },
                           Case { 19000.0, 0.7 } })
    {
        tp::LoudnessMeter m;
        m.prepare(fs, 1);
        std::vector<float> x(48000);
        for (size_t i = 0; i < x.size(); ++i)
            x[i] = static_cast<float>(std::pow(10.0, -0.5 / 20.0) * std::sin(2.0 * pi * c.freq * static_cast<double>(i) / fs + c.phase));
        const float* p[1] { x.data() };
        m.process(p, static_cast<int>(x.size()));
        INFO(c.freq << " Hz: true peak " << m.truePeak() << " dBTP, sample peak " << m.samplePeak());
        CHECK(m.truePeak() > -0.5 - 0.4);
        CHECK(m.truePeak() < -0.5 + 0.2);
    }
}
