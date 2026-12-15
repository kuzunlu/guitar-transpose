#include "tp/LiveEngine.h"

#include "Varispeed.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <vector>

#if defined(_MSC_VER)
#pragma warning(push, 0)   // the library's warnings, not ours
#endif
#include <signalsmith-linear/fft.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

namespace tp
{

using detail::Varispeed;
using detail::varispeed::nextPow2;

namespace
{
constexpr double pi = 3.14159265358979323846;
constexpr double twoPi = 2.0 * pi;

// Names as in Params of reference/tp_ref.py. Sizes in samples are for 48 kHz and scale with the rate.
constexpr int maxPeaks = 150;
constexpr double peakFloor = 1e-4;  // about -80 dBFS
constexpr double peakRelDb = 70.0;
constexpr double minFreq = 30.0;
constexpr double matchBins = 1.5;
constexpr int maxMissed = 8;
constexpr int guardBins = 3;        // a peak is the largest value this many bins to each side

// The reference measures every 32 samples with a 4x zero-padded FFT. Measured on its tests, every 128 samples with
// 2x padding scores the same or better (chord wobble, pitch, distance to the perfect answer) at a quarter of the
// CPU; the counts below that are in steps are scaled to keep their times.
constexpr int refHop = 32;
constexpr int hop48k = 128;
constexpr int padding = 2;

constexpr double predPhaseTol = 4.0;
constexpr int fitHops = 12;
constexpr double fitLo = 0.35;
constexpr double fitHi = 0.75;

constexpr int histLen = 9;
constexpr int histStride = 4;
constexpr int vertHalf = 8;
constexpr double betaLo = 0.6;
constexpr double betaHi = 0.8;
constexpr double maskRise = 0.010;
constexpr double maskFall = 0.003;

constexpr int uTable = 16;          // steps per (padded) bin of the window's response table
constexpr double uRange = 32.0;     // ... from -32 to +32 bins: far enough to see the neighbours' leakage
constexpr int fitRounds = 3;

double princarg(double x)
{
    return x - twoPi * std::floor((x + pi) / twoPi);
}


struct Track
{
    double om, th, mk, sl, os;
    int ms;
};
} // namespace


// ---------------------------------------------------------------- engine

struct LiveEngine::Impl
{
    Kind kind;
    bool configured = false;
    double fs = 48000.0;
    int channels = 0;
    double targetRatio = 1.0;

    Varispeed vs;
    int64_t count = 0;              // samples so far
    int hopPos = 0;
    int64_t hopIndex = 0;
    int H = hop48k, fitN = fitHops, strideN = histStride, missedN = maxMissed;

    // onset detector (detect_onsets)
    double aFast = 0.0, aSlow = 0.0, fast = 0.0, slow = 0.0;
    int refractory = 0, hold = 0;

    // idle: decided at the end of each step for the next one
    double aEnv = 0.0, env = 0.0, tonEnv = 0.0, hopRes = 0.0, hopTon = 0.0;
    bool idle = false;
    bool pendingOnset = false;
    double period = 0.0;   // single-string period in samples, zero when the waveform does not repeat
    int missingPeriod = 0, singleHops = 0;

    // predictive engine
    int N = 8192, pad = 1, NF = 8192, K = 4097, fall = 2048, minBin = 6;
    double asum = 1.0, n0 = 0.0, lag = 0.0, tauS = 960.0, aSlowTrack = 0.0, aUp = 0.0, aDn = 0.0, tol = 0.0;
    std::vector<float> window, input, frame;
    int inputSize = 1, inputMask = 0;
    signalsmith::linear::RealFFT<float> fft;
    std::vector<std::complex<float>> spec, cur, prev;
    std::vector<std::complex<double>> response;   // window's response off the bin centre, without its delay
    std::vector<float> mag;
    std::vector<std::vector<float>> hist;
    std::vector<int> peaks;
    std::vector<Track> tracks, next;
    struct Fit { double om; std::complex<double> c, self; int first, count; };
    std::vector<Fit> fits;
    std::vector<std::pair<int, std::complex<double>>> leaks;   // (peak, how much of it shows in another peak's bin)
    std::vector<char> used;
    std::vector<double> fade, mo, ms;
    std::vector<float> modelO, modelS;
    int modelMask = 0;
    std::vector<double> sxm, smm, chSxm, gOld, gNew;   // fit gate, per channel
    double hopSmm = 0.0;
    int lastJump = 0;
    float tmp[2 * vertHalf * padding + 1] {};

