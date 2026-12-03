#include "tp/OfflineEngine.h"

#include "Varispeed.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <limits>
#include <numeric>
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

namespace
{
using cd = std::complex<double>;
constexpr double pi = 3.14159265358979323846;
constexpr double twoPi = 2.0 * pi;
constexpr double inf = std::numeric_limits<double>::infinity();

// Params in reference/tp_ref.py that the offline engine uses
constexpr double peakFloor = 1e-4;
constexpr double peakRelDb = 70.0;
constexpr double minFreq = 30.0;
constexpr double matchBins = 1.5;
constexpr int maxPeaks = 150;

// Offline in reference/tp_offline.py. Sizes in samples are for 48 kHz.
constexpr int padF = 4;              // zero padding of the tracking FFT
constexpr int rounds = 5;
constexpr double mu = 0.8;           // step size of each fit update
constexpr double minLen = 0.03;      // shortest track kept (seconds)
constexpr double winPeriods = 3.0;   // fit window = this many periods of the gap to the nearest partial
constexpr int joinAfter = 2;         // after this many rounds, drop cuts a partial rings through
constexpr double joinFit = 0.15;
constexpr double minMass = 0.1;      // a fit frame needs this share of its window inside its stretch
constexpr int pencilMax = 3;
constexpr int pencilMinFrames = 24;
constexpr double pencilFit = 0.1;
constexpr int maxMiss = 3;

double princarg(double x)
{
    return x - twoPi * std::floor((x + pi) / twoPi);
}

double pyMod(double a, double b)
{
    const double m = std::fmod(a, b);
    return m < 0.0 ? m + b : m;
}

// np.unwrap
std::vector<double> unwrap(const std::vector<double>& p)
{
    std::vector<double> out(p);
    double corr = 0.0;
    for (size_t i = 1; i < p.size(); ++i)
    {
        const double d = p[i] - p[i - 1];
        double dd = pyMod(d + pi, twoPi) - pi;
        if (dd == -pi && d > 0.0)
            dd = pi;
        if (std::abs(d) >= pi)
            corr += dd - d;
        out[i] = p[i] + corr;
    }
    return out;
}

double median(std::vector<double> v)
{
    const size_t n = v.size();
    std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(n / 2), v.end());
    const double hi = v[n / 2];
    if (n % 2)
        return hi;
    return 0.5 * (hi + *std::max_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(n / 2)));
}

// np.convolve(x, ones(len) / len, "same") for len <= x.size(): the mean of x[i - len/2 ... i + (len-1)/2 - ...]
std::vector<double> movingMean(const std::vector<double>& x, int len)
{
    const int n = static_cast<int>(x.size());
    const int off = (len - 1) / 2;
    std::vector<double> cs(static_cast<size_t>(n) + 1, 0.0), out(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i)
        cs[static_cast<size_t>(i) + 1] = cs[static_cast<size_t>(i)] + x[static_cast<size_t>(i)];
    for (int i = 0; i < n; ++i)
    {
        // full[k] sums x[k - len + 1 ... k]; same[i] = full[i + off]
        const int k = i + off;
        const int a = std::max(0, k - len + 1), b = std::min(n - 1, k);
        out[static_cast<size_t>(i)] = b >= a ? (cs[static_cast<size_t>(b) + 1] - cs[static_cast<size_t>(a)]) / len : 0.0;
    }
    return out;
}

// ---------------------------------------------------------------- picks and mutes

// Picks by spectral flux: new energy showing up in any frequency band (finds a new pick while the note before rings).
std::vector<int> detectAttacks(const std::vector<double>& x, double fs, int win, int hop)
{
    const int lag = 4;
    const int n = static_cast<int>(x.size());
    if (n < win + hop)
        return {};
    const int frames = (n - win) / hop + 1;
    const int bins = win / 2 + 1;
    std::vector<double> w(static_cast<size_t>(win)), frame(static_cast<size_t>(win));
    for (int i = 0; i < win; ++i)
        w[static_cast<size_t>(i)] = 0.5 - 0.5 * std::cos(twoPi * i / (win - 1));   // np.hanning
    signalsmith::linear::RealFFT<double> fft(static_cast<size_t>(win));
    std::vector<cd> spec(static_cast<size_t>(win / 2));
    std::vector<std::vector<double>> mags(lag + 1, std::vector<double>(static_cast<size_t>(bins)));
    std::vector<double> flux(static_cast<size_t>(frames), 0.0);
    for (int f = 0; f < frames; ++f)
    {
        for (int i = 0; i < win; ++i)
            frame[static_cast<size_t>(i)] = x[static_cast<size_t>(f * hop + i)] * w[static_cast<size_t>(i)];
        fft.fft(frame.data(), spec.data());
        auto& m = mags[static_cast<size_t>(f % (lag + 1))];
        m[0] = std::log1p(100.0 * std::abs(spec[0].real()));
        m[static_cast<size_t>(bins - 1)] = std::log1p(100.0 * std::abs(spec[0].imag()));
        for (int k = 1; k < bins - 1; ++k)
            m[static_cast<size_t>(k)] = std::log1p(100.0 * std::abs(spec[static_cast<size_t>(k)]));
        if (f >= lag)
        {
            const auto& old = mags[static_cast<size_t>((f - lag) % (lag + 1))];
            double sum = 0.0;
            for (int k = 0; k < bins; ++k)
                sum += std::max(m[static_cast<size_t>(k)] - old[static_cast<size_t>(k)], 0.0);
            flux[static_cast<size_t>(f)] = sum / bins;
        }
    }
    const int half = static_cast<int>(0.1 * fs / hop);
    const int near = static_cast<int>(0.010 * fs / hop);
    const double floor = 0.03 * *std::max_element(flux.begin(), flux.end());
    std::vector<int> out;
    std::vector<double> part;
    for (int f = 0; f < frames; ++f)
    {
        const int a = std::max(0, f - half), b = std::min(frames, f + half + 1);
        part.assign(flux.begin() + a, flux.begin() + b);
        if (flux[static_cast<size_t>(f)] < 2.5 * median(part) + floor)
            continue;
        const int c = std::max(0, f - near), d = std::min(frames, f + near + 1);
        if (flux[static_cast<size_t>(f)] < *std::max_element(flux.begin() + c, flux.begin() + d))
            continue;
        out.push_back(f * hop + win / 2 + hop);
    }
    return out;
}

// Exact start of an attack near t: the last moment before t where the level is still down at its lowest.
int attackStart(const std::vector<double>& x, int t, double k)
{
    const int n = static_cast<int>(x.size());
    const int back = static_cast<int>(std::lround(300 * k)), ahead = static_cast<int>(std::lround(200 * k));
    const int len = static_cast<int>(std::lround(48 * k));
    const int a = std::max(0, t - back), b = std::min(n, t + ahead);
    std::vector<double> sq(static_cast<size_t>(std::max(b - a, 0)));
    for (int i = a; i < b; ++i)
        sq[static_cast<size_t>(i - a)] = x[static_cast<size_t>(i)] * x[static_cast<size_t>(i)];
    if (static_cast<int>(sq.size()) < len)
        return std::max(0, a);
    const auto env = movingMean(sq, len);
    const int split = std::min(t - a, static_cast<int>(env.size()) - 1);
    const double lowest = *std::min_element(env.begin(), env.begin() + split + 1);
    const double level = lowest + 0.01 * (*std::max_element(env.begin() + split, env.end()) - lowest);
    int low = 0;
    for (int i = 0; i <= split; ++i)
        if (env[static_cast<size_t>(i)] <= level)
            low = i;
    return std::max(0, a + low - len / 2);   // a little early is harmless, late is not
}

