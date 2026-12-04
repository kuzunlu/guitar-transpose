#include "tp/LoudnessMeter.h"

#include "KWeighting.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

// ITU-R BS.1770-5 / EBU R128 (PLAN 19.2). The signal is K-weighted per channel; z = the mean square, summed over the
// channels (weight 1 for left and right); loudness = -0.691 + 10 log10 z. The gating blocks are 400 ms long and start
// every 100 ms (75 % overlap), so everything here is built from 100 ms pieces.

namespace tp
{
namespace
{
constexpr double pi = 3.14159265358979323846;
constexpr int maxChannels = 2;
constexpr int phases = 4, tapsPerPhase = 24;   // true peak: 4 x oversampling

double loudnessOf(double z)
{
    return z > 0.0 ? -0.691 + 10.0 * std::log10(z) : LoudnessMeter::silence;
}

// The 4 x interpolation filter: a Kaiser-windowed sinc closed at 0.95 x half the normal rate, each phase scaled to
// pass 0 Hz exactly.
const std::array<std::array<double, tapsPerPhase>, phases>& interpolator()
{
    static const auto h = []
    {
        std::array<std::array<double, tapsPerPhase>, phases> f {};
        const int n = phases * tapsPerPhase;
        const double c = (n - 1) / 2.0, cutoff = 0.95 * 0.5 / phases, beta = 8.0;
        auto bessel = [](double x)
        {
            double sum = 1.0, term = 1.0;
            for (int k = 1; k < 30; ++k)
            {
                term *= (x / (2.0 * k)) * (x / (2.0 * k));
                sum += term;
            }
            return sum;
        };
        for (int i = 0; i < n; ++i)
        {
            const double m = i - c;
            const double sinc = std::abs(m) < 1e-12 ? 2.0 * cutoff : std::sin(2.0 * pi * cutoff * m) / (pi * m);
            const double r = m / c;
            const double w = bessel(beta * std::sqrt(std::max(0.0, 1.0 - r * r))) / bessel(beta);
            f[static_cast<size_t>(i % phases)][static_cast<size_t>(i / phases)] = sinc * w;
        }
        for (auto& phase : f)
        {
            double sum = 0.0;
            for (double v : phase)
                sum += v;
            for (double& v : phase)
                v /= sum;
        }
        return f;
    }();
    return h;
}
} // namespace

struct LoudnessMeter::Impl
{
    double fs = 48000.0;
    int channels = 2, step = 4800;
    std::array<detail::KWeighting, maxChannels> k;

    double acc = 0.0;     // the 100 ms piece being filled: the sum of K-weighted squares over the channels
    int count = 0;
    std::array<double, 30> pieces {};   // the last 3 s of pieces (mean squares)
    int piecePos = 0, pieceCount = 0;
    double momentaryZ = 0.0, shortZ = 0.0;

    std::vector<float> blocks;   // every gating block's z since reset
    size_t blockCount = 0;
    double integratedLufs = LoudnessMeter::silence;

    std::array<std::array<float, 2 * tapsPerPhase>, maxChannels> history {};
    int historyPos = 0;
    double truePeakAbs = 0.0, samplePeakAbs = 0.0;

    void reset()
    {
        for (auto& f : k)
            f.clear();
        acc = 0.0;
        count = 0;
        pieces.fill(0.0);
        piecePos = pieceCount = 0;
        momentaryZ = shortZ = 0.0;
        blockCount = 0;
        integratedLufs = LoudnessMeter::silence;
        for (auto& h : history)
            h.fill(0.0f);
        historyPos = 0;
        truePeakAbs = samplePeakAbs = 0.0;
    }

    void finishPiece()
    {
        pieces[static_cast<size_t>(piecePos)] = acc / step;
        piecePos = (piecePos + 1) % static_cast<int>(pieces.size());
        ++pieceCount;
        acc = 0.0;
        count = 0;
        auto sumLast = [this](int n)
        {
            double s = 0.0;
            for (int i = 1; i <= n; ++i)
                s += pieces[static_cast<size_t>((piecePos - i + static_cast<int>(pieces.size())) % static_cast<int>(pieces.size()))];
            return s / n;
        };
        momentaryZ = sumLast(4);
        shortZ = sumLast(30);
        if (pieceCount >= 4 && blockCount < blocks.size())
        {
            blocks[blockCount++] = static_cast<float>(momentaryZ);
            integrate();
        }
    }