    explicit Impl(Kind k) : kind(k) {}

    void prepare(double sampleRate, int numChannels)
    {
        fs = sampleRate;
        channels = numChannels;
        vs.prepare(fs, channels);

        N = fs < 64000.0 ? 8192 : fs < 128000.0 ? 16384 : 32768;
        pad = padding;
        NF = N * pad;
        K = NF / 2 + 1;
        H = (kind == Kind::Predictive ? hop48k : refHop) * N / 8192;   // the varispeed alone steps as engine_a
        fitN = fitHops * refHop / hop48k;
        strideN = std::max(1, histStride * refHop / hop48k);
        missedN = maxMissed * refHop / hop48k;
        fall = N / 4;
        minBin = static_cast<int>(std::ceil(minFreq * NF / fs));

        aFast = 1.0 - std::exp(-1.0 / (fs * 0.001));
        aSlow = 1.0 - std::exp(-1.0 / (fs * 0.030));
        refractory = static_cast<int>(0.025 * fs);
        aEnv = 1.0 - std::exp(-H / (fs * 0.005));

        if (kind == Kind::Predictive)
        {
            window.resize(static_cast<size_t>(N));
            const int L = N - fall;
            asum = 0.0;
            double moment = 0.0;
            for (int n = 0; n < N; ++n)
            {
                const double s = n < L ? std::sin(0.5 * pi * n / L) : std::cos(0.5 * pi * (n - L) / fall);
                window[static_cast<size_t>(n)] = static_cast<float>(s * s);
                asum += s * s;
                moment += n * s * s;
            }
            n0 = moment / asum;
            lag = (N - 1) - n0;
            // the reference zero-pads 4x and takes the window's response as asum * exp(j 2 pi u n0 / N);
            // with less padding u reaches further from the bin centre, so the true response is used
            const int nu = static_cast<int>(2 * uRange * uTable) + 1;
            response.assign(static_cast<size_t>(nu), {});
            for (int i = 0; i < nu; ++i)
            {
                const double u = -uRange + static_cast<double>(i) / uTable;
                std::complex<double> w {}, z = std::polar(1.0, -twoPi * u * n0 / NF);
                const std::complex<double> rot = std::polar(1.0, twoPi * u / NF);
                for (int n = 0; n < N; ++n, z *= rot)
                    w += static_cast<double>(window[static_cast<size_t>(n)]) * z;
                response[static_cast<size_t>(i)] = w / asum;
            }

            tauS = 0.020 * fs;
            aSlowTrack = 1.0 - std::exp(-H / tauS);
            aUp = 1.0 - std::exp(-H / (fs * maskRise));
            aDn = 1.0 - std::exp(-H / (fs * maskFall));
            tol = matchBins * twoPi / N;

            inputSize = N;
            inputMask = N - 1;
            input.assign(static_cast<size_t>(2 * N), 0.0f);
            frame.assign(static_cast<size_t>(NF), 0.0f);
            fft.resize(static_cast<size_t>(NF));
            spec.assign(static_cast<size_t>(NF / 2), {});
            cur.assign(static_cast<size_t>(K), {});
            prev.assign(static_cast<size_t>(K), {});
            mag.assign(static_cast<size_t>(K), 0.0f);
            hist.assign(histLen, std::vector<float>(static_cast<size_t>(K), 0.0f));
            peaks.reserve(static_cast<size_t>(K));
            tracks.reserve(4096);
            fits.reserve(maxPeaks);
            leaks.reserve(static_cast<size_t>(maxPeaks) * 64);
            next.reserve(4096);
            used.reserve(4096);
            fade.resize(static_cast<size_t>(2 * H));
            for (int i = 0; i < 2 * H; ++i)
                fade[static_cast<size_t>(i)] = i < H ? (i + 1.0) / H : 1.0 - (i - H + 1.0) / H;
            mo.assign(static_cast<size_t>(2 * H), 0.0);
            ms.assign(static_cast<size_t>(2 * H), 0.0);
            const int modelSize = nextPow2(4 * H);
            modelMask = modelSize - 1;
            modelO.assign(static_cast<size_t>(modelSize), 0.0f);
            modelS.assign(static_cast<size_t>(modelSize), 0.0f);
            sxm.assign(static_cast<size_t>(fitN * channels), 0.0);
            smm.assign(static_cast<size_t>(fitN), 0.0);
            chSxm.assign(static_cast<size_t>(channels), 0.0);
            gOld.assign(static_cast<size_t>(channels), 1.0);
            gNew.assign(static_cast<size_t>(channels), 1.0);
        }
        configured = true;
    }

