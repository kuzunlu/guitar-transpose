#include "CompressorDisplay.h"

#include "Controls.h"
#include "Theme.h"

using namespace gt;

namespace
{
constexpr float floorDb = -60.0f;   // the bottom of the level scales
constexpr float specFloor = -96.0f; // the bottom of the side-chain spectrum
const juce::Colour reductionColour { 0xffff4d5e }, liftColour { 0xff3ecf6e };
const juce::Colour placeColours[5] { theme::accent, theme::early, theme::late, theme::good, theme::takeColours[3] };   // Stereo L R M S
const juce::StringArray placeNames { "Stereo", "Left", "Right", "Mid", "Side" };

juce::String dbText (float db, int decimals = 1)
{
    return db <= -199.0f ? juce::String ("-inf") : juce::String (db, decimals);
}
} // namespace

// ================================================================================================ CompressorDisplay

CompressorDisplay::CompressorDisplay (TransposeProcessor& p) : proc (p), comp (p.compressorSection())
{
    setTooltip ("What the compressor does\nLeft: the last 6 seconds. Dim: the level going in; white: coming out; red from the "
                "top: how much it turned the sound down (green: lifted by Upward); dashed: the threshold.\n"
                "Middle: the curve. A steady level on the bottom scale comes out at the height of the curve. The dot is "
                "where the sound is now. Dashed line: the Floor (quieter sounds get no make-up and no lift).\nRight: meters and loudness (LUFS). Click the loudness to start Integrated and "
                "True peak again.");
}

CompressorDisplay::~CompressorDisplay()
{
    comp.viewWanted = false;
}

void CompressorDisplay::setViewOn (bool on)
{
    viewOn = on;
    updateRunning();
    repaint();
}

void CompressorDisplay::visibilityChanged()
{
    updateRunning();
}

void CompressorDisplay::updateRunning()
{
    const bool run = viewOn && isShowing();
    comp.viewWanted = run;
    if (run)
        startTimerHz (30);
    else
        stopTimer();
}

void CompressorDisplay::resized()
{
    auto r = getLocalBounds().reduced (8);
    meterArea = r.removeFromRight (150);
    loudnessArea = meterArea.removeFromBottom (92);
    r.removeFromRight (8);
    kneeArea = r.removeFromRight (r.getHeight());
    r.removeFromRight (8);
    historyArea = r;
    columns.assign ((size_t) juce::jmax (1, historyArea.getWidth()), Column {});
    next = 0;
    columnFill = 0.0;
}

void CompressorDisplay::mouseDown (const juce::MouseEvent& e)
{
    if (loudnessArea.contains (e.getPosition()))
        comp.resetLoudness = true;
}

void CompressorDisplay::timerCallback()
{
    const double fs = comp.viewSampleRate.load();
    const double perColumn = historySeconds / (double) columns.size();
    float tickIn = -200.0f, tickOut = -200.0f, tickGain = 0.0f;
    bool any = false;
    const auto scope = comp.frameFifo.read (comp.frameFifo.getNumReady());
    for (int part = 0; part < 2; ++part)
    {
        const int start = part == 0 ? scope.startIndex1 : scope.startIndex2;
        const int count = part == 0 ? scope.blockSize1 : scope.blockSize2;
        for (int k = 0; k < count; ++k)
        {
            const auto& f = comp.frames[(size_t) (start + k)];
            building.input = juce::jmax (building.input, f.input);
            building.output = juce::jmax (building.output, f.output);
            building.reduction = juce::jmin (building.reduction, f.gain);
            building.lift = juce::jmax (building.lift, f.gain);
            tickIn = juce::jmax (tickIn, f.input);
            tickOut = juce::jmax (tickOut, f.output);
            if (std::abs (f.gain) > std::abs (tickGain))
                tickGain = f.gain;
            dotLive = f.sideChain > -199.0f;   // -200: the section is off
            dotLevel = f.sideChain;
            dotGain = f.gain;
            any = true;
            columnFill += f.samples / fs;
            while (columnFill >= perColumn)
            {
                columns[(size_t) next] = building;
                next = (next + 1) % (int) columns.size();
                columnFill -= perColumn;
                building = {};
            }
        }
    }
    // the meters hold the peak and fall 20 dB per second
    const float fall = 20.0f / 30.0f;
    meterIn = juce::jmax (tickIn, meterIn - fall);
    meterOut = juce::jmax (tickOut, meterOut - fall);
    if (std::abs (tickGain) >= std::abs (meterGain))
        meterGain = tickGain;
    else
        meterGain = meterGain > 0.0f ? juce::jmax (0.0f, meterGain - fall) : juce::jmin (0.0f, meterGain + fall);
    if (! any)
        dotLive = false;
    repaint();
}