// Sudden ends (strings muted by hand): the power falls under 3 % of what it was 20 ms earlier.
std::vector<int> detectStops(const std::vector<double>& x, double fs, double k)
{
    const int win = static_cast<int>(0.020 * fs), hop = static_cast<int>(0.005 * fs), back = 8;
    const int n = static_cast<int>(x.size());
    std::vector<double> cs(static_cast<size_t>(n) + 1, 0.0);
    for (int i = 0; i < n; ++i)
        cs[static_cast<size_t>(i) + 1] = cs[static_cast<size_t>(i)] + x[static_cast<size_t>(i)] * x[static_cast<size_t>(i)];
    std::vector<int> ends;
    for (int e = win; e < n; e += hop)
        ends.push_back(e);
    std::vector<double> pw(ends.size());
    for (size_t i = 0; i < ends.size(); ++i)
        pw[i] = (cs[static_cast<size_t>(ends[i])] - cs[static_cast<size_t>(ends[i] - win)]) / win;
    const int len = static_cast<int>(std::lround(64 * k));
    std::vector<int> out;
    int hold = 0;
    for (size_t i = back; i < ends.size(); ++i)
    {
        if (hold > 0)
            --hold;
        else if (pw[i - back] > 1e-5 && pw[i] < 0.03 * pw[i - back])
        {
            const int a = ends[i - back] - win / 2;
            std::vector<double> sq(static_cast<size_t>(ends[i] - a));
            for (int j = a; j < ends[i]; ++j)
                sq[static_cast<size_t>(j - a)] = x[static_cast<size_t>(j)] * x[static_cast<size_t>(j)];
            const auto env = movingMean(sq, len);
            int up = -1;
            for (size_t j = 0; j < env.size(); ++j)
                if (env[j] >= 0.1 * pw[i - back])
                    up = static_cast<int>(j);
            out.push_back(a + (up >= 0 ? up + 1 : 0));
            hold = 12;
        }
    }
    return out;
}

// ---------------------------------------------------------------- matrix pencil

struct Pencil
{
    std::vector<cd> lam, a;
    double err = 0.0;
};

// Roots of a monic polynomial x^m + c[m-1] x^(m-1) + ... + c[0] (m <= 3), Durand-Kerner.
std::vector<cd> roots(const std::vector<cd>& c)
{
    const size_t m = c.size();
    std::vector<cd> r(m);
    for (size_t i = 0; i < m; ++i)
        r[i] = std::pow(cd(0.4, 0.9), static_cast<double>(i));
    auto p = [&c, m](cd x)
    {
        cd v = 1.0;
        for (size_t i = m; i-- > 0;)
            v = v * x + c[i];
        return v;
    };
    for (int it = 0; it < 500; ++it)
    {
        double change = 0.0;
        for (size_t i = 0; i < m; ++i)
        {
            cd den = 1.0;
            for (size_t j = 0; j < m; ++j)
                if (j != i)
                    den *= r[i] - r[j];
            const cd step = p(r[i]) / (std::abs(den) > 1e-300 ? den : cd(1e-300));
            r[i] -= step;
            change = std::max(change, std::abs(step));
        }
        if (change < 1e-15)
            break;
    }
    return r;
}

// Fit z[k] = sum_m a_m lam_m^k (matrix pencil method). As Offline._pencil.
Pencil pencil(const std::vector<cd>& z, int order)
{
    const int L = static_cast<int>(z.size());
    const int P = std::min(L / 2, 64);
    const int rows = L - P, cols = P + 1;
    // The row space of the window matrix Y (rows z[i ... i+P]) holds [1, lam, lam^2, ...]. Its top `order` right
    // singular vectors (rows of vh) are found as eigenvectors of conj(Y^H Y), by subspace iteration.
    std::vector<cd> H(static_cast<size_t>(cols * cols));
    for (int a = 0; a < cols; ++a)
        for (int b = a; b < cols; ++b)
        {
            cd s = 0.0;
            for (int i = 0; i < rows; ++i)
                s += z[static_cast<size_t>(i + a)] * std::conj(z[static_cast<size_t>(i + b)]);
            H[static_cast<size_t>(a * cols + b)] = s;
            H[static_cast<size_t>(b * cols + a)] = std::conj(s);
        }
    std::vector<cd> Q(static_cast<size_t>(cols * order)), Z(Q.size());
    for (int c = 0; c < order; ++c)
        for (int a = 0; a < cols; ++a)
            Q[static_cast<size_t>(a * order + c)] = std::polar(1.0, 0.7 * a * (c + 1) + 0.3 * c * c);
    auto orthonormalise = [&](std::vector<cd>& M)
    {
        for (int c = 0; c < order; ++c)
        {
            for (int p = 0; p < c; ++p)
            {
                cd d = 0.0;
                for (int a = 0; a < cols; ++a)
                    d += std::conj(M[static_cast<size_t>(a * order + p)]) * M[static_cast<size_t>(a * order + c)];
                for (int a = 0; a < cols; ++a)
                    M[static_cast<size_t>(a * order + c)] -= d * M[static_cast<size_t>(a * order + p)];
            }
            double nrm = 0.0;
            for (int a = 0; a < cols; ++a)
                nrm += std::norm(M[static_cast<size_t>(a * order + c)]);
            nrm = std::sqrt(nrm) + 1e-300;
            for (int a = 0; a < cols; ++a)
                M[static_cast<size_t>(a * order + c)] /= nrm;
        }
    };
    orthonormalise(Q);
    double lastTrace = -1.0;
    for (int it = 0; it < 400; ++it)
    {
        for (int a = 0; a < cols; ++a)
            for (int c = 0; c < order; ++c)
            {
                cd s = 0.0;
                for (int b = 0; b < cols; ++b)
                    s += H[static_cast<size_t>(a * cols + b)] * Q[static_cast<size_t>(b * order + c)];
                Z[static_cast<size_t>(a * order + c)] = s;
            }
        double trace = 0.0;   // sum of the Rayleigh quotients: stops growing once the subspace is found
        for (int c = 0; c < order; ++c)
            for (int a = 0; a < cols; ++a)
                trace += (std::conj(Q[static_cast<size_t>(a * order + c)]) * Z[static_cast<size_t>(a * order + c)]).real();
        orthonormalise(Z);
        std::swap(Q, Z);
        if (it > 3 && std::abs(trace - lastTrace) <= 1e-13 * std::abs(trace))
            break;
        lastTrace = trace;
    }
    // M = pinv(V[:-1]) V[1:], an order x order matrix whose eigenvalues are the lams
    const int m = order;
    std::vector<cd> G(static_cast<size_t>(m * m)), B(static_cast<size_t>(m * m));
    for (int i = 0; i < m; ++i)
        for (int j = 0; j < m; ++j)
        {
            cd g = 0.0, h = 0.0;
            for (int a = 0; a < cols - 1; ++a)
            {
                g += std::conj(Q[static_cast<size_t>(a * m + i)]) * Q[static_cast<size_t>(a * m + j)];
                h += std::conj(Q[static_cast<size_t>(a * m + i)]) * Q[static_cast<size_t>((a + 1) * m + j)];
            }
            G[static_cast<size_t>(i * m + j)] = g;
            B[static_cast<size_t>(i * m + j)] = h;
        }
    // solve G M = B (Gauss-Jordan with pivoting)
    for (int c = 0; c < m; ++c)
    {
        int piv = c;
        for (int i = c + 1; i < m; ++i)
            if (std::abs(G[static_cast<size_t>(i * m + c)]) > std::abs(G[static_cast<size_t>(piv * m + c)]))
                piv = i;
        for (int j = 0; j < m; ++j)
        {
            std::swap(G[static_cast<size_t>(c * m + j)], G[static_cast<size_t>(piv * m + j)]);
            std::swap(B[static_cast<size_t>(c * m + j)], B[static_cast<size_t>(piv * m + j)]);
        }
        const cd d = G[static_cast<size_t>(c * m + c)];
        if (std::abs(d) < 1e-300)
            continue;
        for (int i = 0; i < m; ++i)
        {
            if (i == c)
                continue;
            const cd f = G[static_cast<size_t>(i * m + c)] / d;
            for (int j = 0; j < m; ++j)
            {
                G[static_cast<size_t>(i * m + j)] -= f * G[static_cast<size_t>(c * m + j)];
                B[static_cast<size_t>(i * m + j)] -= f * B[static_cast<size_t>(c * m + j)];
            }
        }
        for (int j = 0; j < m; ++j)
        {
            B[static_cast<size_t>(c * m + j)] /= d;
            G[static_cast<size_t>(c * m + j)] /= d;
        }
    }
    Pencil out;
    if (m == 1)
        out.lam = { B[0] };
    else if (m == 2)
        out.lam = roots({ B[0] * B[3] - B[1] * B[2], -(B[0] + B[3]) });
    else
    {
        const cd tr = B[0] + B[4] + B[8];
        const cd minors = B[0] * B[4] - B[1] * B[3] + B[0] * B[8] - B[2] * B[6] + B[4] * B[8] - B[5] * B[7];
        const cd det = B[0] * (B[4] * B[8] - B[5] * B[7]) - B[1] * (B[3] * B[8] - B[5] * B[6]) + B[2] * (B[3] * B[7] - B[4] * B[6]);
        out.lam = roots({ -det, minors, -tr });
    }
    for (auto& l : out.lam)
        l /= std::max(std::abs(l), 1.0);   // a partial may not grow

    // least squares a for z = vand a (modified Gram-Schmidt QR on the Vandermonde columns)
    std::vector<std::vector<cd>> V(static_cast<size_t>(m), std::vector<cd>(static_cast<size_t>(L)));
    for (int c = 0; c < m; ++c)
    {
        cd p = 1.0;
        for (int k = 0; k < L; ++k, p *= out.lam[static_cast<size_t>(c)])
            V[static_cast<size_t>(c)][static_cast<size_t>(k)] = p;
    }
    std::vector<std::vector<cd>> Qm = V;
    std::vector<cd> R(static_cast<size_t>(m * m), 0.0);
    for (int c = 0; c < m; ++c)
    {
        for (int p = 0; p < c; ++p)
        {
            cd d = 0.0;
            for (int k = 0; k < L; ++k)
                d += std::conj(Qm[static_cast<size_t>(p)][static_cast<size_t>(k)]) * Qm[static_cast<size_t>(c)][static_cast<size_t>(k)];
            R[static_cast<size_t>(p * m + c)] = d;
            for (int k = 0; k < L; ++k)
                Qm[static_cast<size_t>(c)][static_cast<size_t>(k)] -= d * Qm[static_cast<size_t>(p)][static_cast<size_t>(k)];
        }
        double nrm = 0.0;
        for (int k = 0; k < L; ++k)
            nrm += std::norm(Qm[static_cast<size_t>(c)][static_cast<size_t>(k)]);
        nrm = std::sqrt(nrm);
        R[static_cast<size_t>(c * m + c)] = nrm;
        if (nrm > 1e-300)
            for (int k = 0; k < L; ++k)
                Qm[static_cast<size_t>(c)][static_cast<size_t>(k)] /= nrm;
    }
    std::vector<cd> qz(static_cast<size_t>(m), 0.0);
    for (int c = 0; c < m; ++c)
        for (int k = 0; k < L; ++k)
            qz[static_cast<size_t>(c)] += std::conj(Qm[static_cast<size_t>(c)][static_cast<size_t>(k)]) * z[static_cast<size_t>(k)];
    out.a.assign(static_cast<size_t>(m), 0.0);
    for (int c = m; c-- > 0;)
    {
        cd s = qz[static_cast<size_t>(c)];
        for (int j = c + 1; j < m; ++j)
            s -= R[static_cast<size_t>(c * m + j)] * out.a[static_cast<size_t>(j)];
        const cd d = R[static_cast<size_t>(c * m + c)];
        out.a[static_cast<size_t>(c)] = std::abs(d) > 1e-300 ? s / d : cd(0.0);
    }
    double resid = 0.0, norm = 0.0;
    for (int k = 0; k < L; ++k)
    {
        cd fit = 0.0;
        for (int c = 0; c < m; ++c)
            fit += V[static_cast<size_t>(c)][static_cast<size_t>(k)] * out.a[static_cast<size_t>(c)];
        resid += std::norm(z[static_cast<size_t>(k)] - fit);
        norm += std::norm(z[static_cast<size_t>(k)]);
    }
    out.err = std::sqrt(resid) / (std::sqrt(norm) + 1e-30);
    return out;
}