    void reset()
    {
        vs.setRatio(targetRatio);
        vs.reset();
        count = 0;
        hopPos = 0;
        hopIndex = 0;
        fast = slow = 0.0;
        hold = 0;
        env = tonEnv = hopRes = hopTon = 0.0;
        idle = false;
        pendingOnset = false;
        period = 0.0;
        missingPeriod = singleHops = 0;
        if (kind == Kind::Predictive)
        {
            std::fill(input.begin(), input.end(), 0.0f);
            std::fill(prev.begin(), prev.end(), std::complex<float> {});
            for (auto& h : hist)
                std::fill(h.begin(), h.end(), 0.0f);
            tracks.clear();
            std::fill(modelO.begin(), modelO.end(), 0.0f);
            std::fill(modelS.begin(), modelS.end(), 0.0f);
            std::fill(sxm.begin(), sxm.end(), 0.0);
            std::fill(smm.begin(), smm.end(), 0.0);
            std::fill(chSxm.begin(), chSxm.end(), 0.0);
            std::fill(gOld.begin(), gOld.end(), 1.0);
            std::fill(gNew.begin(), gNew.end(), 1.0);
            hopSmm = 0.0;
            lastJump = 0;
        }
    }

    bool onset(double v)
    {
        const double pw = v * v;
        fast += aFast * (pw - fast);
        bool fired = false;
        if (hold > 0)
            --hold;
        else if (fast > 6.0 * slow && fast > 1e-5)
        {
            fired = true;
            hold = refractory;
        }
        slow += aSlow * (pw - slow);
        return fired;
    }

    std::complex<double> responseAt(double u) const
    {
        const double p = (std::clamp(u, -uRange, uRange) + uRange) * uTable;
        const int i = std::min(static_cast<int>(p), static_cast<int>(response.size()) - 2);
        const double a = p - i;
        return response[static_cast<size_t>(i)] * (1.0 - a) + response[static_cast<size_t>(i + 1)] * a;
    }

