#pragma once

// Runs a non-linear stage (saturation) at 2, 4, 8, 16 or 32 times the sample rate, so the overtones it makes above half the
// sample rate are filtered away instead of folding back down as harsh, out-of-tune tones (aliasing). Internal to
// tp_core.
//
// Each doubling is a linear-phase low-pass (Kaiser-windowed sinc) up and another one down. Linear phase means
// every frequency is late by the same, known amount (latency()), so a delay loop can read that much earlier and its
// echo times stay exact.

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace tp::detail
{

class Oversampler
{
public:
    static constexpr int maxFactor = 32;

    // The delay it adds, in samples at the normal rate.
    static double latency(int factor)
    {
        double total = 0.0;
        // each doubling: half its filter up and half down, less half a sample because halving keeps the second of
        // every two samples (in samples at that stage's lower rate)
        for (int s = 0; s < stagesOf(factor); ++s)
            total += ((taps[s] - 1) / 2.0 - 0.5) / static_cast<double>(1 << s);
        return total;
    }

    // 1, 2, 4, 8, 16 or 32. Clears the filters when it changes.
    void setFactor(int f)
    {
        f = f >= 32 ? 32 : f >= 16 ? 16 : f >= 8 ? 8 : f >= 4 ? 4 : f >= 2 ? 2 : 1;
        if (f == factor)
            return;
        factor = f;
        clear();
    }
    int getFactor() const { return factor; }

    void clear()
    {
        for (auto& s : up)
            s.clear();
        for (auto& s : down)
            s.clear();
    }

    // x through fn at the higher rate. fn: float(float), called factor times.
    template <typename Fn>
    float process(float x, Fn&& fn)
    {
        if (factor == 1)
            return fn(x);
        float a[maxFactor], b[maxFactor];
        a[0] = x;
        int n = 1;
        const int stages = stagesOf(factor);
        for (int s = 0; s < stages; ++s)
        {
            for (int i = 0; i < n; ++i)
                up[s].process(a[i], b[2 * i], b[2 * i + 1]);
            n *= 2;
            std::copy(b, b + n, a);
        }
        for (int i = 0; i < n; ++i)
            a[i] = fn(a[i]);
        for (int s = stages - 1; s >= 0; --s)
        {
            n /= 2;
            for (int i = 0; i < n; ++i)
                b[i] = down[s].process(a[2 * i], a[2 * i + 1]);
            std::copy(b, b + n, a);
        }
        return a[0];
    }

    // process() in two halves, for a stage that needs every channel at once: x becomes `factor` samples at the
    // higher rate (out), and downsample() takes them back to one.
    void upsample(float x, float* out)
    {
        float b[maxFactor];
        out[0] = x;
        int n = 1;
        for (int s = 0; s < stagesOf(factor); ++s)
        {
            for (int i = 0; i < n; ++i)
                up[s].process(out[i], b[2 * i], b[2 * i + 1]);
            n *= 2;
            std::copy(b, b + n, out);
        }
    }
    float downsample(const float* in)
    {
        float a[maxFactor], b[maxFactor];
        int n = factor;
        std::copy(in, in + n, a);
        for (int s = stagesOf(factor) - 1; s >= 0; --s)
        {
            n /= 2;
            for (int i = 0; i < n; ++i)
                b[i] = down[s].process(a[2 * i], a[2 * i + 1]);
            std::copy(b, b + n, a);
        }
        return a[0];
    }

private:
    // The first doubling needs the sharpest filter, and it is closed below half the normal rate (flat to about
    // 0.39 x the rate, -70 dB from 0.5 x, at 48 kHz: 18.7 and 24 kHz): a halfband filter would let overtones just
    // under that edge through, and their mirror images just above it, and the next saturation would mix the two
    // back down into the audio. The later doublings only keep the audio band and remove its images, which are far
    // away, but just as deeply (-80 dB): a weak image would mix with the note in the distortion too.
    static constexpr int stageCount = 5;
    static constexpr int taps[stageCount] = { 79, 23, 15, 15, 15 };
    static constexpr double betas[stageCount] = { 7.0, 8.0, 8.0, 8.0, 8.0 };
    static constexpr double cutoffs[stageCount] = { 0.2225, 0.25, 0.25, 0.25, 0.25 };   // in cycles per sample at the higher rate
    static int stagesOf(int factor) { return factor >= 32 ? 5 : factor >= 16 ? 4 : factor >= 8 ? 3 : factor >= 4 ? 2 : factor >= 2 ? 1 : 0; }

    struct Filter
    {
        std::vector<float> h;
        Filter(int n, double beta, double cutoff)
        {
            const double pi = 3.14159265358979323846;
            const int c = (n - 1) / 2;
            auto bessel = [](double x)
            {
                double sum = 1.0, term = 1.0;
                for (int k = 1; k < 25; ++k)
                {
                    term *= (x / (2.0 * k)) * (x / (2.0 * k));
                    sum += term;
                }
                return sum;
            };
            h.resize(static_cast<size_t>(n));
            double total = 0.0;
            for (int i = 0; i < n; ++i)
            {
                const int m = i - c;
                const double sinc = m == 0 ? 2.0 * cutoff : std::sin(2.0 * pi * cutoff * m) / (pi * m);
                const double r = static_cast<double>(m) / c;
                const double window = bessel(beta * std::sqrt(std::max(0.0, 1.0 - r * r))) / bessel(beta);
                h[static_cast<size_t>(i)] = static_cast<float>(sinc * window);
                total += sinc * window;
            }
            for (auto& v : h)
                v = static_cast<float>(v / total);   // unity gain at 0 Hz
        }
    };
    static const Filter& filter(int stage)
    {
        static const Filter f[stageCount] = { Filter(taps[0], betas[0], cutoffs[0]), Filter(taps[1], betas[1], cutoffs[1]),
                                              Filter(taps[2], betas[2], cutoffs[2]), Filter(taps[3], betas[3], cutoffs[3]),
                                              Filter(taps[4], betas[4], cutoffs[4]) };
        return f[stage];
    }

    // Doubles the rate: zeros between the samples, then the filter (times 2 for the lost energy). The history is a
    // ring stored twice, so the newest samples are always one straight run (nothing is shifted).
    struct Up
    {
        int stage = 0, pos = 0;
        std::array<float, 128> x {};
        void clear()
        {
            x.fill(0.0f);
            pos = 0;
        }
        void process(float in, float& even, float& odd)
        {
            const auto& h = filter(stage).h;
            const int n = static_cast<int>(h.size()), size = (n + 1) / 2;
            pos = (pos == 0 ? size : pos) - 1;
            x[static_cast<size_t>(pos)] = x[static_cast<size_t>(pos + size)] = in;
            const float* r = x.data() + pos;   // r[0] is the newest
            float e = 0.0f, o = 0.0f;
            for (int k = 0; 2 * k < n; ++k)
                e += h[static_cast<size_t>(2 * k)] * r[k];
            for (int k = 0; 2 * k + 1 < n; ++k)
                o += h[static_cast<size_t>(2 * k + 1)] * r[k];
            even = 2.0f * e;
            odd = 2.0f * o;
        }
    };

    // Halves the rate: the filter, then every second sample.
    struct Down
    {
        int stage = 0, pos = 0;
        std::array<float, 256> x {};
        void clear()
        {
            x.fill(0.0f);
            pos = 0;
        }
        void push(float v, int size)
        {
            pos = (pos == 0 ? size : pos) - 1;
            x[static_cast<size_t>(pos)] = x[static_cast<size_t>(pos + size)] = v;
        }
        float process(float first, float second)
        {
            const auto& h = filter(stage).h;
            const int n = static_cast<int>(h.size());
            push(first, n);
            push(second, n);
            const float* r = x.data() + pos;
            float y = 0.0f;
            for (int k = 0; k < n; ++k)
                y += h[static_cast<size_t>(k)] * r[k];
            return y;
        }
    };

public:
    Oversampler()
    {
        for (int s = 0; s < stageCount; ++s)
        {
            up[s].stage = s;
            down[s].stage = s;
        }
    }

private:
    int factor = 1;
    Up up[stageCount];
    Down down[stageCount];
};

} // namespace tp::detail