// ---------------------------------------------------------------- the engine

struct Track
{
    int f0 = 0, nf = 0;              // frames f0 ... f0 + nf - 1 (centred on f * hop)
    std::vector<double> om;
    double peak = 0.0;
    int W = 512;
    std::vector<cd> A;
    std::vector<int> cuts, cuts0;
};

struct Engine
{
    double fs, r, k;
    int N, Ha, PAD, winMin, blend, syncLead, rest;
    const OfflineEngine::Progress& progress;
    std::vector<int> attacks;
    std::vector<int> other;           // picks of another string (see otherStringPicks)

    Engine(double sampleRate, double semitones, const OfflineEngine::Progress& p) : progress(p)
    {
        fs = sampleRate;
        r = std::pow(2.0, semitones / 12.0);
        k = fs / 48000.0;
        const int m = fs < 64000.0 ? 1 : fs < 128000.0 ? 2 : 4;   // the FFT sizes keep their resolution in Hz
        N = 8192 * m;
        Ha = 128 * m;
        PAD = 8192 * m;
        winMin = 512 * m;
        blend = static_cast<int>(std::lround(48 * k));
        syncLead = static_cast<int>(std::lround(192 * k));
        rest = restFor(fs, r);
    }

    static int restFor(double fs, double r)
    {
        const double k = fs / 48000.0;
        // 40 samples of room, so a re-sync can aim below `rest` and drift up to it (see render)
        return detail::varispeed::dMin + static_cast<int>(std::lround(40 * k)) + (r > 1.0 ? static_cast<int>(std::lround(detail::varispeed::rUp * k)) : 0);
    }

    bool tell(double v) const { return ! progress || progress(v); }
    double tf(const Track& t, int j) const { return static_cast<double>((t.f0 + j) * Ha); }
    int tfi(const Track& t, int j) const { return (t.f0 + j) * Ha; }
    static bool has(const std::vector<int>& v, int c) { return std::binary_search(v.begin(), v.end(), c); }

    // np.interp(pos, tf, om): the track's frequency at a sample, held flat outside the track
    double omAt(const Track& t, double pos) const
    {
        const double u = (pos - tf(t, 0)) / Ha;
        if (u <= 0.0)
            return t.om[0];
        if (u >= t.nf - 1)
            return t.om.back();
        const int j = static_cast<int>(u);
        return t.om[static_cast<size_t>(j)] + (u - j) * (t.om[static_cast<size_t>(j) + 1] - t.om[static_cast<size_t>(j)]);
    }

    std::pair<int, int> span(const Track& t, int n) const
    {
        const int lo = std::max(-PAD, tfi(t, 0) - t.W / 2 - Ha);
        const int hi = std::min(n + PAD, tfi(t, t.nf - 1) + t.W / 2 + Ha);
        return { lo, hi };
    }

    std::vector<double> phase(const Track& t, int lo, int hi) const
    {
        std::vector<double> ph(static_cast<size_t>(hi - lo));
        double s = 0.0;
        for (int i = lo; i < hi; ++i)
            ph[static_cast<size_t>(i - lo)] = s += omAt(t, i);
        return ph;
    }

    // exp(-j phase) for [lo, hi), as std::polar(1, -phase(t, lo, hi)) but without a sine and cosine per sample: the
    // frequency is a straight line between two frames, so the turn per sample changes by a fixed factor. Exact at
    // every frame (and at least every hop), so rounding errors cannot build up.
    void rotation(const Track& t, int lo, int hi, std::vector<cd>& rot) const
    {
        rot.resize(static_cast<size_t>(hi - lo));
        double s = 0.0;
        cd turn = 1.0, q = 1.0, dq = 1.0;
        int anchor = lo;
        for (int i = lo; i < hi; ++i)
        {
            const double om = omAt(t, i);
            s += om;
            if (i == anchor)
            {
                const double next = omAt(t, i + 1);
                turn = std::polar(1.0, -s);
                q = std::polar(1.0, -next);
                dq = std::polar(1.0, -(omAt(t, i + 2) - next));
                // the next kink: the next frame time after i + 1 (the slope is the same from i + 1 up to there)
                const int rel = i + 1 - tfi(t, 0);
                const int nextFrame = rel < 0 ? tfi(t, 0) : tfi(t, 0) + (rel / Ha + 1) * Ha;
                anchor = std::min(nextFrame, i + Ha);
                if (anchor <= i + 1)
                    anchor = i + 1;
            }
            else
            {
                turn *= q;
                q *= dq;
            }
            rot[static_cast<size_t>(i - lo)] = turn;
        }
    }