    void process(const float* const* in, float* const* out, int numSamples)
    {
        const bool predictive = kind == Kind::Predictive;
        const double invCh = 1.0 / channels;
        for (int i = 0; i < numSamples; ++i)
        {
            if (hopPos == 0)
                vs.setRatio(targetRatio);
            const int64_t s = count;
            double xm = 0.0;
            for (int ch = 0; ch < channels; ++ch)
                xm += in[ch][i];
            xm *= invCh;
            const bool fired = onset(xm);

            // the residual (everything for the varispeed alone) goes into the delay line
            double resMid = 0.0, tonMid = 0.0;
            const double mO = predictive ? modelO[static_cast<size_t>(s & modelMask)] : 0.0;
            const double mS = predictive ? modelS[static_cast<size_t>(s & modelMask)] : 0.0;
            const double ramp = (hopPos + 1.0) / H;
            float ton[8] {};
            for (int ch = 0; ch < channels; ++ch)
            {
                const double x = in[ch][i];
                double res = x;
                if (predictive)
                {
                    const double g = gOld[static_cast<size_t>(ch)] + (gNew[static_cast<size_t>(ch)] - gOld[static_cast<size_t>(ch)]) * ramp;
                    res = x - g * mO;
                    ton[std::min(ch, 7)] = static_cast<float>(g * mS);
                    tonMid += g * mS;
                    chSxm[static_cast<size_t>(ch)] += x * mO;
                }
                resMid += res;
                vs.write(channels > 1 ? ch : 0, s, static_cast<float>(res));
            }
            resMid *= invCh;
            tonMid *= invCh;
            if (channels > 1)
                vs.write(channels, s, static_cast<float>(resMid));
            if (predictive)
            {
                hopSmm += mO * mO;
                hopRes += resMid * resMid;
                hopTon += tonMid * tonMid;
                input[static_cast<size_t>(s & inputMask)] = static_cast<float>(xm);
                input[static_cast<size_t>((s & inputMask) + inputSize)] = static_cast<float>(xm);
                modelO[static_cast<size_t>(s & modelMask)] = 0.0f;
                modelS[static_cast<size_t>(s & modelMask)] = 0.0f;
            }
            else
                hopRes += xm * xm;

            if (fired || hopPos == 0 || vs.untilCheck <= 0)
            {
                // Replacing a reader during a splice drops its contribution in one sample.
                // Finish the crossfade first, then reset the delay for the new attack.
                pendingOnset |= fired;
                if (pendingOnset)
                    period = 0.0;
                if (period > 0.0)
                    followPeriod();
                else
                {
                    const bool align = pendingOnset && (!predictive || vs.fadeLeft == 0);
                    vs.checkpoint(s, align, idle, H - hopPos);
                    if (align)
                        pendingOnset = false;
                }
            }
            for (int ch = 0; ch < channels; ++ch)
                out[ch][i] = (predictive ? ton[std::min(ch, 7)] : 0.0f) + vs.output(channels > 1 ? ch : 0, s);
            vs.advance();

            ++count;
            if (++hopPos == H)
            {
                hopPos = 0;
                endOfHop(s);
                ++hopIndex;
            }
        }
    }

    void endOfHop(int64_t e)
    {
        if (kind == Kind::Varispeed)
        {
            // engine_a: quiet input -> jump back to rest (the reference looks at the step it is about to play;
            // here the decision is one step late, so it needs no look-ahead)
            env += aEnv * (hopRes / H - env);
            hopRes = 0.0;
            idle = env < 1e-6;
            return;
        }

        // 1. the fit gate: share of the prediction the input confirms over the last few ms (catches muted strings)
        const auto slot = static_cast<size_t>(hopIndex % fitN);
        smm[slot] = hopSmm;
        hopSmm = 0.0;
        double smmSum = 0.0;
        for (double v : smm)
            smmSum += v;
        for (int ch = 0; ch < channels; ++ch)
        {
            sxm[slot * static_cast<size_t>(channels) + static_cast<size_t>(ch)] = chSxm[static_cast<size_t>(ch)];
            chSxm[static_cast<size_t>(ch)] = 0.0;
            double sxmSum = 0.0;
            for (int h = 0; h < fitN; ++h)
                sxmSum += sxm[static_cast<size_t>(h * channels + ch)];
            gOld[static_cast<size_t>(ch)] = gNew[static_cast<size_t>(ch)];
            if (smmSum > 1e-7 * H * fitN)
            {
                const double fit = std::clamp((sxmSum / smmSum - fitLo) / (fitHi - fitLo), 0.0, 1.0);
                const double sn = std::sin(0.5 * pi * fit);
                gNew[static_cast<size_t>(ch)] = sn * sn;
            }
            else
                gNew[static_cast<size_t>(ch)] = 1.0;
        }
        env += aEnv * (hopRes / H - env);
        tonEnv += aEnv * (hopTon / H - tonEnv);
        hopRes = hopTon = 0.0;
        idle = env < 1e-3 * tonEnv || env < 1e-8;

        const float* x = input.data() + ((e + 1) & inputMask);
        trackPeriod(x + N);
        // Once the old chord prediction has faded below -75 dB we can omit the FFT.
        // Discard stale tracks so a following chord starts from fresh measurements.
        if (period == 0.0)
            singleHops = 0;
        else if (singleHops >= 12)
        {
            if (singleHops == 12)
            {
                tracks.clear();
                std::fill(prev.begin(), prev.end(), std::complex<float> {});
                vs.dmaxEff = vs.dMaxS;
            }
            if (singleHops < 12 + histLen)
            {
                auto& row = hist[static_cast<size_t>(singleHops++ - 12)];
                std::fill(row.begin(), row.end(), 0.0f);
            }
            return;
        }
        else
            ++singleHops;
        measure(e);
    }

