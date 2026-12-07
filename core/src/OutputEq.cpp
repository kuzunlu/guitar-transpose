#include "tp/OutputEq.h"

#include "Biquad.h"

#include <algorithm>
#include <cmath>

namespace tp
{
namespace
{
constexpr double pi = 3.14159265358979323846;
constexpr int maxSections = 16;   // a 192 dB/oct brickwall is 32nd order
using Sections = std::array<detail::Biquad, maxSections>;

// Bilinear Butterworth of any order: a second-order section per pole pair, Q = 1 / (2 cos phi) with phi the pair's
// angle from the negative real axis, (N - 1 - 2j) pi / 2N, and a first-order one when N is odd. A q other than
// 0.7071 (the default) lifts the pair with the highest Q (j = 0): a resonant bump.
int butterworth(Sections& s, int count, bool high, int order, double f, double q, double fs)
{
    const int pairs = order / 2;
    const double resonance = std::abs(q - 0.7071) < 1.0e-3 ? 1.0 : q / 0.7071067811865476;
    for (int k = 0; k < pairs; ++k)
    {
        double qk = 1.0 / (2.0 * std::cos((order - 1.0 - 2.0 * k) * pi / (2.0 * order)));
        if (k == 0)
            qk *= resonance;
        s[static_cast<size_t>(count++)].design(high ? detail::Biquad::highPass : detail::Biquad::lowPass, f, 0.0, qk, fs);
    }
    if (order % 2 == 1)
    {
        const double K = std::tan(pi * f / fs);
        auto& b = s[static_cast<size_t>(count++)];
        b.a1 = (K - 1.0) / (K + 1.0);
        b.a2 = 0.0;
        b.b2 = 0.0;
        b.b0 = high ? 1.0 / (1.0 + K) : K / (1.0 + K);
        b.b1 = high ? -b.b0 : b.b0;
    }
    return count;
}

// The filter sections of a band; returns how many.
int design(const OutputEqBand& b, double fs, Sections& s)
{
    int count = 0;
    const double f = std::clamp(static_cast<double>(b.freq), 10.0, 0.49 * fs);
    const double q = std::max(0.05, static_cast<double>(b.q));
    auto add = [&](int type, double freq, double gain, double qq) { s[static_cast<size_t>(count++)].design(type, freq, gain, qq, fs); };
    switch (b.type)
    {
        case OutputEqBand::lowShelf: add(detail::Biquad::lowShelf, f, b.gainDb, q); break;
        case OutputEqBand::highShelf: add(detail::Biquad::highShelf, f, b.gainDb, q); break;
        case OutputEqBand::notch: add(detail::Biquad::notch, f, 0.0, q); break;
        case OutputEqBand::bandPass: add(detail::Biquad::bandPass, f, 0.0, q); break;
        case OutputEqBand::allPass: add(detail::Biquad::allPass, f, 0.0, q); break;
        case OutputEqBand::tiltShelf:
            add(detail::Biquad::lowShelf, f, -0.5 * b.gainDb, 0.7071067811865476);
            add(detail::Biquad::highShelf, f, 0.5 * b.gainDb, 0.7071067811865476);
            break;
        case OutputEqBand::lowCut:
        case OutputEqBand::highCut:
        case OutputEqBand::brickLow:
        case OutputEqBand::brickHigh:
        {
            const bool high = b.type == OutputEqBand::lowCut || b.type == OutputEqBand::brickLow;   // a low cut is a high-pass
            const bool brick = b.type == OutputEqBand::brickLow || b.type == OutputEqBand::brickHigh;
            const int order = brick ? 32 : std::clamp(b.slope / 6, 1, 16);
            count = butterworth(s, count, high, order, f, brick ? 0.7071067811865476 : q, fs);
            break;
        }
        default: add(detail::Biquad::peak, f, b.gainDb, q); break;
    }
    return count;
}
} // namespace

struct OutputEq::Impl
{
    struct Band
    {
        OutputEqBand params;     // as designed (enabled is the fade's target)
        Sections s[2] {};        // [0] left, mid or side; [1] right
        int count = 0;
        float mix = 0.0f;        // 0 ... 1: how much of the band is heard
        bool designed = false;
    };
    std::array<Band, bands> band {};
    double fs = 48000.0;
    float fadeStep = 1.0f / 960.0f;