    // Frame values -> one value per sample in [a0, a1). Each stretch between two cuts uses its own frames only; at
    // a cut the curve crosses over in `blend` samples. The curve is zero one hop outside the track.
    std::vector<cd> envelope(const Track& t, const std::vector<cd>& vals, const std::vector<int>& cuts, int a0, int a1) const
    {
        std::vector<cd> out(static_cast<size_t>(a1 - a0), 0.0);
        std::vector<int> bounds { a0 };
        for (int c : cuts)
            if (a0 < c && c < a1)
                bounds.push_back(c);
        bounds.push_back(a1);
        cd last = 0.0;
        for (size_t s = 0; s + 1 < bounds.size(); ++s)
        {
            const int b0 = bounds[s], b1 = bounds[s + 1];
            // frames with tf in [b0, b1)
            int j0 = std::max(0, (b0 - tfi(t, 0) + Ha - 1) / Ha), j1 = j0;
            while (j0 < t.nf && tfi(t, j0) < b0)
                ++j0;
            while (j0 > 0 && tfi(t, j0 - 1) >= b0)
                --j0;
            j1 = j0;
            while (j1 < t.nf && tfi(t, j1) < b1)
                ++j1;
            cd* seg = out.data() + (b0 - a0);
            const int len = b1 - b0;
            if (j1 > j0)
                for (int i = 0; i < len; ++i)
                {
                    const double pos = b0 + i;
                    const double u = (pos - tf(t, j0)) / Ha;
                    if (u <= 0.0)
                        seg[i] = vals[static_cast<size_t>(j0)];
                    else if (u >= j1 - 1 - j0)
                        seg[i] = vals[static_cast<size_t>(j1 - 1)];
                    else
                    {
                        const int j = static_cast<int>(u);
                        const double fr = u - j;
                        const cd v0 = vals[static_cast<size_t>(j0 + j)], v1 = vals[static_cast<size_t>(j0 + j + 1)];
                        seg[i] = { v0.real() + fr * (v1.real() - v0.real()), v0.imag() + fr * (v1.imag() - v0.imag()) };
                    }
                }
            if (s > 0)
            {
                const int kb = std::min(blend, len);
                for (int i = 0; i < kb; ++i)
                {
                    const double u = (i + 1.0) / (kb + 1.0);
                    seg[i] = (1.0 - u) * last + u * seg[i];
                }
            }
            if (len > 0)
                last = seg[len - 1];
        }
        const double t0 = tf(t, 0) - Ha, t1 = tf(t, t.nf - 1) + Ha;
        for (int i = a0; i < a1; ++i)
            out[static_cast<size_t>(i - a0)] *= std::clamp((i - t0) / Ha, 0.0, 1.0) * std::clamp((t1 - i) / Ha, 0.0, 1.0);
        return out;
    }