void CompressorDisplay::paint (juce::Graphics& g)
{
    g.setColour (theme::panel);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 8.0f);
    const auto p = comp.currentParams();
    if (! viewOn)
    {
        g.setColour (theme::textDim);
        g.setFont (juce::FontOptions (13.0f));
        g.drawText ("View off", getLocalBounds(), juce::Justification::centred);
        return;
    }
    drawHistory (g, historyArea.toFloat(), p);
    drawKnee (g, kneeArea.toFloat(), p);
    drawMeters (g, meterArea.toFloat());
}

void CompressorDisplay::drawHistory (juce::Graphics& g, juce::Rectangle<float> r, const tp::CompressorParams& p)
{
    g.setColour (theme::background);
    g.fillRect (r);
    auto yOf = [r] (float db) { return r.getY() + r.getHeight() * juce::jlimit (0.0f, 1.0f, -db / -floorDb); };
    g.setFont (juce::FontOptions (10.0f));
    for (float db = 0.0f; db > floorDb; db -= 12.0f)
    {
        g.setColour (theme::panelLight);
        g.drawHorizontalLine ((int) yOf (db), r.getX(), r.getRight());
        g.setColour (theme::textDim);
        g.drawText (juce::String ((int) db), juce::Rectangle<float> (r.getX() + 3.0f, yOf (db) + 1.0f, 30.0f, 12.0f), juce::Justification::left);
    }

    const int n = (int) columns.size();
    juce::Path in, inLine, out;
    in.startNewSubPath (r.getX(), r.getBottom());
    bool outStarted = false, inStarted = false;
    for (int i = 0; i < n; ++i)
    {
        const auto& c = columns[(size_t) ((next + i) % n)];
        const float x = r.getX() + (float) i;
        in.lineTo (x, yOf (c.input));
        if (c.input > -199.0f)   // its edge too, so it still shows under the red
        {
            if (! inStarted)
                inLine.startNewSubPath (x, yOf (c.input));
            else
                inLine.lineTo (x, yOf (c.input));
            inStarted = true;
        }
        if (c.output > -199.0f)
        {
            if (! outStarted)
                out.startNewSubPath (x, yOf (c.output));
            else
                out.lineTo (x, yOf (c.output));
            outStarted = true;
        }
        if (c.reduction < -0.05f)
        {
            g.setColour (reductionColour.withAlpha (0.55f));
            g.fillRect (x, r.getY(), 1.0f, yOf (c.reduction) - r.getY());
        }
        if (c.lift > 0.05f)
        {
            g.setColour (liftColour.withAlpha (0.55f));
            g.fillRect (x, r.getY(), 1.0f, yOf (-c.lift) - r.getY());
        }
    }
    in.lineTo (r.getX() + (float) n, r.getBottom());
    in.closeSubPath();
    g.setColour (theme::textDim.withAlpha (0.35f));
    g.fillPath (in);
    g.setColour (theme::textDim);
    g.strokePath (inLine, juce::PathStrokeType (1.0f));
    g.setColour (theme::text);
    g.strokePath (out, juce::PathStrokeType (1.2f));

    if (! p.autoThreshold)
    {
        const float y = yOf (p.thresholdDb);
        const float dash[] = { 5.0f, 4.0f };
        g.setColour (theme::accent.withAlpha (0.8f));
        g.drawDashedLine ({ r.getX(), y, r.getRight(), y }, dash, 2, 1.0f);
    }
}

