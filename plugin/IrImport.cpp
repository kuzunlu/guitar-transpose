#include "IrImport.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include "ReverbSection.h"
#include "tp/ReverbEngine.h"

namespace
{
constexpr double octaves[] = { 125.0, 250.0, 500.0, 1000.0, 2000.0, 4000.0, 8000.0 };

// A band of a signal: 4th-order high pass and low pass around the centre (one octave).
std::vector<float> band (const std::vector<float>& x, double centre, double fs)
{
    juce::IIRFilter filters[4];
    const auto hp = juce::IIRCoefficients::makeHighPass (fs, centre / std::sqrt (2.0));
    const auto lp = juce::IIRCoefficients::makeLowPass (fs, std::min (centre * std::sqrt (2.0), 0.45 * fs));
    filters[0].setCoefficients (hp);
    filters[1].setCoefficients (hp);
    filters[2].setCoefficients (lp);
    filters[3].setCoefficients (lp);
    auto y = x;
    for (auto& f : filters)
        f.processSamples (y.data(), (int) y.size());
    return y;
}

// Decay time (T60) by backward integration, a straight line fitted from -5 to -25 dB (IRs have noise floors).
double decayTime (const std::vector<float>& x, double fs)
{
    std::vector<double> e (x.size());
    double sum = 0.0;
    for (size_t n = x.size(); n-- > 0;)
        e[n] = (sum += (double) x[n] * x[n]);
    if (sum <= 0.0)
        return -1.0;
    double sx = 0, sy = 0, sxx = 0, sxy = 0, count = 0;
    for (size_t n = 0; n < e.size(); n += 8)
    {
        const double db = 10.0 * std::log10 (e[n] / sum + 1e-30);
        if (db > -5.0)
            continue;
        if (db < -25.0)
            break;
        const double t = (double) n / fs;
        sx += t; sy += db; sxx += t * t; sxy += t * db; count += 1;
    }
    if (count < 4)
        return -1.0;
    const double slope = (count * sxy - sx * sy) / (count * sxx - sx * sx);
    return slope < 0.0 ? -60.0 / slope : -1.0;
}

double energyDb (const std::vector<float>& x)
{
    double e = 0.0;
    for (float v : x)
        e += (double) v * v;
    return 10.0 * std::log10 (e + 1e-30);
}

void set (juce::AudioProcessorValueTreeState& state, const juce::String& id, float value)
{
    if (auto* p = state.getParameter (id))
        p->setValueNotifyingHost (p->convertTo0to1 (value));
}

// Our own reverb's impulse response with these settings (wet only), mono, at fs.
std::vector<float> render (tp::ReverbParams p, double fs, double seconds)
{
    p.mix = 1.0f;
    p.outputEq = {};
    tp::ReverbEngine engine;
    engine.prepare (fs, 512);
    engine.setParams (p);
    std::vector<float> l ((size_t) (fs * seconds), 0.0f), r (l.size(), 0.0f);
    l[0] = r[0] = 1.0f;
    for (size_t start = 0; start < l.size(); start += 512)
    {
        const int n = (int) std::min<size_t> (512, l.size() - start);
        float* ch[] = { l.data() + start, r.data() + start };
        engine.process (ch, ch, n);
    }
    for (size_t i = 0; i < l.size(); ++i)
        l[i] = 0.5f * (l[i] + r[i]);
    return l;
}
} // namespace

bool IrImport::isImpulseFile (const juce::String& path)
{
    return path.endsWithIgnoreCase (".wav") || path.endsWithIgnoreCase (".aif") || path.endsWithIgnoreCase (".aiff");
}