    // ------------------------------------------------------------ 1. tracks
    std::vector<Track> findTracks(const std::vector<double>& x)
    {
        const int n = static_cast<int>(x.size());
        const int N4 = N * padF, K = N4 / 2 + 1;
        std::vector<double> w(static_cast<size_t>(N));
        double asum = 0.0;
        for (int i = 0; i < N; ++i)
        {
            const double s = std::sin(pi * i / N);
            w[static_cast<size_t>(i)] = s * s;
            asum += s * s;
        }
        const int frames = n / Ha + 1;
        const int minBin = static_cast<int>(std::ceil(minFreq * N4 / fs));
        const int gw = 3 * padF;
        const double tol = matchBins * twoPi / N;
        signalsmith::linear::RealFFT<double> fft(static_cast<size_t>(N4));
        std::vector<double> frame(static_cast<size_t>(N4), 0.0), mag(static_cast<size_t>(K));
        std::vector<cd> spec(static_cast<size_t>(N4 / 2)), X(static_cast<size_t>(K)), Xprev(static_cast<size_t>(K));
        bool havePrev = false;

        struct Live { std::vector<int> fr; std::vector<double> om, mag; double last; int miss; };
        std::vector<Live> active, done, still;
        std::vector<double> fpOm;                // every frame's peaks, for the gaps below
        std::vector<float> fpMag;
        std::vector<int64_t> fpStart { 0 };
        std::vector<int> pk;
        std::vector<double> om;

        for (int f = 0; f < frames; ++f)
        {
            for (int i = 0; i < N; ++i)   // centred on sample f * Ha
            {
                const int at = f * Ha + i - N / 2;
                frame[static_cast<size_t>(i)] = at >= 0 && at < n ? x[static_cast<size_t>(at)] * w[static_cast<size_t>(i)] : 0.0;
            }
            fft.fft(frame.data(), spec.data());
            X[0] = spec[0].real();
            X[static_cast<size_t>(K - 1)] = spec[0].imag();
            for (int b = 1; b < K - 1; ++b)
                X[static_cast<size_t>(b)] = spec[static_cast<size_t>(b)];
            double mmax = 0.0;
            for (int b = 0; b < K; ++b)
                mmax = std::max(mmax, mag[static_cast<size_t>(b)] = std::abs(X[static_cast<size_t>(b)]) * 2.0 / asum);
            const double thr = std::max(peakFloor, mmax * std::pow(10.0, -peakRelDb / 20.0));
            pk.clear();
            for (int b = minBin; b < K - gw - 1; ++b)
            {
                const double v = mag[static_cast<size_t>(b)];
                if (v <= thr)
                    continue;
                bool top = true;
                for (int g = -gw; g <= gw && top; ++g)
                    top = b + g < 0 || b + g >= K || v >= mag[static_cast<size_t>(b + g)];
                if (top)
                    pk.push_back(b);
            }
            if (static_cast<int>(pk.size()) > maxPeaks)
            {
                std::stable_sort(pk.begin(), pk.end(), [&mag](int a, int b) { return mag[static_cast<size_t>(a)] < mag[static_cast<size_t>(b)]; });
                pk.erase(pk.begin(), pk.end() - maxPeaks);
                std::sort(pk.begin(), pk.end());
            }
            om.resize(pk.size());
            for (size_t i = 0; i < pk.size(); ++i)
            {
                const int b = pk[i];
                if (havePrev)
                {
                    const double expect = twoPi * b * Ha / N4;
                    const double dphi = std::arg(X[static_cast<size_t>(b)] * std::conj(Xprev[static_cast<size_t>(b)]));
                    om[i] = (expect + princarg(dphi - expect)) / Ha;
                }
                else
                    om[i] = twoPi * b / N4;
            }
            std::swap(X, Xprev);
            havePrev = true;
            for (size_t i = 0; i < pk.size(); ++i)
            {
                fpOm.push_back(om[i]);
                fpMag.push_back(static_cast<float>(mag[static_cast<size_t>(pk[i])]));
            }
            fpStart.push_back(static_cast<int64_t>(fpOm.size()));

            // link peaks to the nearest live track; each track takes one peak at most
            std::vector<int> claimed(active.size(), -1);
            std::vector<char> taken(pk.size(), 0);
            if (! active.empty() && ! pk.empty())
            {
                std::vector<int> order(active.size());
                std::iota(order.begin(), order.end(), 0);
                std::stable_sort(order.begin(), order.end(), [&active](int a, int b) { return active[static_cast<size_t>(a)].last < active[static_cast<size_t>(b)].last; });
                std::vector<double> ls(order.size());
                for (size_t i = 0; i < order.size(); ++i)
                    ls[i] = active[static_cast<size_t>(order[i])].last;
                const int L = static_cast<int>(ls.size());
                std::vector<int> pick(pk.size());
                std::vector<double> dist(pk.size());
                for (size_t i = 0; i < pk.size(); ++i)
                {
                    const int jj = static_cast<int>(std::lower_bound(ls.begin(), ls.end(), om[i]) - ls.begin());
                    const int j1 = std::clamp(jj, 0, L - 1), j0 = std::clamp(jj - 1, 0, L - 1);
                    pick[i] = std::abs(ls[static_cast<size_t>(j1)] - om[i]) < std::abs(ls[static_cast<size_t>(j0)] - om[i]) ? j1 : j0;
                    dist[i] = std::abs(ls[static_cast<size_t>(pick[i])] - om[i]);
                }
                std::vector<int> byDist(pk.size());
                std::iota(byDist.begin(), byDist.end(), 0);
                std::stable_sort(byDist.begin(), byDist.end(), [&dist](int a, int b) { return dist[static_cast<size_t>(a)] < dist[static_cast<size_t>(b)]; });
                for (int i : byDist)
                {
                    if (dist[static_cast<size_t>(i)] >= tol)
                        break;
                    const int ti = order[static_cast<size_t>(pick[static_cast<size_t>(i)])];
                    if (claimed[static_cast<size_t>(ti)] < 0)
                    {
                        claimed[static_cast<size_t>(ti)] = i;
                        taken[static_cast<size_t>(i)] = 1;
                    }
                }
            }
            still.clear();
            for (size_t ti = 0; ti < active.size(); ++ti)
            {
                auto& t = active[ti];
                if (claimed[ti] >= 0)
                {
                    const auto i = static_cast<size_t>(claimed[ti]);
                    t.fr.push_back(f);
                    t.om.push_back(om[i]);
                    t.mag.push_back(mag[static_cast<size_t>(pk[i])]);
                    t.last = om[i];
                    t.miss = 0;
                }
                else
                    ++t.miss;
                (t.miss <= maxMiss ? still : done).push_back(std::move(t));
            }
            std::swap(active, still);
            for (size_t i = 0; i < pk.size(); ++i)
                if (! taken[i])
                    active.push_back({ { f }, { om[i] }, { mag[static_cast<size_t>(pk[i])] }, om[i], 0 });
            if (f % 256 == 0 && ! tell(0.3 * f / frames))
                return {};
        }
        for (auto& t : active)
            done.push_back(std::move(t));

        const int minFrames = static_cast<int>(minLen * fs / Ha);
        std::vector<Track> tracks;
        for (const auto& t : done)
        {
            const double peak = *std::max_element(t.mag.begin(), t.mag.end());
            if (static_cast<int>(t.fr.size()) < minFrames || peak < 3.0 * peakFloor)
                continue;
            Track tr;
            tr.f0 = t.fr.front();
            tr.nf = t.fr.back() - t.fr.front() + 1;
            tr.om.resize(static_cast<size_t>(tr.nf));
            std::vector<double> mg(static_cast<size_t>(tr.nf));
            size_t q = 0;
            for (int j = 0; j < tr.nf; ++j)   // fill skipped frames
            {
                const int f = tr.f0 + j;
                while (q + 1 < t.fr.size() && t.fr[q + 1] <= f)
                    ++q;
                if (t.fr[q] == f || q + 1 >= t.fr.size())
                {
                    tr.om[static_cast<size_t>(j)] = t.om[q];
                    mg[static_cast<size_t>(j)] = t.mag[q];
                }
                else
                {
                    const double u = static_cast<double>(f - t.fr[q]) / (t.fr[q + 1] - t.fr[q]);
                    tr.om[static_cast<size_t>(j)] = t.om[q] + u * (t.om[q + 1] - t.om[q]);
                    mg[static_cast<size_t>(j)] = t.mag[q] + u * (t.mag[q + 1] - t.mag[q]);
                }
            }
            // Gap to the nearest other partial (or to this partial's own mirror image). Peaks more than 30 dB
            // down are ignored: they are mostly window side lobes.
            std::vector<double> gaps;
            for (int j = 0; j < tr.nf; j += 4)
            {
                const int f = tr.f0 + j;
                const double o = tr.om[static_cast<size_t>(j)], m = mg[static_cast<size_t>(j)];
                double best = inf;
                for (int64_t i = fpStart[static_cast<size_t>(f)]; i < fpStart[static_cast<size_t>(f) + 1]; ++i)
                {
                    const double d = std::abs(fpOm[static_cast<size_t>(i)] - o);
                    if (fpMag[static_cast<size_t>(i)] > 0.03 * m && d > 1e-12)
                        best = std::min(best, d);
                }
                gaps.push_back(best);
            }
            const double gap = std::min(median(gaps), 2.0 * median(tr.om));
            tr.W = static_cast<int>(std::clamp(winPeriods * twoPi / gap, static_cast<double>(winMin), static_cast<double>(N))) / 2 * 2;
            tr.peak = peak;
            tr.A.assign(static_cast<size_t>(tr.nf), 0.0);
            tracks.push_back(std::move(tr));
        }
        std::stable_sort(tracks.begin(), tracks.end(), [](const Track& a, const Track& b) { return a.peak > b.peak; });
        return tracks;
    }

    // ------------------------------------------------------------ 2. fit
    std::vector<cd> flat(const Track& t, const std::vector<int>& idx) const
    {
        // The level curve at frames idx, measured against one fixed frequency instead of the tracked one
        // (a beat makes the tracked frequency wobble).
        std::vector<double> track(static_cast<size_t>(t.nf), 0.0);
        for (int j = 1; j < t.nf; ++j)
            track[static_cast<size_t>(j)] = track[static_cast<size_t>(j) - 1] + 0.5 * (t.om[static_cast<size_t>(j)] + t.om[static_cast<size_t>(j) - 1]) * Ha;
        double omBar = 0.0;
        for (int j : idx)
            omBar += t.om[static_cast<size_t>(j)];
        omBar /= static_cast<double>(idx.size());
        std::vector<cd> z(idx.size());
        const double dev0 = track[static_cast<size_t>(idx[0])];
        for (size_t i = 0; i < idx.size(); ++i)
        {
            const double dev = track[static_cast<size_t>(idx[i])] - omBar * (tf(t, idx[i]) - tf(t, idx[0])) - dev0;
            z[i] = t.A[static_cast<size_t>(idx[i])] * std::polar(1.0, dev);
        }
        return z;
    }

    // Keep a cut only where something happens to this partial (it restarts, stops, or a new partial joins it).
    int join(Track& t, std::vector<double>& ep, int n) const
    {
        const int spanS = static_cast<int>(0.060 * fs);
        std::vector<int> keep;
        for (int c : t.cuts)
        {
            std::vector<int> idx;
            for (int j = 0; j < t.nf; ++j)
                if (tfi(t, j) >= c - spanS && tfi(t, j) < c + spanS && std::abs(t.A[static_cast<size_t>(j)]) > 1e-9)
                    idx.push_back(j);
            int nb = 0;
            double maxAll = 0.0, maxBefore = 0.0;
            for (int j : idx)
            {
                maxAll = std::max(maxAll, std::abs(t.A[static_cast<size_t>(j)]));
                if (tfi(t, j) < c)
                {
                    ++nb;
                    maxBefore = std::max(maxBefore, std::abs(t.A[static_cast<size_t>(j)]));
                }
            }
            if (nb < 4 || static_cast<int>(idx.size()) - nb < 4 || maxBefore < 0.05 * maxAll)
            {
                keep.push_back(c);   // starts here (or too little to tell)
                continue;
            }
            const auto z = flat(t, idx);
            const double err = std::min(pencil(z, 1).err, pencil(z, 2).err);
            if (err >= joinFit)
                keep.push_back(c);
        }
        const int dropped = static_cast<int>(t.cuts.size() - keep.size());
        if (dropped)
        {
            const auto [lo, hi] = span(t, n);
            const int a0 = std::max(lo, tfi(t, 0) - Ha), a1 = std::min(hi, tfi(t, t.nf - 1) + Ha + 1);
            const auto ph = phase(t, lo, hi);
            const auto old = envelope(t, t.A, t.cuts, a0, a1);
            t.cuts = keep;
            const auto now = envelope(t, t.A, t.cuts, a0, a1);
            for (int i = a0; i < a1; ++i)
                ep[static_cast<size_t>(PAD + i)] -= ((now[static_cast<size_t>(i - a0)] - old[static_cast<size_t>(i - a0)]) * std::polar(1.0, ph[static_cast<size_t>(i - lo)])).real();
        }
        return dropped;
    }