void CompressorDisplay::drawKnee (juce::Graphics& g, juce::Rectangle<float> r, const tp::CompressorParams& p)
{
    g.setColour (theme::background);
    g.fillRect (r);
    auto xOf = [r] (double db) { return r.getX() + r.getWidth() * (float) ((db - floorDb) / -floorDb); };
    auto yOf = [r] (double db) { return r.getBottom() - r.getHeight() * (float) juce::jlimit (0.0, 1.0, (db - floorDb) / -floorDb); };
    g.setColour (theme::panelLight);
    for (float db = floorDb + 12.0f; db < 0.0f; db += 12.0f)
    {
        g.drawVerticalLine ((int) xOf (db), r.getY(), r.getBottom());
        g.drawHorizontalLine ((int) yOf (db), r.getX(), r.getRight());
    }
    g.setColour (theme::textDim.withAlpha (0.5f));
    g.drawLine ({ r.getBottomLeft(), r.getTopRight() }, 1.0f);   // 1:1, nothing changed
    if (p.noiseFloorDb > floorDb)   // the Floor: quieter input gets no make-up and no lift
    {
        const float x = xOf (p.noiseFloorDb);
        const float dash[] = { 3.0f, 3.0f };
        g.setColour (theme::textDim);
        g.drawDashedLine ({ x, r.getY(), x, r.getBottom() }, dash, 2, 1.0f);
        g.setFont (juce::FontOptions (10.0f));
        g.drawText ("floor", juce::Rectangle<float> (x + 3.0f, r.getBottom() - 28.0f, 40.0f, 12.0f), juce::Justification::left);
    }

    juce::Path curve;
    for (int i = 0; i <= (int) r.getWidth(); ++i)
    {
        const double x = floorDb + -floorDb * i / r.getWidth();
        const float px = r.getX() + (float) i, py = yOf (tp::CompressorEngine::staticCurve (p, x));
        if (i == 0)
            curve.startNewSubPath (px, py);
        else
            curve.lineTo (px, py);
    }
    g.setColour (proc.compressorSection().isOn() ? theme::accent : theme::textDim);
    g.strokePath (curve, juce::PathStrokeType (2.0f));

    if (dotLive && dotLevel > floorDb)
    {
        const float x = xOf (juce::jmin (0.0f, dotLevel)), y = yOf (dotLevel + dotGain);
        g.setColour (theme::text);
        g.fillEllipse (x - 4.0f, y - 4.0f, 8.0f, 8.0f);
    }
    g.setColour (theme::textDim);
    g.setFont (juce::FontOptions (10.0f));
    g.drawText ("in", r.reduced (4.0f), juce::Justification::bottomRight);
    g.drawText ("out", r.reduced (4.0f), juce::Justification::topLeft);
}

void CompressorDisplay::drawMeters (juce::Graphics& g, juce::Rectangle<float> r)
{
    // three bars: input, output (from the bottom) and gain change (from the top, red down or green up)
    const float barWidth = 30.0f, gap = (r.getWidth() - 3.0f * barWidth) / 2.0f;
    auto labelRow = r.removeFromBottom (16.0f);
    auto valueRow = r.removeFromBottom (16.0f);
    struct Bar
    {
        const char* name;
        float value;
    };
    const Bar bars[] = { { "IN", meterIn }, { "OUT", meterOut }, { "GR", meterGain } };
    g.setFont (juce::FontOptions (10.0f));
    for (int i = 0; i < 3; ++i)
    {
        const float x = r.getX() + (float) i * (barWidth + gap);
        const juce::Rectangle<float> bar (x, r.getY(), barWidth, r.getHeight());
        g.setColour (theme::background);
        g.fillRect (bar);
        const float v = bars[i].value;
        if (i < 2)
        {
            const float h = bar.getHeight() * juce::jlimit (0.0f, 1.0f, (v - floorDb) / -floorDb);
            g.setColour (v > -0.5f ? theme::bad : v > -6.0f ? theme::accent : theme::good);
            g.fillRect (bar.withTop (bar.getBottom() - h));
        }
        else
        {
            const float h = bar.getHeight() * juce::jlimit (0.0f, 1.0f, std::abs (v) / 24.0f);   // 24 dB full scale
            g.setColour (v < 0.0f ? reductionColour : liftColour);
            g.fillRect (bar.withHeight (h));
        }
        g.setColour (theme::textDim);
        g.drawText (bars[i].name, juce::Rectangle<float> (x - 6.0f, labelRow.getY(), barWidth + 12.0f, 16.0f), juce::Justification::centred);
        g.setColour (theme::text);
        g.drawText (i < 2 ? dbText (v) : juce::String (v, 1), juce::Rectangle<float> (x - 8.0f, valueRow.getY(), barWidth + 16.0f, 16.0f),
                    juce::Justification::centred);
    }

    // loudness
    auto l = loudnessArea.toFloat().reduced (2.0f, 6.0f);
    g.setColour (theme::background);
    g.fillRoundedRectangle (l, 4.0f);
    l = l.reduced (8.0f, 4.0f);
    const std::pair<const char*, float> rows[] = { { "Momentary", comp.momentary.load() }, { "Short-term", comp.shortTerm.load() },
                                                   { "Integrated", comp.integrated.load() }, { "True peak", comp.truePeak.load() } };
    const float rowHeight = l.getHeight() / 4.0f;
    for (int i = 0; i < 4; ++i)
    {
        auto row = l.removeFromTop (rowHeight);
        g.setColour (theme::textDim);
        g.drawText (rows[i].first, row, juce::Justification::centredLeft);
        g.setColour (theme::text);
        g.drawText (dbText (rows[i].second) + (i < 3 ? " LUFS" : " dBTP"), row, juce::Justification::centredRight);
    }
}

