#include "DoublerStudio.h"

#include <algorithm>
#include <cmath>

#if defined(_MSC_VER)
#pragma warning(push, 0)   // the library's warnings, not ours
#endif
#include <signalsmith-linear/fft.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

namespace tp::detail
{

namespace
{
constexpr double pi = 3.14159265358979323846;

constexpr double pickHz = 1500.0;
constexpr double pickDelta = 3.5;     // a pick stands this far above the running median of the onset curve
constexpr double pickWinMs = 25.0;    // and is the highest within this distance
constexpr double pickMedMs = 300.0;

constexpr double driftHz = 1.0;       // each overtone of a copy drifts by about this detune
constexpr int driftSmooth = 6;        // bins of 23 Hz: one overtone moves as one piece
constexpr double driftLoHz = 150.0;   // nothing drifts below this; the low end stays tight
constexpr double burstCents = 15.0;   // at each attack, each overtone starts this far off (random), like a plucked string
constexpr double burstMs = 40.0;      // ... and settles over about this long
constexpr double marginMs = 4.0;      // the crossfade between notes ends this long before the attack
} // namespace

struct RealFft
{
    signalsmith::linear::RealFFT<float> fft;
};

// ---------------------------------------------------------------- PickFinder

PickFinder::PickFinder() : fft(std::make_unique<RealFft>()) {}
PickFinder::~PickFinder() = default;

void PickFinder::prepare(double sampleRate)
{
    fs = sampleRate;
    back = static_cast<int>(0.020 * fs / hop);
    kmed = static_cast<int>(pickMedMs * 1e-3 * fs / hop);
    peakWin = static_cast<int>(pickWinMs * 1e-3 * fs / hop);
    aHp = 1.0 - std::exp(-2.0 * pi * pickHz / fs);

    int64_t size = 1;
    while (size < 2 * kmed + peakWin + back + 8)
        size *= 2;
    ringMask = size - 1;
    for (auto* r : { &le, &rise, &flux, &odf })
        r->assign(static_cast<size_t>(size), 0.0);
    scratch.assign(static_cast<size_t>(2 * kmed + 1), 0.0);
    prevMag.assign(fftSize / 2 + 1, 0.0);
    history.assign(fftSize, 0.0f);
    fftIn.assign(fftSize, 0.0f);
    fftOut.assign(fftSize / 2, {});
    window.resize(fftSize);
    for (int i = 0; i < fftSize; ++i)   // np.hanning: symmetric
        window[static_cast<size_t>(i)] = static_cast<float>(0.5 - 0.5 * std::cos(2.0 * pi * i / (fftSize - 1)));
    fft->fft.resize(fftSize);
    reset();
}

void PickFinder::reset()
{
    lo1 = lo2 = frameSum = 0.0;
    for (auto* r : { &le, &rise, &flux, &odf, &prevMag })
        std::fill(r->begin(), r->end(), 0.0);
    std::fill(history.begin(), history.end(), 0.0f);
}

int PickFinder::process(const float* x, int64_t start, int n, int64_t* picks, int maxPicks)
{
    int found = 0;
    if (history.empty())
        return 0;
    for (int k = 0; k < n; ++k)
    {
        const int64_t s = start + k;
        const double v = x[k];
        lo1 += aHp * (v - lo1);
        const double h1 = v - lo1;
        lo2 += aHp * (h1 - lo2);
        const double h = h1 - lo2;
        frameSum += h * h;
        history[static_cast<size_t>(s & (fftSize - 1))] = x[k];
        if ((s + 1) % hop == 0)
            frame((s + 1) / hop - 1, picks, maxPicks, found);
    }
    return found;
}

double PickFinder::median(const std::vector<double>& ring, int64_t from, int64_t to)
{
    const auto count = static_cast<size_t>(to - from + 1);
    for (size_t i = 0; i < count; ++i)
        scratch[i] = ring[static_cast<size_t>((from + static_cast<int64_t>(i)) & ringMask)];
    const auto mid = scratch.begin() + static_cast<std::ptrdiff_t>(count / 2);
    std::nth_element(scratch.begin(), mid, scratch.begin() + static_cast<std::ptrdiff_t>(count));
    if (count % 2 == 1)
        return *mid;
    return 0.5 * (*mid + *std::max_element(scratch.begin(), mid));   // np.median of an even count
}

void PickFinder::frame(int64_t i, int64_t* picks, int maxPicks, int& found)
{
    auto at = [this](std::vector<double>& r, int64_t idx) -> double& { return r[static_cast<size_t>(idx & ringMask)]; };

    // rise of the high-band level in dB against its lowest point in the last 20 ms
    const double level = 10.0 * std::log10(frameSum / hop + 1e-10);
    frameSum = 0.0;
    at(le, i) = level;
    double r = 0.0;
    if (i > 0)
    {
        double lowest = at(le, i - 1);
        for (int64_t j = std::max<int64_t>(0, i - back); j < i - 1; ++j)
            lowest = std::min(lowest, at(le, j));
        r = std::max(0.0, level - lowest);
    }
    at(rise, i) = r;

    // spectral flux of the log spectrum, over the 1024 samples that end with this frame
    const int64_t first = (i + 1) * hop - fftSize;
    for (int j = 0; j < fftSize; ++j)
        fftIn[static_cast<size_t>(j)] = window[static_cast<size_t>(j)] * history[static_cast<size_t>((first + j) & (fftSize - 1))];
    fft->fft.fft(fftIn.data(), fftOut.data());
    double f = 0.0;
    for (int b = 0; b <= fftSize / 2; ++b)
    {
        const double mag = b == 0 ? std::abs(fftOut[0].real()) : b == fftSize / 2 ? std::abs(fftOut[0].imag())
                                                                                  : std::abs(fftOut[static_cast<size_t>(b)]);
        const double m = std::log1p(100.0 * mag);
        if (i > 0)
            f += std::max(0.0, m - prevMag[static_cast<size_t>(b)]);
        prevMag[static_cast<size_t>(b)] = m;
    }
    at(flux, i) = f;

    // each curve against its running median (±kmed frames, so kmed frames late)
    const int64_t j = i - kmed;
    if (j < 0)
        return;
    const double medRise = median(rise, std::max<int64_t>(0, j - kmed), i);
    const double medFlux = median(flux, std::max<int64_t>(0, j - kmed), i);
    // At a gap or a fade the medians can be zero. Keep small fluctuations in a tail
    // from outweighing real attacks. An FFT can also still see a note that just stopped.
    at(odf, j) = at(le, j) <= -99.0 || at(le, j + 1) <= -99.0 ? 0.0
        : at(rise, j) / std::max(4.0, medRise) + at(flux, j) / std::max(5.0, medFlux);

    // a pick: the highest within ±peakWin and above the running median of the sum (another kmed frames late)
    const int64_t m = j - kmed;
    if (m < 0)
        return;
    const double medOdf = median(odf, std::max<int64_t>(0, m - kmed), j);
    const double value = at(odf, m);
    double highest = value;
    for (int64_t q = std::max<int64_t>(0, m - peakWin); q <= m + peakWin; ++q)
        highest = std::max(highest, at(odf, q));
    if (value == highest && value > medOdf + pickDelta && found < maxPicks)
        picks[found++] = m * hop;
}

// ---------------------------------------------------------------- DriftStage

DriftStage::DriftStage() : fft(std::make_unique<RealFft>()) {}
DriftStage::~DriftStage() = default;

void DriftStage::prepare(double sampleRate)
{
    fs = sampleRate;
    n = fs > 140000.0 ? 8192 : fs > 70000.0 ? 4096 : 2048;   // bins of about 23 Hz at every rate
    hop = n / 8;
    bins = n / 2 + 1;
    fade = static_cast<int>(marginMs * 1e-3 * fs);
    guard = 2 * fade + 32;   // an attack is known this long before its crossfade starts
    tau = burstMs * 1e-3 * fs;
    norm = (n / hop) * 0.375;   // sum of Hann² over the overlapping frames

    int64_t size = 1;
    while (size < n + guard + 64)
        size *= 2;
    inputMask = size - 1;
    input.assign(static_cast<size_t>(size), 0.0f);
    accMask = 2 * n - 1;
    acc.assign(static_cast<size_t>(2 * n), 0.0f);
    window.resize(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i)   // periodic Hann: Hann² adds up to exactly `norm`
        window[static_cast<size_t>(i)] = static_cast<float>(0.5 - 0.5 * std::cos(2.0 * pi * i / n));
    frameBuf.assign(static_cast<size_t>(n), 0.0f);
    mag.assign(static_cast<size_t>(bins), 0.0f);
    spectrum.assign(static_cast<size_t>(n / 2), {});
    peaks.assign(static_cast<size_t>(bins), 0);
    kernel.resize(2 * driftSmooth + 1);
    double sum = 0.0;
    for (int i = 0; i <= 2 * driftSmooth; ++i)   // np.hanning(13)
    {
        kernel[static_cast<size_t>(i)] = static_cast<float>(0.5 - 0.5 * std::cos(2.0 * pi * i / (2 * driftSmooth)));
        sum += kernel[static_cast<size_t>(i)];
    }
    for (auto& k : kernel)
        k = static_cast<float>(k / sum);
    voices.resize(maxVoices);
    for (auto& v : voices)
    {
        v.rate.assign(static_cast<size_t>(bins), 0.0f);
        v.burst.assign(static_cast<size_t>(bins), 0.0f);
    }
    fft->fft.resize(static_cast<size_t>(n));

    // the inverse FFT's scale, measured once: forward and back must give the input
    std::fill(frameBuf.begin(), frameBuf.end(), 0.0f);
    frameBuf[0] = 1.0f;
    fft->fft.fft(frameBuf.data(), spectrum.data());
    fft->fft.ifft(spectrum.data(), frameBuf.data());
    inverseScale = 1.0 / frameBuf[0];

    reset(0, 0.0);
}

void DriftStage::reset(uint64_t seed, double amount)
{
    rng = {};
    rng.state = seed;
    count = 0;
    std::fill(input.begin(), input.end(), 0.0f);
    std::fill(acc.begin(), acc.end(), 0.0f);
    for (auto& v : voices)
        v.active = false;
    if (voices.empty())
        return;
    auto& v = voices[0];
    v.active = v.first = true;
    v.a = 0;
    v.b = open;
    v.t0 = fade;
    drawFields(v, amount);
}

// A new drift field: a random drift rate and a random attack detune per bin, smooth over driftSmooth bins.
void DriftStage::drawFields(Voice& v, double amount)
{
    auto draw = [this](std::vector<float>& out, double scale)
    {
        for (int i = 0; i < bins; ++i)
            frameBuf[static_cast<size_t>(i)] = static_cast<float>(rng.normal());
        double sum = 0.0, sum2 = 0.0;
        for (int i = 0; i < bins; ++i)   // np.convolve(..., "same")
        {
            double s = 0.0;
            for (int j = 0; j <= 2 * driftSmooth; ++j)
            {
                const int src = i + driftSmooth - j;
                if (src >= 0 && src < bins)
                    s += frameBuf[static_cast<size_t>(src)] * kernel[static_cast<size_t>(j)];
            }
            out[static_cast<size_t>(i)] = static_cast<float>(s);
            sum += s;
            sum2 += s * s;
        }
        const double mean = sum / bins;
        const double stdev = std::sqrt(std::max(0.0, sum2 / bins - mean * mean));
        for (int i = 0; i < bins; ++i)
        {
            const double f = static_cast<double>(i) * fs / n;
            out[static_cast<size_t>(i)] = f < driftLoHz ? 0.0f : static_cast<float>(out[static_cast<size_t>(i)] / (stdev + 1e-12) * scale);
        }
    };
    draw(v.rate, 2.0 * pi * amount * driftHz / fs);   // rad per sample
    draw(v.burst, amount * burstCents);               // cents, turned into the burst's final phase below
    for (int i = 0; i < bins; ++i)
    {
        const double f = static_cast<double>(i) * fs / n;
        v.burst[static_cast<size_t>(i)] = static_cast<float>(2.0 * pi * f / fs * (std::pow(2.0, v.burst[static_cast<size_t>(i)] / 1200.0) - 1.0) * tau);
    }
}

void DriftStage::attack(int64_t s, double amount)
{
    const int64_t edge = std::max<int64_t>(0, s - 2 * fade);
    Voice* current = nullptr;
    Voice* freeSlot = nullptr;
    for (auto& v : voices)
    {
        if (v.active && v.b == open)
            current = &v;
        else if (! v.active && freeSlot == nullptr)
            freeSlot = &v;
    }
    if (freeSlot == nullptr || (current != nullptr && edge <= current->a))
        return;   // too close to the last attack, or no free voice: this note keeps the last drift
    if (current != nullptr)
        current->b = edge;
    freeSlot->active = true;
    freeSlot->first = false;
    freeSlot->a = edge;
    freeSlot->b = open;
    freeSlot->t0 = edge + fade;
    drawFields(*freeSlot, amount);
}

// This note's share of the signal: fades in over [a, a + fade), out over [b, b + fade).
double DriftStage::gain(const Voice& v, int64_t t) const
{
    double g = 1.0;
    if (! v.first)
    {
        if (t < v.a)
            return 0.0;
        if (t < v.a + fade)
            g = static_cast<double>(t - v.a + 1) / fade;
    }
    if (v.b != open)
    {
        if (t >= v.b + fade)
            return 0.0;
        if (t >= v.b)
            g = 1.0 - static_cast<double>(t - v.b + 1) / fade;
    }
    return g;
}

void DriftStage::frame(int64_t end)
{
    const int64_t start = end - n;
    const int64_t centre = start + n / 2;
    for (auto& v : voices)
    {
        if (! v.active)
            continue;
        if (v.b != open && v.b + fade <= start)
        {
            v.active = false;
            continue;
        }
        if (! v.first && v.a >= end)
            continue;

        for (int i = 0; i < n; ++i)
            frameBuf[static_cast<size_t>(i)] = static_cast<float>(window[static_cast<size_t>(i)] * input[static_cast<size_t>((start + i) & inputMask)]
                                                                  * gain(v, start + i));
        const int64_t age = std::max<int64_t>(0, centre - v.t0);
        if (age > 0)
        {
            fft->fft.fft(frameBuf.data(), spectrum.data());
            const int half = n / 2;
            float highest = 0.0f;
            for (int b = 0; b < bins; ++b)
            {
                mag[static_cast<size_t>(b)] = b == 0 ? std::abs(spectrum[0].real()) : b == half ? std::abs(spectrum[0].imag())
                                                                                              : std::abs(spectrum[static_cast<size_t>(b)]);
                highest = std::max(highest, mag[static_cast<size_t>(b)]);
            }
            const float threshold = highest * 1e-3f;
            int found = 0;
            for (int b = 2; b < bins - 2; ++b)
            {
                const float m = mag[static_cast<size_t>(b)];
                if (m >= mag[static_cast<size_t>(b - 2)] && m >= mag[static_cast<size_t>(b - 1)] && m >= mag[static_cast<size_t>(b + 1)]
                    && m >= mag[static_cast<size_t>(b + 2)] && m > threshold)
                    peaks[static_cast<size_t>(found++)] = b;
            }
            if (found > 0)
            {
                // every bin turns with the nearest overtone peak (ties to the lower one)
                const double settle = 1.0 - std::exp(-static_cast<double>(age) / tau);
                std::complex<float> nyquist { spectrum[0].imag(), 0.0f };
                spectrum[0] = { spectrum[0].real(), 0.0f };
                int p = 0;
                for (int b = 0; b < bins; ++b)
                {
                    while (p < found - 1 && 0.5 * (peaks[static_cast<size_t>(p)] + peaks[static_cast<size_t>(p + 1)]) < b)
                        ++p;
                    const auto o = static_cast<size_t>(peaks[static_cast<size_t>(p)]);
                    const double phase = v.rate[o] * static_cast<double>(age) + v.burst[o] * settle;
                    const std::complex<float> turn { static_cast<float>(std::cos(phase)), static_cast<float>(std::sin(phase)) };
                    if (b == half)
                        nyquist *= turn;
                    else
                        spectrum[static_cast<size_t>(b)] *= turn;
                }
                spectrum[0] = { spectrum[0].real(), nyquist.real() };   // DC and Nyquist stay real (as np.fft.irfft)
            }
            fft->fft.ifft(spectrum.data(), frameBuf.data());
            for (int i = 0; i < n; ++i)
                acc[static_cast<size_t>((start + i) & accMask)] += static_cast<float>(window[static_cast<size_t>(i)] * frameBuf[static_cast<size_t>(i)] * inverseScale);
        }
        else
        {
            for (int i = 0; i < n; ++i)   // no drift yet: the frame passes as it is
                acc[static_cast<size_t>((start + i) & accMask)] += window[static_cast<size_t>(i)] * frameBuf[static_cast<size_t>(i)];
        }
    }
}

float DriftStage::process(float y)
{
    const int64_t idx = count++;
    input[static_cast<size_t>(idx & inputMask)] = y;
    const int64_t end = idx - guard + 1;
    if (end > 0 && end % hop == 0)
        frame(end);
    const auto slot = static_cast<size_t>((idx - guard - n) & accMask);
    const float out = acc[slot];
    acc[slot] = 0.0f;
    return static_cast<float>(out / norm);
}

float DriftStage::processDry(float y)
{
    const int64_t idx = count++;
    input[static_cast<size_t>(idx & inputMask)] = y;
    return input[static_cast<size_t>((idx - guard - n) & inputMask)];
}

} // namespace tp::detail