    // Fit a complex level curve to every track, in rounds: fit one against what is left of the audio, subtract it.
    std::vector<double> fit(const std::vector<double>& x, std::vector<Track>& tracks)
    {
        const int n = static_cast<int>(x.size());
        std::vector<double> ep(static_cast<size_t>(n + 2 * PAD), 0.0);
        std::copy(x.begin(), x.end(), ep.begin() + PAD);
        std::vector<double> wsum;
        std::vector<cd> seg, delta, rot, ring, p0, p1, p2;
        for (int rnd = 0; rnd < rounds; ++rnd)
        {
            for (size_t ti = 0; ti < tracks.size(); ++ti)
            {
                auto& t = tracks[ti];
                const int W = t.W;
                const auto [lo, hi] = span(t, n);
                rotation(t, lo, hi, rot);
                wsum.assign(static_cast<size_t>(W) + 1, 0.0);
                ring.resize(static_cast<size_t>(W));
                for (int i = 0; i < W; ++i)
                {
                    const double s = std::sin(pi * i / W);
                    wsum[static_cast<size_t>(i) + 1] = wsum[static_cast<size_t>(i)] + s * s;
                    ring[static_cast<size_t>(i)] = std::polar(1.0, twoPi * i / W);
                }
                // The window is sin^2 = 1/2 - (e^(j2pi k/W) + e^(-j2pi k/W)) / 4, so its sum over any piece of the
                // audio comes from three running totals: of the audio, and of the audio turned either way.
                const int len = hi - lo;
                seg.resize(static_cast<size_t>(len));
                p0.resize(static_cast<size_t>(len) + 1);
                p1.resize(static_cast<size_t>(len) + 1);
                p2.resize(static_cast<size_t>(len) + 1);
                p0[0] = p1[0] = p2[0] = 0.0;
                for (int i = 0; i < len; ++i)
                {
                    const cd v = ep[static_cast<size_t>(PAD + lo + i)] * rot[static_cast<size_t>(i)];
                    const cd e = ring[static_cast<size_t>(i % W)];
                    seg[static_cast<size_t>(i)] = v;
                    p0[static_cast<size_t>(i) + 1] = p0[static_cast<size_t>(i)] + v;
                    p1[static_cast<size_t>(i) + 1] = p1[static_cast<size_t>(i)] + v * e;
                    p2[static_cast<size_t>(i) + 1] = p2[static_cast<size_t>(i)] + v * std::conj(e);
                }
                delta.resize(t.A.size());
                for (size_t j = 0; j < t.A.size(); ++j)
                    delta[j] = -t.A[j];   // frames with too little data go to zero
                std::vector<int> bounds { lo };
                bounds.insert(bounds.end(), t.cuts.begin(), t.cuts.end());
                bounds.push_back(hi);
                for (size_t s = 0; s + 1 < bounds.size(); ++s)
                {
                    const int b0 = bounds[s], b1 = bounds[s + 1];
                    for (int j = 0; j < t.nf; ++j)
                    {
                        const int at = tfi(t, j);
                        if (at < b0 || at >= b1)
                            continue;
                        // only the audio between the two cuts counts for this frame
                        const int st = std::clamp(at - W / 2 - lo, 0, hi - lo - W);
                        const int k0 = std::clamp(b0 - lo - st, 0, W), k1 = std::clamp(b1 - lo - st, 0, W);
                        const auto a = static_cast<size_t>(st + k0), b = static_cast<size_t>(st + k1);
                        const cd e = ring[static_cast<size_t>(st % W)];   // e^(j2pi st/W)
                        const cd z = 0.5 * (p0[b] - p0[a]) - 0.25 * (std::conj(e) * (p1[b] - p1[a]) + e * (p2[b] - p2[a]));
                        const double mass = wsum[static_cast<size_t>(k1)] - wsum[static_cast<size_t>(k0)];
                        if (mass > minMass * wsum[static_cast<size_t>(W)])
                            delta[static_cast<size_t>(j)] = mu * 2.0 * z / std::max(mass, 1e-9);
                    }
                }
                for (size_t j = 0; j < t.A.size(); ++j)
                    t.A[j] += delta[j];
                const int a0 = std::max(lo, tfi(t, 0) - Ha), a1 = std::min(hi, tfi(t, t.nf - 1) + Ha + 1);
                const auto env = envelope(t, delta, t.cuts, a0, a1);
                for (int i = a0; i < a1; ++i)
                    ep[static_cast<size_t>(PAD + i)] -= (env[static_cast<size_t>(i - a0)] * std::conj(rot[static_cast<size_t>(i - lo)])).real();
                if (ti % 64 == 0 && ! tell(0.3 + 0.6 * (rnd + static_cast<double>(ti) / tracks.size()) / rounds))
                    return {};
            }
            if (rnd + 1 == joinAfter)
                for (auto& t : tracks)
                    join(t, ep, n);
        }
        return std::vector<double>(ep.begin() + PAD, ep.begin() + PAD + n);
    }

    // ------------------------------------------------------------ 3. render
    // Picks of a string other than the ones that ring: new partials appear, the ringing ones ring on.
    void otherStringPicks(const std::vector<Track>& tracks)
    {
        other.clear();
        for (int c : attacks)
        {
            int fresh = 0, ring = 0, restart = 0;
            for (const auto& t : tracks)
            {
                if (! has(t.cuts0, c))
                    continue;
                double amax = 0.0, before = 0.0, after = 0.0;
                bool anyAfter = false;
                for (int j = 0; j < t.nf; ++j)
                {
                    const double a = std::abs(t.A[static_cast<size_t>(j)]), at = tf(t, j);
                    amax = std::max(amax, a);
                    if (at >= c - 0.040 * fs && at < c - 0.003 * fs)
                        before = std::max(before, a);
                    if (at >= c + 0.003 * fs && at < c + 0.040 * fs)
                    {
                        after = std::max(after, a);
                        anyAfter = true;
                    }
                }
                if (! anyAfter || after < 0.05 * amax)
                    continue;
                if (before < 0.1 * after)
                    ++fresh;
                else if (has(t.cuts, c))
                    ++restart;
                else
                    ++ring;
            }
            if (fresh >= 2 && fresh + ring >= restart)
                other.push_back(c);
        }
    }