// ================================================================================================ CompressorEqView

CompressorEqView::CompressorEqView (TransposeProcessor& p) : proc (p), comp (p.compressorSection())
{
    setTooltip ("Side-chain EQ\nShapes what the compressor listens to, not what you hear. Cut the lows so the low strings "
                "do not make it pump, or boost a range so it reacts more to it.\n"
                "Double-click: a new band (near the edges: a low or high cut). Drag a dot: frequency and gain (Shift: "
                "finer). Mouse wheel on a dot: Q. Alt+click: bypass. Right-click: type, slope, placement, remove.\n"
                "Behind the curves: the spectrum of what the compressor listens to, before this EQ.");
    history.assign (fftSize, 0.0f);
    fftData.assign (2 * fftSize, 0.0f);
    spectrum.assign (fftSize / 2 + 1, specFloor);
    window.resize (fftSize);
    for (int i = 0; i < fftSize; ++i)
        window[(size_t) i] = 0.5f - 0.5f * std::cos (2.0f * juce::MathConstants<float>::pi * (float) i / (float) fftSize);
}

CompressorEqView::~CompressorEqView()
{
    comp.scViewWanted = false;
}

void CompressorEqView::visibilityChanged()
{
    const bool run = isShowing();
    comp.scViewWanted = run;
    if (run)
        startTimerHz (15);
    else
        stopTimer();
}

// The newest samples in; the spectrum of the last fftSize samples rises at once and falls 1.5 dB per frame.
void CompressorEqView::timerCallback()
{
    const auto scope = comp.scFifo.read (comp.scFifo.getNumReady());
    auto take = [this] (int start, int size)
    {
        for (int i = 0; i < size; ++i)
        {
            history[(size_t) historyWrite] = comp.scSamples[(size_t) (start + i)];
            historyWrite = (historyWrite + 1) % fftSize;
        }
    };
    take (scope.startIndex1, scope.blockSize1);
    take (scope.startIndex2, scope.blockSize2);
    std::fill (fftData.begin(), fftData.end(), 0.0f);
    for (int i = 0; i < fftSize; ++i)
        fftData[(size_t) i] = history[(size_t) ((historyWrite + i) % fftSize)] * window[(size_t) i];
    fft.performFrequencyOnlyForwardTransform (fftData.data(), true);
    for (size_t b = 0; b < spectrum.size(); ++b)
        spectrum[b] = std::max (juce::Decibels::gainToDecibels (fftData[b] * 4.0f / (float) fftSize, specFloor), spectrum[b] - 1.5f);
    repaint();
}

juce::Rectangle<float> CompressorEqView::plot() const
{
    return getLocalBounds().toFloat().reduced (8.0f, 8.0f).withTrimmedBottom (12.0f);
}

