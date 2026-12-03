#include "tp/ToneMatch.h"

#include <algorithm>
#include <cmath>
#include <complex>

#if defined(_MSC_VER)
#pragma warning(push, 0)   // the library's warnings, not ours
#endif
#include <signalsmith-linear/fft.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

namespace tp
{

namespace
{
constexpr double pi = 3.14159265358979323846;

// 20 log10 |pickup low-pass| at f, for a pickup at f0 with resonance q
double pickupDb(double f, double f0, double q)
{
    const double u = f / f0;
    return -10.0 * std::log10((1.0 - u * u) * (1.0 - u * u) + (u / q) * (u / q));
}
} // namespace

// ---------------------------------------------------------------- ToneMatch

ToneMatch::Coeffs ToneMatch::design(double sampleRate, double ratio, double amount, double pickupHz, double resonance)
{
    auto make = [&](double a)
    {
        // the shifter moved the pickup's peak to pickupHz * ratio; put it at pickupHz * ratio^(1 - a)
        const double top = 0.45 * sampleRate;
        const double fb = std::clamp(pickupHz * ratio, 100.0, top);
        const double fa = std::clamp(pickupHz * std::pow(ratio, 1.0 - a), 100.0, top);
        const double K = 2.0 * sampleRate;
        const double wa = K * std::tan(pi * fa / sampleRate);   // pre-warped: the peaks land where they should
        const double wb = K * std::tan(pi * fb / sampleRate);
        const double q = std::max(resonance, 0.1);
        // C(s) = (wa^2 / wb^2) (s^2 + wb/q s + wb^2) / (s^2 + wa/q s + wa^2), bilinear transform
        const double g = (wa * wa) / (wb * wb);
        const double n0 = g * (K * K + wb / q * K + wb * wb), n1 = g * (2.0 * wb * wb - 2.0 * K * K), n2 = g * (K * K - wb / q * K + wb * wb);
        const double d0 = K * K + wa / q * K + wa * wa, d1 = 2.0 * wa * wa - 2.0 * K * K, d2 = K * K - wa / q * K + wa * wa;
        return Coeffs { n0 / d0, n1 / d0, n2 / d0, d1 / d0, d2 / d0 };
    };
    auto worstDb = [&](const Coeffs& k)
    {
        double worst = 0.0;
        for (int i = 0; i < 160; ++i)
        {
            const double f = 20.0 * std::pow(0.49 * sampleRate / 20.0, i / 159.0);
            const std::complex<double> z1 = std::polar(1.0, -2.0 * pi * f / sampleRate), z2 = z1 * z1;
            const double db = 20.0 * std::log10(std::abs((k.b0 + k.b1 * z1 + k.b2 * z2) / (1.0 + k.a1 * z1 + k.a2 * z2)));
            worst = std::max(worst, std::abs(db));
        }
        return worst;
    };
    amount = std::clamp(amount, 0.0, 1.0);
    Coeffs k = make(amount);
    if (worstDb(k) > maxGainDb)
    {
        // big shifts would need more than 9 dB: correct only part of the way
        double lo = 0.0, hi = amount;
        for (int i = 0; i < 14; ++i)
        {
            const double mid = 0.5 * (lo + hi);
            (worstDb(make(mid)) > maxGainDb ? hi : lo) = mid;
        }
        k = make(lo);
    }
    return k;
}

void ToneMatch::prepare(double sampleRate, int numChannels)
{
    fs = sampleRate;
    z1.assign(static_cast<size_t>(std::max(numChannels, 0)), 0.0);
    z2.assign(z1.size(), 0.0);
    lastRatio = -1.0;
    c = {};
}

void ToneMatch::setParams(double ratio, double amount, double pickupHz, double resonance)
{
    if (ratio == lastRatio && amount == lastAmount && pickupHz == lastHz && resonance == lastQ)
        return;
    lastRatio = ratio;
    lastAmount = amount;
    lastHz = pickupHz;
    lastQ = resonance;
    c = design(fs, ratio, amount, pickupHz, resonance);
}

void ToneMatch::process(float* const* io, int numSamples)
{
    if (c.b0 == 1.0 && c.b1 == 0.0 && c.b2 == 0.0 && c.a1 == 0.0 && c.a2 == 0.0)
        return;
    for (size_t ch = 0; ch < z1.size(); ++ch)
    {
        double s1 = z1[ch], s2 = z2[ch];
        float* x = io[ch];
        for (int i = 0; i < numSamples; ++i)
        {
            const double in = x[i];
            const double y = c.b0 * in + s1;
            s1 = c.b1 * in - c.a1 * y + s2;
            s2 = c.b2 * in - c.a2 * y;
            x[i] = static_cast<float>(y);
        }
        z1[ch] = s1;
        z2[ch] = s2;
    }
}

void ToneMatch::reset()
{
    std::fill(z1.begin(), z1.end(), 0.0);
    std::fill(z2.begin(), z2.end(), 0.0);
}

double ToneMatch::responseDb(double freq, double sampleRate, double ratio, double amount, double pickupHz, double resonance)
{
    const Coeffs k = design(sampleRate, ratio, amount, pickupHz, resonance);
    const std::complex<double> z1 = std::polar(1.0, -2.0 * pi * freq / sampleRate), z2 = z1 * z1;
    return 20.0 * std::log10(std::abs((k.b0 + k.b1 * z1 + k.b2 * z2) / (1.0 + k.a1 * z1 + k.a2 * z2)));
}

// ---------------------------------------------------------------- ToneLearner

struct ToneLearner::Impl
{
    double fs = 48000.0;
    int size = 4096, hop = 2048, filled = 0;
    int64_t active = 0, needed = 1;
    std::vector<float> ring, frame, window;
    std::vector<std::complex<float>> spec;
    std::vector<double> power;
    signalsmith::linear::RealFFT<float> fft;
    int pos = 0;
};

ToneLearner::ToneLearner() : impl(std::make_unique<Impl>()) {}
ToneLearner::~ToneLearner() = default;

void ToneLearner::prepare(double sampleRate)
{
    auto& m = *impl;
    m.fs = sampleRate;
    m.size = sampleRate < 64000.0 ? 4096 : sampleRate < 128000.0 ? 8192 : 16384;   // bins of about 12 Hz
    m.hop = m.size / 2;
    m.ring.assign(static_cast<size_t>(m.size), 0.0f);
    m.frame.assign(static_cast<size_t>(m.size), 0.0f);
    m.window.resize(static_cast<size_t>(m.size));
    for (int i = 0; i < m.size; ++i)
        m.window[static_cast<size_t>(i)] = static_cast<float>(0.5 - 0.5 * std::cos(2.0 * pi * i / m.size));
    m.spec.assign(static_cast<size_t>(m.size / 2), {});
    m.power.assign(static_cast<size_t>(m.size / 2), 0.0);
    m.fft.resize(static_cast<size_t>(m.size));
    m.needed = static_cast<int64_t>(learnSeconds * sampleRate);
    if (state.load() != finished)
        state = idle;
}

void ToneLearner::start()
{
    progressValue = 0.0f;
    state = restart;
}

void ToneLearner::cancel()
{
    state = idle;
}

void ToneLearner::push(const float* const* in, int numChannels, int numSamples)
{
    int s = state.load();
    if (s == restart)
    {
        auto& m = *impl;
        std::fill(m.power.begin(), m.power.end(), 0.0);
        m.active = 0;
        m.filled = 0;
        m.pos = 0;
        state = s = learning;
    }
    if (s != learning || numChannels <= 0)
        return;
    auto& m = *impl;
    for (int i = 0; i < numSamples; ++i)
    {
        float x = 0.0f;
        for (int ch = 0; ch < numChannels; ++ch)
            x += in[ch][i];
        m.ring[static_cast<size_t>(m.pos)] = x / static_cast<float>(numChannels);
        m.pos = (m.pos + 1) % m.size;
        if (++m.filled < m.hop)
            continue;
        m.filled = 0;
        double energy = 0.0;
        for (int n = 0; n < m.size; ++n)
        {
            const float v = m.ring[static_cast<size_t>((m.pos + n) % m.size)];
            m.frame[static_cast<size_t>(n)] = v * m.window[static_cast<size_t>(n)];
            energy += static_cast<double>(v) * v;
        }
        if (energy / m.size < 1e-5)   // only frames where something is played (above about -50 dBFS)
            continue;
        m.fft.fft(m.frame.data(), m.spec.data());
        for (size_t k = 1; k < m.spec.size(); ++k)
            m.power[k] += std::norm(std::complex<double>(m.spec[k]));
        m.active += m.hop;
        progressValue = static_cast<float>(std::min(1.0, static_cast<double>(m.active) / static_cast<double>(m.needed)));
        if (m.active >= m.needed)
        {
            state = finished;
            return;
        }
    }
}

ToneLearner::Result ToneLearner::result() const
{
    const auto& m = *impl;
    std::vector<double> hz, db;
    const double top = std::min(10000.0, 0.45 * m.fs);
    for (double fc = 400.0; fc <= top; fc *= std::pow(2.0, 1.0 / 6.0))   // sixth-octave bands
    {
        const int lo = static_cast<int>(std::ceil(fc * std::pow(2.0, -1.0 / 12.0) * m.size / m.fs));
        const int hi = static_cast<int>(std::floor(fc * std::pow(2.0, 1.0 / 12.0) * m.size / m.fs));
        double sum = 0.0;
        int count = 0;
        for (int k = std::max(lo, 1); k <= hi && k < static_cast<int>(m.power.size()); ++k, ++count)
            sum += m.power[static_cast<size_t>(k)];
        if (count > 0 && sum > 0.0)
        {
            hz.push_back(fc);
            db.push_back(10.0 * std::log10(sum / count));
        }
    }
    return fit(hz, db);
}

ToneLearner::Result ToneLearner::fit(const std::vector<double>& bandHz, const std::vector<double>& bandDb)
{
    // Model: level = c + s * 10 log10(f) + pickup(f). The strings' own fall-off (about -6 dB per octave, faster where
    // high overtones die sooner) is the free slope s; the pickup is a 2nd-order low-pass. Searched on a grid.
    Result best;
    const size_t n = bandHz.size();
    if (n < 8)
        return best;
    double bestErr = 1e300;
    for (int i = 0; i < 90; ++i)
    {
        const double f0 = 1200.0 * std::pow(9000.0 / 1200.0, i / 89.0);
        for (int j = 0; j < 60; ++j)
        {
            const double q = 0.4 * std::pow(6.0 / 0.4, j / 59.0);
            double sx = 0.0, sy = 0.0, sxx = 0.0, sxy = 0.0;
            for (size_t b = 0; b < n; ++b)
            {
                const double x = 10.0 * std::log10(bandHz[b]);
                const double y = bandDb[b] - pickupDb(bandHz[b], f0, q);
                sx += x; sy += y; sxx += x * x; sxy += x * y;
            }
            const double s = (n * sxy - sx * sy) / (n * sxx - sx * sx);
            const double c = (sy - s * sx) / n;
            double err = 0.0;
            for (size_t b = 0; b < n; ++b)
            {
                const double e = bandDb[b] - pickupDb(bandHz[b], f0, q) - (c + s * 10.0 * std::log10(bandHz[b]));
                err += e * e;
            }
            if (err < bestErr)
            {
                bestErr = err;
                best = { true, f0, q };
            }
        }
    }
    return best;
}

} // namespace tp