    // A long FFT describes the *previous* pitch during a bend. For a single string the waveform
    // itself is a much quicker guide. Compare the last 14 ms to nearby cycles, with a coarse
    // search then a full-rate, fractional-sample refinement. Reject ambiguous/non-periodic audio.
    void trackPeriod(const float* end)
    {
        const int stride = std::max(1, static_cast<int>(fs / 12000.0));
        const int length = std::min(N / 2, static_cast<int>(0.014 * fs));
        auto match = [end](int delay, int windowSize, int step)
        {
            double xy = 0, power = 0;
            for (int k = 1; k <= windowSize; k += step)
            {
                const double x = end[-k], y = end[-k - delay];
                xy += x * y;
                power += x * x + y * y;
            }
            return 2.0 * xy / (power + 1e-8 * (windowSize / step));
        };
        int candidate = 0;
        double best = 0.0;
        for (int d = std::max(4, static_cast<int>(fs / 1700)); d < std::min(N / 3, static_cast<int>(fs / 105)); d += stride)
        {
            const double c = match(d, length, stride);
            if (c > best && (d <= candidate + stride || c > best + 0.015))
            {
                candidate = d;
                best = c;
            }
        }
        if (best > (period > 0.0 ? 0.85 : 0.91))
        {
            const int len = std::max(candidate, static_cast<int>(0.004 * fs));
            int centre = candidate;
            best = 0.0;
            for (int j = candidate - 2 * stride; j <= candidate + 2 * stride; ++j)
            {
                const double c = match(j, len, 1);
                if (c > best)
                {
                    centre = j;
                    best = c;
                }
            }
            const double a = match(centre - 1, len, 1), b = match(centre + 1, len, 1);
            if (best > 0.87 && best >= a && best >= b && 2 * best - a - b > 1e-9)
            {
                period = centre + 0.5 * (b - a) / (2 * best - a - b);
                missingPeriod = 0;
                return;
            }
        }
        if (period > 0 && ++missingPeriod > 5)
            period = 0.0;
    }

    // Skip or repeat one cycle instead of switching between widely separated parts of a bend.
    // Leave enough history for both sinc readers through the entire crossfade.
    void followPeriod()
    {
        if (vs.fadeLeft > 0)
        {
            vs.untilCheck = vs.fadeLeft;
            return;
        }
        const double step = 1.0 - vs.r;
        const int fadeSamples = std::max(1, std::min(vs.spliceFadeS, static_cast<int>(0.8 * period)));
        const double lo = std::max(vs.lowest() + 1.0, vs.rest - period * 0.5);
        const double distance = step > 0.0 ? lo + period - vs.d : vs.d - lo;
        if (distance <= 0.0 && step != 0.0)
        {
            vs.jumpTo(vs.d - std::copysign(period, step), fadeSamples, false);
            vs.untilCheck = vs.fadeLeft;
        }
        else
            vs.untilCheck = step == 0.0 ? H : static_cast<int>(std::ceil(std::min<double>(H, distance / std::abs(step))));
    }