float CompressorEqView::xOf (double freq) const
{
    const auto r = plot();
    return r.getX() + r.getWidth() * (float) (std::log (freq / 20.0) / std::log (1000.0));
}

double CompressorEqView::freqAt (float x) const
{
    const auto r = plot();
    return juce::jlimit (20.0, 20000.0, 20.0 * std::pow (1000.0, (double) ((x - r.getX()) / r.getWidth())));
}

float CompressorEqView::yOf (double db) const
{
    const auto r = plot();
    return r.getCentreY() - r.getHeight() * 0.5f * (float) juce::jlimit (-1.0, 1.0, db / 30.0);
}

double CompressorEqView::gainAt (float y) const
{
    const auto r = plot();
    return juce::jlimit (-30.0, 30.0, (double) ((r.getCentreY() - y) / (r.getHeight() * 0.5f)) * 30.0);
}

juce::RangedAudioParameter* CompressorEqView::param (int band, const char* field) const
{
    return proc.state().getParameter (CompressorSection::bandId (band, field));
}

float CompressorEqView::value (int band, const char* field) const
{
    auto* p = param (band, field);
    return p->convertFrom0to1 (p->getValue());
}

void CompressorEqView::set (int band, const char* field, float v)
{
    auto* p = param (band, field);
    p->setValueNotifyingHost (p->convertTo0to1 (v));
}

bool CompressorEqView::usesGain (int type)
{
    return type == tp::CompressorBand::bell || type == tp::CompressorBand::lowShelf || type == tp::CompressorBand::highShelf
           || type == tp::CompressorBand::tiltShelf;
}

juce::Point<float> CompressorEqView::dotOf (int band) const
{
    const int type = (int) value (band, "Type");
    return { xOf (value (band, "Freq")), yOf (usesGain (type) ? value (band, "Gain") : 0.0) };
}

int CompressorEqView::bandAt (juce::Point<float> pos) const
{
    int best = -1;
    float bestDistance = 10.0f;
    for (int b = 0; b < tp::CompressorParams::bands; ++b)
        if (value (b, "On") > 0.5f)
            if (const float d = dotOf (b).getDistanceFrom (pos); d < bestDistance)
            {
                best = b;
                bestDistance = d;
            }
    return best;
}

int CompressorEqView::addBand (juce::Point<float> at)
{
    for (int b = 0; b < tp::CompressorParams::bands; ++b)
        if (value (b, "On") < 0.5f)
        {
            const double freq = freqAt (at.x);
            const int type = freq < 50.0 ? tp::CompressorBand::lowCut : freq > 12000.0 ? tp::CompressorBand::highCut : tp::CompressorBand::bell;
            for (const char* field : { "Type", "Freq", "Gain", "Byp", "On" })
                param (b, field)->beginChangeGesture();
            set (b, "Type", (float) type);
            set (b, "Freq", (float) freq);
            set (b, "Gain", type == tp::CompressorBand::bell ? (float) gainAt (at.y) : 0.0f);
            set (b, "Byp", 0.0f);
            set (b, "On", 1.0f);
            for (const char* field : { "Type", "Freq", "Gain", "Byp", "On" })
                param (b, field)->endChangeGesture();
            return b;
        }
    return -1;
}