juce::String IrImport::apply (const juce::File& file, juce::AudioProcessorValueTreeState& state)
{
    if (! isImpulseFile (file.getFullPathName()))
        return "Only WAV and AIFF impulse responses can be imported.";

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr)
        return "This file could not be read.";
    const double fs = reader->sampleRate;
    const int length = (int) std::min<juce::int64> (reader->lengthInSamples, (juce::int64) (fs * 20.0));
    if (length < (int) (fs * 0.05))
        return "This file is too short to be an impulse response.";
    juce::AudioBuffer<float> audio ((int) std::min (2u, reader->numChannels), length);
    reader->read (&audio, 0, length, 0, true, audio.getNumChannels() > 1);

    // mono sum from the start of the sound (the first sample within 20 dB of the peak)
    const int channels = audio.getNumChannels();
    std::vector<float> mono ((size_t) length);
    float peak = 0.0f;
    for (int i = 0; i < length; ++i)
    {
        float v = 0.0f;
        for (int ch = 0; ch < channels; ++ch)
            v += audio.getSample (ch, i) / (float) channels;
        mono[(size_t) i] = v;
        peak = std::max (peak, std::abs (v));
    }
    if (peak <= 0.0f)
        return "This file is silent.";
    int onset = 0;
    while (onset < length && std::abs (mono[(size_t) onset]) < 0.1f * peak)
        ++onset;
    mono.erase (mono.begin(), mono.begin() + onset);

    // an impulse response dies away; a sweep or music does not
    const size_t tenth = mono.size() / 10;
    const double early = energyDb ({ mono.begin(), mono.begin() + (std::ptrdiff_t) tenth });
    const double late = energyDb ({ mono.begin() + (std::ptrdiff_t) (mono.size() / 2), mono.end() });
    if (late > early - 6.0)
        return "This does not look like an impulse response (a sine sweep or music?). Only impulse responses can be imported.";

    // decay per octave; a band that cannot be measured borrows its neighbour
    std::array<double, 7> t60 {};
    for (size_t b = 0; b < t60.size(); ++b)
        t60[b] = octaves[b] < 0.45 * fs ? decayTime (band (mono, octaves[b], fs), fs) : -1.0;
    for (size_t b = 0; b < t60.size(); ++b)
        if (t60[b] <= 0.0)
            for (size_t k = 1; k < t60.size() && t60[b] <= 0.0; ++k)
                t60[b] = b >= k && t60[b - k] > 0.0 ? t60[b - k] : b + k < t60.size() && t60[b + k] > 0.0 ? t60[b + k] : -1.0;
    if (t60[3] <= 0.0)
        return "The decay of this impulse response could not be measured.";

    tp::ReverbParams p;
    p.style = tp::ReverbParams::modern;
    p.character = 0.2f;
    p.thickness = 0.5f;

    // Space and Decay Rate from the mid decay
    const double mid = 0.5 * (t60[2] + t60[3]);
    p.space = (float) juce::jlimit (0.0, 1.0, std::log (mid / 0.2) / std::log (50.0));
    p.decayRate = 1.0f;
    p.decayRate = (float) juce::jlimit (0.25, 4.0, mid / tp::ReverbEngine::targetDecay (p, 700.0));

    // Brightness from how fast the highs die against the mids
    const double highs = std::pow (juce::jlimit (0.12, 1.0, t60[5] / mid), 1.0 / 0.719);
    p.brightness = (float) std::pow (juce::jlimit (0.0, 1.0, (highs - 0.12) / 0.88), 1.0 / 1.3);

    // Decay Rate EQ: six bands for what is left over, fitted three times because neighbouring bands overlap
    const double centres[6] = { 125.0, 250.0, 500.0, 1000.0, 2000.0, 8000.0 };
    const size_t measured[6] = { 0, 1, 2, 3, 4, 6 };
    for (int b = 0; b < 6; ++b)
        p.decayEq[(size_t) b] = { true, b == 0 ? tp::DecayBand::lowShelf : b == 5 ? tp::DecayBand::highShelf : tp::DecayBand::bell,
                                  (float) (b == 0 ? 160.0 : b == 5 ? 6000.0 : centres[b]), 1.0f, b == 0 || b == 5 ? 0.7071f : 1.4f };
    for (int pass = 0; pass < 3; ++pass)
        for (int b = 0; b < 6; ++b)
        {
            auto& d = p.decayEq[(size_t) b];
            const double now = tp::ReverbEngine::targetDecay (p, centres[b]);
            d.factor = (float) juce::jlimit (0.25, 4.0, d.factor * t60[measured[b]] / now);
        }

    // Distance from the share of energy in the first 80 ms; Predelay from a quiet gap after the direct sound
    const size_t first80 = std::min (mono.size(), (size_t) (0.08 * fs));
    const double earlyShare = std::pow (10.0, (energyDb ({ mono.begin(), mono.begin() + (std::ptrdiff_t) first80 }) - energyDb (mono)) / 10.0);
    p.distance = (float) juce::jlimit (0.0, 1.0, 1.0 - (earlyShare - 0.1) / 0.6);
    float gapPeak = 0.0f;
    const size_t skip = (size_t) (0.002 * fs);
    for (size_t i = skip; i < std::min (mono.size(), (size_t) (0.1 * fs)); ++i)
        gapPeak = std::max (gapPeak, std::abs (mono[i]));
    size_t gap = skip;
    while (gap < mono.size() && std::abs (mono[gap]) < 0.25f * gapPeak)
        ++gap;
    p.predelayMs = (float) juce::jlimit (0.0, 100.0, 1000.0 * (double) (gap - skip) / fs);

    // Width from how alike left and right are
    p.width = 1.0f;
    if (channels > 1)
    {
        double lr = 0, ll = 0, rr = 0;
        for (int i = onset + (int) (0.05 * fs); i < length; ++i)
        {
            const double l = audio.getSample (0, i), r = audio.getSample (1, i);
            lr += l * r; ll += l * l; rr += r * r;
        }
        const double c = lr / std::sqrt (ll * rr + 1e-30);
        p.width = (float) juce::jlimit (0.2, 1.0, 1.0 - 0.7 * std::max (0.0, c));
    }
    else
        p.width = 0.3f;

    // the EQ: the file's tone per octave against our reverb's with these settings, 0 dB at 1 kHz
    const auto ours = render (p, fs, std::min (12.0, 1.3 * *std::max_element (t60.begin(), t60.end()) + 0.2));
    std::array<double, 7> diff {};
    for (size_t b = 0; b < diff.size(); ++b)
        diff[b] = octaves[b] < 0.45 * fs ? energyDb (band (mono, octaves[b], fs)) - energyDb (band (ours, octaves[b], fs)) : 0.0;
    const double ref = diff[3];
    const double postCentres[6] = { 125.0, 250.0, 500.0, 2000.0, 4000.0, 8000.0 };
    const size_t postMeasured[6] = { 0, 1, 2, 4, 5, 6 };
    for (int b = 0; b < 6; ++b)
        p.outputEq[(size_t) b] = { true, b == 0 ? tp::OutputEqBand::lowShelf : b == 5 ? tp::OutputEqBand::highShelf : tp::OutputEqBand::bell,
                                   (float) (b == 0 ? 150.0 : b == 5 ? 6000.0 : postCentres[b]), 0.0f, b == 0 || b == 5 ? 0.7071f : 1.4f,
                                   12, tp::OutputEqBand::stereo };
    auto eqDb = [&p] (double f)
    {
        double db = 0.0;
        for (const auto& e : p.outputEq)
            if (e.enabled)
                db += tp::OutputEq::responseDb (e, f, 48000.0);
        return db;
    };
    for (int pass = 0; pass < 3; ++pass)
        for (int b = 0; b < 6; ++b)
        {
            auto& e = p.outputEq[(size_t) b];
            const double want = diff[postMeasured[b]] - ref;
            const double now = eqDb (postCentres[b]);
            e.gainDb = (float) juce::jlimit (-18.0, 18.0, e.gainDb + 0.8 * (want - now));
        }

    // into the parameters (no gestures: the caller stores one undo step)
    set (state, "reverbOn", 1.0f);
    set (state, "rvStyle", (float) p.style);
    set (state, "rvSpace", p.space * 100.0f);
    set (state, "rvDecay", p.decayRate * 100.0f);
    set (state, "rvPredelaySync", 0.0f);
    set (state, "rvPredelay", p.predelayMs);
    set (state, "rvCharacter", p.character * 100.0f);
    set (state, "rvThickness", p.thickness * 100.0f);
    set (state, "rvDistance", p.distance * 100.0f);
    set (state, "rvBrightness", p.brightness * 100.0f);
    set (state, "rvWidth", p.width * 100.0f);
    for (int b = 0; b < 6; ++b)
    {
        const auto& d = p.decayEq[(size_t) b];
        const bool used = std::abs (std::log (d.factor)) > 0.05;
        set (state, ReverbSection::decayId (b, "On"), used ? 1.0f : 0.0f);
        set (state, ReverbSection::decayId (b, "Type"), (float) d.type);
        set (state, ReverbSection::decayId (b, "Freq"), d.freq);
        set (state, ReverbSection::decayId (b, "Factor"), d.factor * 100.0f);
        set (state, ReverbSection::decayId (b, "Q"), d.q);
        const auto& e = p.outputEq[(size_t) b];
        set (state, outeq::id ("rv", b, "On"), std::abs (e.gainDb) > 0.3f ? 1.0f : 0.0f);
        set (state, outeq::id ("rv", b, "Type"), (float) e.type);
        set (state, outeq::id ("rv", b, "Freq"), e.freq);
        set (state, outeq::id ("rv", b, "Gain"), e.gainDb);
        set (state, outeq::id ("rv", b, "Q"), e.q);
        set (state, outeq::id ("rv", b, "Place"), 0.0f);
        set (state, outeq::id ("rv", b, "Byp"), 0.0f);
    }
    for (int b = 6; b < tp::OutputEq::bands; ++b)   // the import uses six bands: the others start off
        set (state, outeq::id ("rv", b, "On"), 0.0f);
    state.state.setProperty ("presetName", "IR: " + file.getFileNameWithoutExtension(), nullptr);
    return {};
}