    // 2. measure the partials with everything heard so far, and predict them 2 steps ahead
    void measure(int64_t e)
    {
        const double r = vs.r;
        const float* x = input.data() + ((e + 1) & inputMask);    // the last N samples, oldest first
        for (int n = 0; n < N; ++n)
            frame[static_cast<size_t>(n)] = window[static_cast<size_t>(n)] * x[n];
        fft.fft(frame.data(), spec.data());
        cur[0] = { spec[0].real(), 0.0f };
        cur[static_cast<size_t>(K - 1)] = { spec[0].imag(), 0.0f };
        for (int k = 1; k < K - 1; ++k)
            cur[static_cast<size_t>(k)] = spec[static_cast<size_t>(k)];
        float magMax = 0.0f;
        const auto toMag = static_cast<float>(2.0 / asum);
        for (int k = 0; k < K; ++k)
        {
            const auto v = cur[static_cast<size_t>(k)];
            mag[static_cast<size_t>(k)] = std::sqrt(v.real() * v.real() + v.imag() * v.imag()) * toMag;
            magMax = std::max(magMax, mag[static_cast<size_t>(k)]);
        }
        const double thr = std::max(peakFloor, magMax * std::pow(10.0, -peakRelDb / 20.0));

        peaks.clear();
        const int guard = guardBins * pad;
        for (int k = std::max(minBin, guard); k < K - guard - 1; ++k)
        {
            const float m = mag[static_cast<size_t>(k)];
            if (m <= thr)
                continue;
            bool top = true;
            for (int g = -guard; g <= guard && top; ++g)
                top = m >= mag[static_cast<size_t>(k + g)];
            if (top)
                peaks.push_back(k);
        }
        if (static_cast<int>(peaks.size()) > maxPeaks)
        {
            std::nth_element(peaks.begin(), peaks.begin() + maxPeaks, peaks.end(),
                             [this](int a, int b) { return mag[static_cast<size_t>(a)] > mag[static_cast<size_t>(b)]; });
            peaks.resize(maxPeaks);
            std::sort(peaks.begin(), peaks.end());
        }

        if (! peaks.empty())
            updateTracks(e, r);

        if (hopIndex % strideN == 0)
            std::copy(mag.begin(), mag.end(), hist[static_cast<size_t>((hopIndex / strideN) % histLen)].begin());
        std::swap(prev, cur);
    }

    // to[k] += amp cos(phase + om (k + 1)) for the next 2 steps, by the recursion cos((k+1)w) = 2 cos w cos(kw) - cos((k-1)w)
    void addCosines(double* to, double amp, double phase, double om) const
    {
        const double c = 2.0 * std::cos(om);
        double before = amp * std::cos(phase), now = amp * std::cos(phase + om);
        for (int k = 0; k < 2 * H; ++k)
        {
            to[k] += now;
            const double after = c * now - before;
            before = now;
            now = after;
        }
    }

    // The window's response to a partial `u` bins away from the bin centre (X[k] = W(u) c for one partial alone)
    std::complex<double> W(double u) const
    {
        return asum * responseAt(u) * std::polar(1.0, twoPi * u * n0 / NF);
    }