void CompressorEqView::paint (juce::Graphics& g)
{
    const auto r = plot();
    g.setColour (theme::panel);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 8.0f);
    g.setColour (theme::background);
    g.fillRect (r);

    // the spectrum, behind everything: -96 ... 0 dBFS over the height; each pixel shows its loudest bin
    {
        const double rate = comp.viewSampleRate.load();
        juce::Path s;
        s.startNewSubPath (r.getX(), r.getBottom());
        for (int i = 0; i <= (int) r.getWidth(); ++i)
        {
            const double f0 = freqAt (r.getX() + (float) i), f1 = freqAt (r.getX() + (float) i + 1.0f);
            const int b0 = juce::jlimit (0, (int) spectrum.size() - 1, (int) (f0 / rate * fftSize));
            const int b1 = juce::jlimit (b0, (int) spectrum.size() - 1, (int) (f1 / rate * fftSize));
            float db = specFloor;
            for (int b = b0; b <= b1; ++b)
                db = juce::jmax (db, spectrum[(size_t) b]);
            s.lineTo (r.getX() + (float) i, r.getBottom() - r.getHeight() * (db - specFloor) / -specFloor);
        }
        s.lineTo (r.getRight(), r.getBottom());
        s.closeSubPath();
        g.setColour (theme::textDim.withAlpha (0.18f));
        g.fillPath (s);
    }

    g.setFont (juce::FontOptions (10.0f));
    for (double f : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
    {
        g.setColour (theme::panelLight);
        g.drawVerticalLine ((int) xOf (f), r.getY(), r.getBottom());
        g.setColour (theme::textDim);
        g.drawText (f >= 1000.0 ? juce::String ((int) (f / 1000.0)) + "k" : juce::String ((int) f),
                    juce::Rectangle<float> (xOf (f) - 20.0f, r.getBottom(), 40.0f, 12.0f), juce::Justification::centred);
    }
    for (double db : { -24.0, -12.0, 0.0, 12.0, 24.0 })
    {
        g.setColour (db == 0.0 ? theme::outline : theme::panelLight);
        g.drawHorizontalLine ((int) yOf (db), r.getX(), r.getRight());
        g.setColour (theme::textDim);
        g.drawText (juce::String ((int) db), juce::Rectangle<float> (r.getX() + 2.0f, yOf (db) - 12.0f, 28.0f, 12.0f), juce::Justification::left);
    }

    // the curves, made again only when a band or the size changed
    const auto params = comp.currentParams();
    const double fs = comp.viewSampleRate.load();
    std::array<bool, tp::CompressorParams::bands> on {}, byp {};
    for (int b = 0; b < tp::CompressorParams::bands; ++b)
    {
        on[(size_t) b] = value (b, "On") > 0.5f;
        byp[(size_t) b] = value (b, "Byp") > 0.5f;
    }
    const int width = (int) r.getWidth();
    if (params.sideChainEq != drawn || on != drawnOn || byp != drawnByp || fs != drawnRate || width != drawnWidth)
    {
        drawn = params.sideChainEq;
        drawnOn = on;
        drawnByp = byp;
        drawnRate = fs;
        drawnWidth = width;
        for (int place = 0; place < 5; ++place)
        {
            auto& c = curves[(size_t) place];
            c.clear();
            bool used = false;
            for (const auto& band : params.sideChainEq)
                used = used || (band.enabled && band.placement == place);
            if (! used)
                continue;
            c.resize ((size_t) width + 1);
            for (int i = 0; i <= width; ++i)
                c[(size_t) i] = (float) tp::CompressorEngine::sideChainResponse (params, freqAt (r.getX() + (float) i), fs, place);
        }
    }
    for (int place = 0; place < 5; ++place)
    {
        const auto& c = curves[(size_t) place];
        if (c.empty())
            continue;
        juce::Path path;
        for (size_t i = 0; i < c.size(); ++i)
        {
            const float x = r.getX() + (float) i, y = yOf (c[i]);
            if (i == 0)
                path.startNewSubPath (x, y);
            else
                path.lineTo (x, y);
        }
        g.setColour (placeColours[place]);
        g.strokePath (path, juce::PathStrokeType (2.0f));
    }

    for (int b = 0; b < tp::CompressorParams::bands; ++b)
    {
        if (! on[(size_t) b])
            continue;
        const auto dot = dotOf (b);
        const auto colour = placeColours[juce::jlimit (0, 4, (int) value (b, "Place"))];
        const juce::Rectangle<float> d (dot.x - 7.0f, dot.y - 7.0f, 14.0f, 14.0f);
        if (byp[(size_t) b])
        {
            g.setColour (colour.withAlpha (0.5f));
            g.drawEllipse (d, 1.5f);
        }
        else
        {
            g.setColour (colour);
            g.fillEllipse (d);
        }
        g.setColour (byp[(size_t) b] ? theme::textDim : theme::onAccent);
        g.drawText (juce::String (b + 1), d, juce::Justification::centred);
    }
}