    // BS.1770: the mean of the blocks above -70 LUFS sets a relative gate 10 LU under it; the mean of the blocks above
    // both gates is the integrated loudness.
    void integrate()
    {
        const double absolute = std::pow(10.0, (-70.0 + 0.691) / 10.0);
        double sum = 0.0;
        size_t n = 0;
        for (size_t i = 0; i < blockCount; ++i)
            if (blocks[i] > absolute)
            {
                sum += blocks[i];
                ++n;
            }
        if (n == 0)
        {
            integratedLufs = LoudnessMeter::silence;
            return;
        }
        const double relative = sum / static_cast<double>(n) * std::pow(10.0, -10.0 / 10.0);
        const double gate = std::max(absolute, relative);
        sum = 0.0;
        n = 0;
        for (size_t i = 0; i < blockCount; ++i)
            if (blocks[i] > gate)
            {
                sum += blocks[i];
                ++n;
            }
        integratedLufs = n > 0 ? loudnessOf(sum / static_cast<double>(n)) : LoudnessMeter::silence;
    }

    void process(const float* const* x, int n)
    {
        const auto& h = interpolator();
        for (int i = 0; i < n; ++i)
        {
            historyPos = (historyPos == 0 ? tapsPerPhase : historyPos) - 1;
            for (int c = 0; c < channels; ++c)
            {
                const float v = x[c][i];
                const double w = k[static_cast<size_t>(c)].process(v);
                acc += w * w;
                samplePeakAbs = std::max(samplePeakAbs, static_cast<double>(std::abs(v)));
                auto& hist = history[static_cast<size_t>(c)];
                hist[static_cast<size_t>(historyPos)] = hist[static_cast<size_t>(historyPos + tapsPerPhase)] = v;
                const float* r = hist.data() + historyPos;   // r[0] is the newest
                for (int ph = 0; ph < phases; ++ph)
                {
                    double y = 0.0;
                    for (int t = 0; t < tapsPerPhase; ++t)
                        y += h[static_cast<size_t>(ph)][static_cast<size_t>(t)] * r[t];
                    truePeakAbs = std::max(truePeakAbs, std::abs(y));
                }
            }
            if (++count == step)
                finishPiece();
        }
    }
};

LoudnessMeter::LoudnessMeter() : impl(std::make_unique<Impl>()) {}
LoudnessMeter::~LoudnessMeter() = default;
LoudnessMeter::LoudnessMeter(LoudnessMeter&&) noexcept = default;
LoudnessMeter& LoudnessMeter::operator=(LoudnessMeter&&) noexcept = default;

void LoudnessMeter::prepare(double sampleRate, int channels, double maxHours)
{
    impl->fs = sampleRate;
    impl->channels = std::clamp(channels, 1, maxChannels);
    impl->step = static_cast<int>(std::lround(0.1 * sampleRate));
    for (auto& f : impl->k)
        f.prepare(sampleRate);
    impl->blocks.assign(static_cast<size_t>(std::max(1.0, maxHours * 36000.0)), 0.0f);
    impl->reset();
}

void LoudnessMeter::reset() { impl->reset(); }

void LoudnessMeter::process(const float* const* x, int numSamples) { impl->process(x, numSamples); }

double LoudnessMeter::momentary() const { return impl->pieceCount > 0 ? loudnessOf(impl->momentaryZ) : silence; }
double LoudnessMeter::shortTerm() const { return impl->pieceCount > 0 ? loudnessOf(impl->shortZ) : silence; }
double LoudnessMeter::integrated() const { return impl->integratedLufs; }

double LoudnessMeter::truePeak() const
{
    return impl->truePeakAbs > 0.0 ? 20.0 * std::log10(impl->truePeakAbs) : silence;
}

double LoudnessMeter::samplePeak() const
{
    return impl->samplePeakAbs > 0.0 ? 20.0 * std::log10(impl->samplePeakAbs) : silence;
}

} // namespace tp