    // Frequency of each peak from the phase change since the last step, and its complex amplitude (phase referred
    // to frame sample 0). The reference reads each peak's amplitude from its own bin; but a partial's window
    // response reaches the bins of partials a few bins away (41 Hz in a low power chord), which made held chords
    // wobble. Here all amplitudes are fitted together: X[k_i] = sum over j of W(f_j - k_i) c_j.
    void fitPeaks()
    {
        fits.clear();
        leaks.clear();
        for (int pk : peaks)
        {
            const auto b = static_cast<size_t>(pk);
            const std::complex<double> X = cur[b];
            const std::complex<double> Xp = prev[b];
            const double expect = twoPi * pk * H / NF;
            double om;
            if (std::abs(Xp) > 1e-12)
            {
                const double dphi = std::arg(X * std::conj(Xp));
                om = (expect + princarg(dphi - expect)) / H;
            }
            else
                om = twoPi * pk / NF;
            const std::complex<double> self = W(om * NF / twoPi - pk);
            fits.push_back({ om, X / self, self, 0, 0 });
        }
        const int P = static_cast<int>(fits.size());
        for (int i = 0; i < P; ++i)
        {
            auto& f = fits[static_cast<size_t>(i)];
            f.first = static_cast<int>(leaks.size());
            for (int j = 0; j < P; ++j)
            {
                const double u = fits[static_cast<size_t>(j)].om * NF / twoPi - peaks[static_cast<size_t>(i)];
                if (j != i && std::abs(u) < uRange - 1.0 && leaks.size() < leaks.capacity())
                    leaks.emplace_back(j, W(u));
            }
            f.count = static_cast<int>(leaks.size()) - f.first;
        }
        for (int round = 0; round < fitRounds; ++round)
            for (int i = 0; i < P; ++i)
            {
                auto& f = fits[static_cast<size_t>(i)];
                std::complex<double> x = cur[static_cast<size_t>(peaks[static_cast<size_t>(i)])];
                for (int l = f.first; l < f.first + f.count; ++l)
                    x -= leaks[static_cast<size_t>(l)].second * fits[static_cast<size_t>(leaks[static_cast<size_t>(l)].first)].c;
                f.c = x / f.self;
            }
    }