    float run(Band& b, int ch, float x)
    {
        for (int i = 0; i < b.count; ++i)
            x = b.s[ch][static_cast<size_t>(i)].process(x);
        return x;
    }
};

OutputEq::OutputEq() : impl(std::make_unique<Impl>()) {}
OutputEq::~OutputEq() = default;

void OutputEq::prepare(double sampleRate)
{
    impl->fs = sampleRate;
    impl->fadeStep = static_cast<float>(1.0 / (0.02 * sampleRate));
    for (auto& b : impl->band)   // at the new rate now: setBands may not come again if nothing changes
    {
        b.count = design(b.params, sampleRate, b.s[0]);
        b.s[1] = b.s[0];
        b.designed = true;
    }
    reset();
}

void OutputEq::reset()
{
    for (auto& b : impl->band)
    {
        b.mix = b.params.enabled ? 1.0f : 0.0f;
        for (auto& side : b.s)
            for (auto& section : side)
                section.clear();
    }
}

void OutputEq::setBands(const Bands& wanted)
{
    for (int i = 0; i < bands; ++i)
    {
        auto& b = impl->band[static_cast<size_t>(i)];
        const auto& want = wanted[static_cast<size_t>(i)];
        auto shape = want;
        shape.enabled = b.params.enabled;
        if (! b.designed || ! (shape == b.params))
        {
            const int oldCount = b.count;
            Sections fresh {};
            b.count = design(want, impl->fs, fresh);
            for (auto& side : b.s)
                for (int k = 0; k < b.count; ++k)
                {
                    auto& section = side[static_cast<size_t>(k)];
                    const double z1 = section.z1, z2 = section.z2;
                    section = fresh[static_cast<size_t>(k)];
                    if (b.count == oldCount && want.placement == b.params.placement)   // the same filter moved: keep its state
                    {
                        section.z1 = z1;
                        section.z2 = z2;
                    }
                }
            b.designed = true;
        }
        if (want.enabled && b.mix <= 0.0f && ! b.params.enabled)   // switched on: start from silence in the filter
            for (auto& side : b.s)
                for (auto& section : side)
                    section.clear();
        b.params = want;
    }
}

void OutputEq::process(float& left, float& right)
{
    for (auto& b : impl->band)
    {
        const float target = b.params.enabled ? 1.0f : 0.0f;
        if (b.mix == target && target == 0.0f)
            continue;
        b.mix = target > b.mix ? std::min(target, b.mix + impl->fadeStep) : std::max(target, b.mix - impl->fadeStep);
        float l = left, r = right;
        switch (b.params.placement)
        {
            case OutputEqBand::left: l = impl->run(b, 0, left); break;
            case OutputEqBand::right: r = impl->run(b, 1, right); break;
            case OutputEqBand::mid:
            {
                const float m = impl->run(b, 0, 0.5f * (left + right)), d = 0.5f * (left - right);
                l = m + d;
                r = m - d;
                break;
            }
            case OutputEqBand::side:
            {
                const float m = 0.5f * (left + right), d = impl->run(b, 0, 0.5f * (left - right));
                l = m + d;
                r = m - d;
                break;
            }
            default:
                l = impl->run(b, 0, left);
                r = impl->run(b, 1, right);
                break;
        }
        left += b.mix * (l - left);
        right += b.mix * (r - right);
    }
}

bool OutputEq::active() const
{
    for (const auto& b : impl->band)
        if (b.params.enabled || b.mix > 0.0f)
            return true;
    return false;
}

double OutputEq::responseDb(const OutputEqBand& band, double freq, double sampleRate)
{
    Sections s {};
    const int count = design(band, sampleRate, s);
    double db = 0.0;
    for (int i = 0; i < count; ++i)
        db += s[static_cast<size_t>(i)].responseDb(freq, sampleRate);
    return db;
}

} // namespace tp