    // Level curve for the shifted partial, one complex value per frame. Where it is the sum of a few close
    // partials, each one's frequency offset is scaled on its own, so the beat slows down by r.
    std::vector<cd> shiftedCurve(const Track& t) const
    {
        std::vector<double> ang(static_cast<size_t>(t.nf));
        for (int j = 0; j < t.nf; ++j)
            ang[static_cast<size_t>(j)] = std::arg(t.A[static_cast<size_t>(j)]);
        const auto uw = unwrap(ang);
        std::vector<cd> out(static_cast<size_t>(t.nf));
        for (int j = 0; j < t.nf; ++j)
            out[static_cast<size_t>(j)] = std::polar(std::abs(t.A[static_cast<size_t>(j)]), r * uw[static_cast<size_t>(j)]);
        std::vector<double> track(static_cast<size_t>(t.nf), 0.0);
        for (int j = 1; j < t.nf; ++j)
            track[static_cast<size_t>(j)] = track[static_cast<size_t>(j) - 1] + 0.5 * (t.om[static_cast<size_t>(j)] + t.om[static_cast<size_t>(j) - 1]) * Ha;
        std::vector<double> bounds { -inf };
        for (int c : t.cuts)
            bounds.push_back(c);
        bounds.push_back(inf);
        for (size_t s = 0; s + 1 < bounds.size(); ++s)
        {
            std::vector<int> idx;
            for (int j = 0; j < t.nf; ++j)
                if (tf(t, j) >= bounds[s] && tf(t, j) < bounds[s + 1] && std::abs(t.A[static_cast<size_t>(j)]) > 1e-9)
                    idx.push_back(j);
            if (static_cast<int>(idx.size()) < pencilMinFrames)
                continue;
            double omBar = 0.0;
            for (int j : idx)
                omBar += t.om[static_cast<size_t>(j)];
            omBar /= static_cast<double>(idx.size());
            std::vector<double> dev(idx.size());
            std::vector<cd> z(idx.size());
            for (size_t i = 0; i < idx.size(); ++i)
                dev[i] = track[static_cast<size_t>(idx[i])] - omBar * (tf(t, idx[i]) - tf(t, idx[0]));
            const double d0 = dev[0];
            for (size_t i = 0; i < idx.size(); ++i)
            {
                dev[i] -= d0;
                z[i] = t.A[static_cast<size_t>(idx[i])] * std::polar(1.0, dev[i]);
            }
            const auto p1 = pencil(z, 1);
            if (p1.err < pencilFit)
                continue;   // one partial explains it
            Pencil best;
            bool found = false;
            for (int m = 2; m <= pencilMax && ! found; ++m)
            {
                auto p = pencil(z, m);
                if (p.err < pencilFit && p.err < 0.5 * p1.err)
                {
                    best = std::move(p);
                    found = true;
                }
            }
            if (! found)
                continue;   // not a few decaying sines (vibrato...)
            std::vector<cd> lamS(best.lam.size());
            for (size_t m = 0; m < lamS.size(); ++m)
                lamS[m] = std::polar(std::abs(best.lam[m]), r * std::arg(best.lam[m]));
            std::vector<cd> zs(idx.size(), 0.0);
            for (size_t m = 0; m < lamS.size(); ++m)
            {
                cd p = 1.0;
                for (size_t i = 0; i < idx.size(); ++i, p *= lamS[m])
                    zs[i] += p * best.a[m];
            }
            for (size_t i = 0; i < idx.size(); ++i)
                zs[i] *= std::polar(1.0, -r * dev[i]);   // back to the (shifted) wobbling track
            // keep the phase the plain curve has at the first frame, so the pieces fit together
            const cd turn = std::polar(1.0, std::arg(out[static_cast<size_t>(idx[0])]) - std::arg(zs[0]));
            for (size_t i = 0; i < idx.size(); ++i)
                out[static_cast<size_t>(idx[i])] = zs[i] * turn;
        }
        return out;
    }

    // At another string's pick, a partial that was ringing is the old string (rings on) plus the new one on
    // almost the same frequency; each keeps the phase of its own pick. Writes into sig; false if too little to go on.
    bool ringOn(const Track& t, const std::vector<cd>& env, const std::vector<cd>& envSf, const std::vector<double>& track,
                std::vector<double>& sig, int b0, int b1, int a0, double cPrev) const
    {
        std::vector<int> after;
        int j0 = -1;
        for (int j = 0; j < t.nf; ++j)
        {
            if (tfi(t, j) < b0 - blend)
                j0 = j;
            if (tfi(t, j) >= b0 + blend && tfi(t, j) < b1)
                after.push_back(j);
        }
        if (j0 < 0 || after.size() < 4)
            return false;
        double amax = 0.0;
        std::vector<cd> za(after.size());
        for (size_t i = 0; i < after.size(); ++i)
        {
            za[i] = t.A[static_cast<size_t>(after[i])];
            amax = std::max(amax, std::abs(za[i]));
        }
        const cd Aj0 = t.A[static_cast<size_t>(j0)];
        if (std::abs(Aj0) < 0.1 * amax)
            return false;   // nothing much was ringing
        cd lam = pencil(za, 1).lam[0];   // decay and drift after the pick
        lam /= std::max(std::abs(lam), 1.0);
        if (std::abs(lam) < 0.5)
            return false;   // no steady decay to carry on
        const cd logLam = std::log(lam);
        double amin = inf, pmax = 0.0;
        for (size_t i = 0; i < after.size(); ++i)
        {
            amin = std::min(amin, std::abs(za[i]));
            pmax = std::max(pmax, std::abs(Aj0 * std::exp(logLam * ((tf(t, after[i]) - tf(t, j0)) / Ha))));
        }
        if (amin < 0.5 * pmax)
            return false;   // it did not ring on (muted or restarted)
        const int len = b1 - b0;
        std::vector<double> angNew(static_cast<size_t>(len)), absNew(static_cast<size_t>(len)), part(static_cast<size_t>(len));
        const double C = std::arg(envSf[static_cast<size_t>(j0)]) + cPrev - r * std::arg(Aj0);
        for (int i = 0; i < len; ++i)
        {
            const int pos = b0 + i;
            const double kf = (pos - tf(t, j0)) / Ha;
            const cd old = Aj0 * std::exp(logLam * kf);
            const cd fresh = env[static_cast<size_t>(pos - a0)] - old;
            const double phOld = r * track[static_cast<size_t>(pos - a0)] + r * (std::arg(Aj0) + std::arg(lam) * kf) + C;
            part[static_cast<size_t>(i)] = std::abs(old) * std::cos(phOld);
            angNew[static_cast<size_t>(i)] = std::arg(fresh);
            absNew[static_cast<size_t>(i)] = std::abs(fresh);
        }
        auto psiN = unwrap(angNew);
        for (int i = 0; i < len; ++i)
            psiN[static_cast<size_t>(i)] += track[static_cast<size_t>(b0 + i - a0)];
        const int i1 = std::min(blend + 16, len - 9);
        const double omO = (psiN[static_cast<size_t>(i1 + 8)] - psiN[static_cast<size_t>(i1)]) / 8.0;
        const double cNew = (psiN[static_cast<size_t>(i1)] - omO * i1) - (r * psiN[static_cast<size_t>(i1)] - r * omO * i1);
        for (int i = 0; i < len; ++i)
            sig[static_cast<size_t>(b0 - a0 + i)] = part[static_cast<size_t>(i)] + absNew[static_cast<size_t>(i)] * std::cos(r * psiN[static_cast<size_t>(i)] + cNew);
        return true;
    }