void CompressorEqView::mouseDown (const juce::MouseEvent& e)
{
    const int b = bandAt (e.position);
    if (b < 0)
        return;
    if (e.mods.isPopupMenu())
        return showMenu (b);
    if (e.mods.isAltDown())
    {
        param (b, "Byp")->beginChangeGesture();
        set (b, "Byp", value (b, "Byp") > 0.5f ? 0.0f : 1.0f);
        param (b, "Byp")->endChangeGesture();
        return;
    }
    dragging = b;
    dragFrom = e.position;
    startFreq = value (b, "Freq");
    startGain = value (b, "Gain");
    param (b, "Freq")->beginChangeGesture();
    param (b, "Gain")->beginChangeGesture();
}

void CompressorEqView::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging < 0)
        return;
    const float scale = e.mods.isShiftDown() ? 0.1f : 1.0f;
    const auto r = plot();
    const auto moved = (e.position - dragFrom) * scale;
    set (dragging, "Freq", (float) juce::jlimit (20.0, 20000.0, startFreq * std::pow (1000.0, (double) (moved.x / r.getWidth()))));
    if (usesGain ((int) value (dragging, "Type")))
        set (dragging, "Gain", juce::jlimit (-30.0f, 30.0f, startGain - moved.y / (r.getHeight() * 0.5f) * 30.0f));
}

void CompressorEqView::mouseUp (const juce::MouseEvent&)
{
    if (dragging < 0)
        return;
    param (dragging, "Freq")->endChangeGesture();
    param (dragging, "Gain")->endChangeGesture();
    dragging = -1;
}

void CompressorEqView::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (bandAt (e.position) < 0 && plot().contains (e.position))
        addBand (e.position);
}

void CompressorEqView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    const int b = bandAt (e.position);
    if (b < 0)
        return;
    const float step = wheel.deltaY * (e.mods.isShiftDown() ? 0.2f : 2.0f);
    param (b, "Q")->beginChangeGesture();
    set (b, "Q", juce::jlimit (0.1f, 10.0f, value (b, "Q") * std::exp (step)));
    param (b, "Q")->endChangeGesture();
}

void CompressorEqView::showMenu (int band)
{
    juce::PopupMenu menu, types, slopes, places;
    const auto typeNames = param (band, "Type")->getAllValueStrings();
    const int type = (int) value (band, "Type");
    for (int i = 0; i < typeNames.size(); ++i)
        types.addItem (100 + i, typeNames[i], true, i == type);
    const auto slopeNames = param (band, "Slope")->getAllValueStrings();
    const int slope = (int) value (band, "Slope");
    for (int i = 0; i < slopeNames.size(); ++i)
        slopes.addItem (200 + i, slopeNames[i] + " dB/oct", true, i == slope);
    const int place = (int) value (band, "Place");
    for (int i = 0; i < placeNames.size(); ++i)
        places.addItem (300 + i, placeNames[i], true, i == place);
    menu.addSectionHeader ("Band " + juce::String (band + 1));
    menu.addSubMenu ("Type", types);
    menu.addSubMenu ("Slope", slopes, type == tp::CompressorBand::lowCut || type == tp::CompressorBand::highCut);
    menu.addSubMenu ("Placement", places);
    menu.addItem (1, "Bypass", true, value (band, "Byp") > 0.5f);
    menu.addItem (2, "Remove");
    juce::Component::SafePointer<CompressorEqView> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (localAreaToGlobal (juce::Rectangle<int> (1, 1).withCentre (dotOf (band).toInt()))),
                        [safe, band] (int id)
                        {
                            if (safe == nullptr || id == 0)
                                return;
                            auto change = [&] (const char* field, float v)
                            {
                                safe->param (band, field)->beginChangeGesture();
                                safe->set (band, field, v);
                                safe->param (band, field)->endChangeGesture();
                            };
                            if (id == 1)
                                change ("Byp", safe->value (band, "Byp") > 0.5f ? 0.0f : 1.0f);
                            else if (id == 2)
                                change ("On", 0.0f);
                            else if (id >= 300)
                                change ("Place", (float) (id - 300));
                            else if (id >= 200)
                                change ("Slope", (float) (id - 200));
                            else if (id >= 100)
                                change ("Type", (float) (id - 100));
                        });
}