    void updateTracks(int64_t e, double r)
    {
        fitPeaks();
        const int T = static_cast<int>(tracks.size());
        used.assign(static_cast<size_t>(T), 0);
        next.clear();
        const bool jumped = vs.jumpCount != lastJump;
        lastJump = vs.jumpCount;
        bool moving = false;
        std::fill(mo.begin(), mo.end(), 0.0);
        std::fill(ms.begin(), ms.end(), 0.0);

        for (size_t i = 0; i < peaks.size(); ++i)
        {
            const int pk = peaks[i];
            const auto b = static_cast<size_t>(pk);
            const double om = fits[i].om;
            const std::complex<double> c = fits[i].c;
            const double lnA = std::log(2.0 * std::abs(c) + 1e-12);
            const double thNew = -om * (vs.d + r - 1.0);   // same delay as the residual path, now

            Track t { om, thNew, 0.0, lnA, om, 0 };
            if (T > 0)
            {
                const auto it = std::lower_bound(tracks.begin(), tracks.end(), om, [](const Track& a, double v) { return a.om < v; });
                const int jj = static_cast<int>(it - tracks.begin());
                const int j1 = std::clamp(jj, 0, T - 1), j0 = std::clamp(jj - 1, 0, T - 1);
                const int p = std::abs(tracks[static_cast<size_t>(j1)].om - om) < std::abs(tracks[static_cast<size_t>(j0)].om - om) ? j1 : j0;
                const Track& o = tracks[static_cast<size_t>(p)];
                if (std::abs(o.om - om) < tol)
                {
                    t.th = o.th + (r - 1.0) * 0.5 * (o.om + om) * H;
                    t.mk = o.mk;
                    t.sl = o.sl;
                    t.os = o.os;
                    used[static_cast<size_t>(p)] = 1;
                }
            }


            // is the frequency steady? A drifting partial (vibrato, bend, a re-picked string) cannot be predicted
            // `lag` samples ahead.
            t.os += aSlowTrack * (om - t.os);
            const double phErr = 0.5 * std::abs(om - t.os) / tauS * lag * lag;
            const double steady = std::clamp(1.0 - phErr / predPhaseTol, 0.0, 1.0);

            // tonal mask: steady over time (median of the history) against its neighbours (median across bins)
            for (int h = 0; h < histLen; ++h)
            {
                const auto& row = hist[static_cast<size_t>(h)];
                tmp[h] = std::max({ row[b - static_cast<size_t>(pad)], row[b], row[b + static_cast<size_t>(pad)] });
            }
            std::nth_element(tmp, tmp + histLen / 2, tmp + histLen);
            const double ht = tmp[histLen / 2];
            const int vh = vertHalf * pad;
            for (int v = -vh; v <= vh; ++v)
                tmp[v + vh] = mag[static_cast<size_t>(std::clamp(pk + v, 0, K - 1))];
            std::nth_element(tmp, tmp + vh, tmp + 2 * vh + 1);
            const double vf = tmp[vh];
            const double rs = ht * ht / (ht * ht + vf * vf + 1e-30);
            const double sr = std::sin(0.5 * pi * std::clamp((rs - betaLo) / (betaHi - betaLo), 0.0, 1.0));
            const double raw = period > 0.0 ? 0.0 : sr * sr * steady;
            t.mk += (raw > t.mk ? aUp : aDn) * (raw - t.mk);
            if (jumped && t.mk < 0.5)
                t.th = thNew;
            t.th = princarg(t.th);

            // the measurement is `lag` samples old: follow the decay to now
            t.sl += aSlowTrack * (lnA - t.sl);
            const double gain = std::exp(std::clamp((lnA - t.sl) * (lag / tauS), -0.7, 0.2));
            const double amp = t.mk * 2.0 * std::abs(c) * gain;
            if (amp > 0.0)
            {
                // Phase at sample e. The measured phase is good at the window's centre (n0); from there to now the
                // reference turned it with the frequency of this one step, which a partial a few bins away makes
                // swing back and forth (by 0.2 Hz at 41 Hz apart, times 60 ms). The smoothed frequency (20 ms) is
                // used for that stretch: held chords wobble about half as much.
                const double omP = t.os;
                const double phNow = std::arg(c) + om * n0 + omP * lag;
                addCosines(mo.data(), amp, phNow, omP);
                if (r * om < 0.9 * pi)   // a shifted partial above 0.45 fs would fold back
                {
                    addCosines(ms.data(), amp, phNow + t.th, r * omP);
                }
            }
            if (t.mk > 0.2 && t.mk < 0.8 && mag[b] > 3e-3)
                moving = true;
            next.push_back(t);
        }

        for (int k = 0; k < 2 * H; ++k)
        {
            const auto idx = static_cast<size_t>((e + 1 + k) & modelMask);
            modelO[idx] += static_cast<float>(fade[static_cast<size_t>(k)] * mo[static_cast<size_t>(k)]);
            modelS[idx] += static_cast<float>(fade[static_cast<size_t>(k)] * ms[static_cast<size_t>(k)]);
        }

        // tracks not seen this time live on for a few steps
        for (int p = 0; p < T; ++p)
        {
            const Track& o = tracks[static_cast<size_t>(p)];
            if (used[static_cast<size_t>(p)] || o.ms >= missedN || next.size() >= next.capacity())
                continue;
            Track g = o;
            g.th = princarg(o.th + (r - 1.0) * o.om * H);
            g.mk = o.mk * 0.9;
            g.ms = o.ms + 1;
            next.push_back(g);
        }
        std::sort(next.begin(), next.end(), [](const Track& a, const Track& b) { return a.om < b.om; });
        std::swap(tracks, next);
        vs.dmaxEff = vs.dMaxS * (moving ? 1.5 : 1.0);
    }
};

LiveEngine::LiveEngine(Kind kind) : impl(std::make_unique<Impl>(kind)) {}
LiveEngine::~LiveEngine() = default;

void LiveEngine::prepare(double sampleRate, int, int numChannels)
{
    if (numChannels <= 0 || sampleRate <= 0.0)
        return;
    impl->prepare(sampleRate, numChannels);
    impl->reset();
}

void LiveEngine::setRatio(double ratio)
{
    impl->targetRatio = ratio;
}

int LiveEngine::latencySamples() const
{
    return impl->vs.restS + (impl->targetRatio > 1.0 ? impl->vs.rUpS : 0);
}

void LiveEngine::process(const float* const* in, float* const* out, int numSamples)
{
    if (! impl->configured)
        return;
    impl->process(in, out, numSamples);
}

void LiveEngine::reset()
{
    if (impl->configured)   // hosts may call this before the first prepare
        impl->reset();
}

int LiveEngine::jumpCount() const
{
    return impl->vs.jumpCount;
}

} // namespace tp