    std::vector<double> render(const std::vector<double>& x, const std::vector<Track>& tracks, const std::vector<double>& residual)
    {
        const int n = static_cast<int>(x.size());

        // residual through the varispeed. Offline, the re-sync can be placed just before each attack, early enough
        // that its crossfade is over when the attack begins; it aims a little off, so the delay is exactly `rest`
        // when the attack arrives and the attack lines up with the tonal part.
        detail::Varispeed vs;
        vs.prepare(fs, 1);
        vs.setRatio(r);
        vs.rest = rest;
        vs.reset();
        std::vector<int> sync;
        for (int a : attacks)
            sync.push_back(std::max(0, a - syncLead));
        std::sort(sync.begin(), sync.end());
        const double aim = rest - (1.0 - r) * (syncLead + rest);
        std::vector<double> dLog(static_cast<size_t>(n), rest), yRes(static_cast<size_t>(n));
        double resEnv = 0.0, tonEnv = 0.0;
        const int block = 32;
        const double aEnv = 1.0 - std::exp(-block / (fs * 0.005));
        size_t oi = 0;
        for (int b = 0; b < n; b += block)
        {
            const int len = std::min(block, n - b);
            double rs = 0.0, ts = 0.0;
            for (int i = b; i < b + len; ++i)
            {
                rs += residual[static_cast<size_t>(i)] * residual[static_cast<size_t>(i)];
                const double ton = x[static_cast<size_t>(i)] - residual[static_cast<size_t>(i)];
                ts += ton * ton;
            }
            resEnv += aEnv * (rs / len - resEnv);
            tonEnv += aEnv * (ts / len - tonEnv);
            std::vector<int> loc;
            while (oi < sync.size() && sync[oi] < b + len)
                loc.push_back(sync[oi++] - b);
            vs.rest = loc.empty() ? static_cast<double>(rest) : aim;
            const bool idle = resEnv < 1e-3 * tonEnv || resEnv < 1e-8;
            for (int i = 0; i < len; ++i)
            {
                const int64_t s = b + i;
                vs.write(0, s, static_cast<float>(residual[static_cast<size_t>(s)]));
                const bool fired = std::find(loc.begin(), loc.end(), i) != loc.end();
                if (fired || i == 0 || vs.untilCheck <= 0)
                    vs.checkpoint(s, fired, idle, len - i);
                dLog[static_cast<size_t>(s)] = vs.d;
                yRes[static_cast<size_t>(s)] = vs.output(0, s);
                vs.advance();
            }
        }
        vs.rest = rest;

        std::vector<double> out(static_cast<size_t>(n + rest + 2 * PAD), 0.0);
        for (size_t ti = 0; ti < tracks.size(); ++ti)
        {
            const auto& t = tracks[ti];
            double amax = 0.0;
            for (const auto& a : t.A)
                amax = std::max(amax, std::abs(a));
            if (amax < 1e-6)
                continue;
            const auto [lo, hi] = span(t, n);
            const int a0 = std::max(lo, tfi(t, 0) - Ha), a1 = std::min(hi, tfi(t, t.nf - 1) + Ha + 1);
            const int len = a1 - a0;
            const auto env = envelope(t, t.A, t.cuts, a0, a1);
            const auto envSf = shiftedCurve(t);
            const auto envS = envelope(t, envSf, t.cuts, a0, a1);
            const auto phAll = phase(t, lo, hi);
            std::vector<double> track(phAll.begin() + (a0 - lo), phAll.begin() + (a1 - lo));
            std::vector<double> amp(static_cast<size_t>(len)), angE(static_cast<size_t>(len)), angS(static_cast<size_t>(len));
            for (int i = 0; i < len; ++i)
            {
                amp[static_cast<size_t>(i)] = std::abs(env[static_cast<size_t>(i)]);
                angE[static_cast<size_t>(i)] = std::arg(env[static_cast<size_t>(i)]);
                angS[static_cast<size_t>(i)] = std::arg(envS[static_cast<size_t>(i)]);
            }
            // total phase = frequency track + phase of the fitted curve (this carries vibrato detail)
            auto psi = unwrap(angE), psiS = unwrap(angS);
            for (int i = 0; i < len; ++i)
            {
                psi[static_cast<size_t>(i)] += track[static_cast<size_t>(i)];
                psiS[static_cast<size_t>(i)] += r * track[static_cast<size_t>(i)];
            }
            // Start phase of each stretch that begins at a pick: what the residual path gives this partial at that
            // moment, so both parts of the attack add up. A partial that keeps its level through the attack rings on.
            std::vector<int> starts { a0 };
            for (int c : t.cuts)
            {
                if (! (a0 + 8 < c && c < a1 - blend - 8 && has(attacks, c)))
                    continue;
                if (amp[static_cast<size_t>(c - a0 - 4)] < 0.5 * amp[static_cast<size_t>(c - a0 + blend + 4)] || has(other, c))
                    starts.push_back(c);
            }
            std::vector<double> sig(static_cast<size_t>(len), 0.0);
            double c = 0.0;
            for (size_t s = 0; s < starts.size(); ++s)
            {
                const int b0 = starts[s], b1 = s + 1 < starts.size() ? starts[s + 1] : a1;
                if (s > 0 && has(other, b0) && ringOn(t, env, envSf, track, sig, b0, b1, a0, c))
                    continue;   // done: old part and new part
                if (s > 0 || has(attacks, b0))
                {
                    // Starts at a pick: the pick is the reference, where the residual path plays residual[b0]
                    // (d = rest there). Measure a little later and step back with the partial's own frequency.
                    const int i1 = std::min(b0 + blend + 16, b1 - 9) - a0;
                    const int back = i1 - (b0 - a0);
                    const double omO = (psi[static_cast<size_t>(i1 + 8)] - psi[static_cast<size_t>(i1)]) / 8.0;
                    const double omS = (psiS[static_cast<size_t>(i1 + 8)] - psiS[static_cast<size_t>(i1)]) / 8.0;
                    c = (psi[static_cast<size_t>(i1)] - omO * back) - (psiS[static_cast<size_t>(i1)] - omS * back);
                }
                else
                {
                    // No pick at the start (it grows out of a ringing note): match the residual path where it gets loud.
                    double m = 0.0;
                    for (int i = b0 - a0; i < b1 - a0; ++i)
                        m = std::max(m, amp[static_cast<size_t>(i)]);
                    int loud = 0;
                    for (int i = b0 - a0; i < b1 - a0; ++i)
                        if (amp[static_cast<size_t>(i)] > 0.1 * m)
                        {
                            loud = i - (b0 - a0);
                            break;
                        }
                    const int t0 = std::clamp(b0 + loud, std::max(a0, 0), std::min(a1, n) - 9);
                    const int te = t0 + rest;
                    const double d0 = te < n ? dLog[static_cast<size_t>(te)] : static_cast<double>(rest);
                    const int i0 = t0 - a0;
                    const double om0 = (psi[static_cast<size_t>(i0 + 8)] - psi[static_cast<size_t>(i0)]) / 8.0;
                    c = psi[static_cast<size_t>(i0)] + om0 * (rest - d0) - psiS[static_cast<size_t>(i0)];
                }
                for (int i = b0 - a0; i < b1 - a0; ++i)
                    sig[static_cast<size_t>(i)] = std::abs(envS[static_cast<size_t>(i)]) * std::cos(psiS[static_cast<size_t>(i)] + c);
            }
            const int o0 = PAD + a0 + rest;   // the tonal part is `rest` late, like the residual
            for (int i = 0; i < len; ++i)
                out[static_cast<size_t>(o0 + i)] += sig[static_cast<size_t>(i)];
            if (ti % 64 == 0 && ! tell(0.9 + 0.1 * static_cast<double>(ti) / tracks.size()))
                return {};
        }
        std::vector<double> y(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i)
            y[static_cast<size_t>(i)] = out[static_cast<size_t>(PAD + i)] + yRes[static_cast<size_t>(i)];
        return y;
    }

    std::vector<double> process(const std::vector<double>& x)
    {
        const int n = static_cast<int>(x.size());
        if (n == 0)
            return {};
        const int m = N / 8192;
        for (int t : detectAttacks(x, fs, 512 * m, 64 * m))
            attacks.push_back(attackStart(x, t, k));
        std::sort(attacks.begin(), attacks.end());
        attacks.erase(std::unique(attacks.begin(), attacks.end()), attacks.end());
        std::vector<int> cuts = attacks;
        for (int s : detectStops(x, fs, k))
            cuts.push_back(s);
        std::sort(cuts.begin(), cuts.end());
        cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());

        auto tracks = findTracks(x);
        if (! tell(0.3))
            return {};
        for (auto& t : tracks)
        {
            const auto [lo, hi] = span(t, n);
            for (int c : cuts)
                if (lo < c && c < hi)
                    t.cuts.push_back(c);
            t.cuts0 = t.cuts;
        }
        const auto residual = fit(x, tracks);
        if (residual.empty())
            return {};
        otherStringPicks(tracks);
        auto y = render(x, tracks, residual);
        if (! y.empty())
            tell(1.0);
        return y;
    }
};
} // namespace

int OfflineEngine::latency(double sampleRate, double semitones)
{
    return Engine::restFor(sampleRate, std::pow(2.0, semitones / 12.0));
}

std::vector<double> OfflineEngine::process(const std::vector<double>& x, double sampleRate, double semitones, const Progress& progress)
{
    Engine e(sampleRate, semitones, progress);
    return e.process(x);
}

std::vector<float> OfflineEngine::render(const std::vector<float>& x, double sampleRate, double semitones, const Progress& progress)
{
    const int late = latency(sampleRate, semitones);
    std::vector<double> in(x.begin(), x.end());
    in.resize(x.size() + static_cast<size_t>(late), 0.0);   // room for the end
    const auto y = process(in, sampleRate, semitones, progress);
    if (y.empty())
        return {};
    std::vector<float> out(x.size());
    for (size_t i = 0; i < x.size(); ++i)
        out[i] = static_cast<float>(y[i + static_cast<size_t>(late)]);
    return out;
}

} // namespace tp
