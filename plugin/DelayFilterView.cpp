#include "DelayFilterView.h"

#include "Controls.h"
#include "Theme.h"

using namespace gt;

namespace
{
constexpr double minFreq = 10.0, maxFreq = 20000.0;
constexpr float specFloor = -96.0f;
constexpr int bands = tp::DelayParams::maxFilters;
const juce::Colour filterColour { 0xff4ad6c3 };   // teal: the delay's filters
const char* shapeNames[] = { "Low Pass", "High Pass", "Band Pass", "Bell", "Low Shelf", "High Shelf", "Notch" };
const char* styleNames[] = { "Clean", "Smooth", "Warm", "Raw", "Crunch" };
const char* slopeNames[] = { "6", "12", "24", "48" };

juce::String hz (double f)
{
    return f >= 1000.0 ? juce::String (f / 1000.0, f >= 10000.0 ? 1 : 2) + " kHz" : juce::String (juce::roundToInt (f)) + " Hz";
}

// The value boxes of one filter: frequency (also notes, "1k"), gain, Q and pan. Tab goes on, Enter applies.
class FilterValues final : public juce::Component
{
public:
    FilterValues (const juce::StringArray& names, const juce::StringArray& values, std::function<void (const juce::StringArray&)> applyFn)
        : apply (std::move (applyFn))
    {
        for (int i = 0; i < 4; ++i)
        {
            labels[i].setText (names[i], juce::dontSendNotification);
            labels[i].setColour (juce::Label::textColourId, theme::textDim);
            editors[i].setText (values[i], false);
            editors[i].setSelectAllWhenFocused (true);
            editors[i].setExplicitFocusOrder (i + 1);
            editors[i].onReturnKey = [this] { done (true); };
            editors[i].onEscapeKey = [this] { done (false); };
            addAndMakeVisible (labels[i]);
            addAndMakeVisible (editors[i]);
        }
        setSize (220, 4 * 30 + 12);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (6);
        for (int i = 0; i < 4; ++i)
        {
            auto row = r.removeFromTop (30).reduced (0, 3);
            labels[i].setBounds (row.removeFromLeft (90));
            editors[i].setBounds (row);
        }
    }

    void visibilityChanged() override
    {
        if (isShowing())
            editors[0].grabKeyboardFocus();
    }

private:
    void done (bool ok)
    {
        if (ok)
            apply ({ editors[0].getText(), editors[1].getText(), editors[2].getText(), editors[3].getText() });
        if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
            box->dismiss();
    }

    juce::Label labels[4];
    juce::TextEditor editors[4];
    std::function<void (const juce::StringArray&)> apply;
};
} // namespace

DelayFilterView::DelayFilterView (TransposeProcessor& p) : proc (p), delay (p.delaySection())
{
    history.assign (fftSize, 0.0f);
    historyPre.assign (fftSize, 0.0f);
    fftData.assign (2 * fftSize, 0.0f);
    spectrum.assign (fftSize / 2 + 1, specFloor);
    spectrumPre.assign (fftSize / 2 + 1, specFloor);
    window.resize (fftSize);
    for (int i = 0; i < fftSize; ++i)
        window[(size_t) i] = 0.5f - 0.5f * std::cos (2.0f * juce::MathConstants<float>::pi * (float) i / (float) fftSize);
    setTooltip ("Filters\nThe six filters of the delay. In the loop, every repeat goes through them again.\n"
                "Drag a dot: frequency and gain (or resonance for low/high/band pass). Shift: fine, Alt: one direction, "
                "Ctrl: up/down = Q, left/right = pan (left and right lines apart). Mouse wheel: slope or Q, Ctrl+wheel: gain.\n"
                "Double-click (or Ctrl+click) on empty space, or drag the curve: a new filter (left edge: high pass, right "
                "edge: low pass, bottom: notch). Double-click a dot: type its values. Alt+click: bypass. Ctrl+Alt+click: "
                "next shape. Alt+Shift+click: next slope. Ctrl+click or a rectangle: select several. Right-click: all options.");
    setWantsKeyboardFocus (true);
}

DelayFilterView::~DelayFilterView() = default;

void DelayFilterView::setViewOn (bool on)
{
    viewOn = on;
    updateRunning();
    repaint();
}

void DelayFilterView::visibilityChanged()
{
    updateRunning();
}

void DelayFilterView::setAnalyzer (int mode)
{
    analyzer = juce::jlimit (0, 2, mode);
    if (analyzer == 2)
    {
        std::fill (spectrum.begin(), spectrum.end(), specFloor);
        std::fill (spectrumPre.begin(), spectrumPre.end(), specFloor);
    }
    repaint();
}

void DelayFilterView::updateRunning()
{
    if (viewOn && isShowing())
        startTimerHz (30);
    else
        stopTimer();
}

void DelayFilterView::timerCallback()
{
    if (! isShowing())
        return updateRunning();

    auto& fifo = delay.viewFifo;
    const int ready = fifo.getNumReady();
    if (ready > 0)
    {
        const auto scope = fifo.read (ready);
        auto take = [this] (int start, int size)
        {
            for (int i = 0; i < size; ++i)
            {
                history[(size_t) historyWrite] = delay.viewSamples[(size_t) (start + i)];
                historyPre[(size_t) historyWrite] = delay.viewInput[(size_t) (start + i)];
                historyWrite = (historyWrite + 1) % fftSize;
            }
        };
        take (scope.startIndex1, scope.blockSize1);
        take (scope.startIndex2, scope.blockSize2);
    }
    if (analyzer != 2)
        analyse (history, spectrum);
    if (analyzer == 1)
        analyse (historyPre, spectrumPre);
    repaint();
}

void DelayFilterView::analyse (const std::vector<float>& samples, std::vector<float>& result)
{
    std::fill (fftData.begin(), fftData.end(), 0.0f);
    for (int i = 0; i < fftSize; ++i)
        fftData[(size_t) i] = samples[(size_t) ((historyWrite + i) % fftSize)] * window[(size_t) i];
    fft.performFrequencyOnlyForwardTransform (fftData.data(), true);
    for (size_t b = 0; b < result.size(); ++b)
    {
        const float db = juce::Decibels::gainToDecibels (fftData[b] * 4.0f / (float) fftSize, specFloor);
        result[b] = std::max (db, result[b] - 1.5f);
    }
}

// ---------------------------------------------------------------- mapping

juce::Rectangle<float> DelayFilterView::plot() const
{
    auto r = getLocalBounds().toFloat().reduced (8.0f, 6.0f);
    r.removeFromRight (30.0f);    // dB scale
    r.removeFromBottom (16.0f);
    return r;
}

float DelayFilterView::xOf (double freq) const
{
    const auto r = plot();
    return r.getX() + r.getWidth() * (float) (std::log (freq / minFreq) / std::log (maxFreq / minFreq));
}

double DelayFilterView::freqAt (float x) const
{
    const auto r = plot();
    return minFreq * std::pow (maxFreq / minFreq, juce::jlimit (0.0, 1.0, (double) ((x - r.getX()) / r.getWidth())));
}

float DelayFilterView::yOfGain (double db) const
{
    const auto r = plot();
    return r.getCentreY() - (float) (db / gainRange) * r.getHeight() * 0.5f;
}

double DelayFilterView::gainAt (float y) const
{
    const auto r = plot();
    return juce::jlimit (-30.0, 30.0, (double) ((r.getCentreY() - y) / (r.getHeight() * 0.5f) * gainRange));
}

bool DelayFilterView::resonant (int shape)
{
    return shape <= tp::DelayFilter::bandPass || shape == tp::DelayFilter::notch;
}

juce::Point<float> DelayFilterView::dotOf (const tp::DelayParams& p, int band) const
{
    const auto& f = p.filters[(size_t) band];
    // the resonant shapes: Q 0.7071 sits on the 0 dB line, more resonance higher up
    const double y = resonant (f.shape) ? 20.0 * std::log10 (f.q / 0.7071) : f.gainDb;
    return { xOf (f.freq), juce::jlimit (plot().getY() + 4.0f, plot().getBottom() - 4.0f, yOfGain (y)) };
}

juce::RangedAudioParameter* DelayFilterView::param (int band, const char* field) const
{
    return proc.state().getParameter (DelaySection::filterId (band, field));
}

float DelayFilterView::get (int band, const char* field) const
{
    const auto* p = param (band, field);
    return p->convertFrom0to1 (p->getValue());
}

static bool isOn (DelaySection&, TransposeProcessor& proc, int band)
{
    return proc.state().getRawParameterValue (DelaySection::filterId (band, "On"))->load() > 0.5f;
}

int DelayFilterView::hitTest (juce::Point<float> pos) const
{
    const auto p = delay.currentParams (delay.lastBpm.load());
    auto withBypassed = p;
    int best = -1;
    float bestDist = 10.0f;
    for (int b = 0; b < bands; ++b)
    {
        if (! isOn (delay, proc, b))
            continue;
        withBypassed.filters[(size_t) b].shape = (int) get (b, "Shape");
        withBypassed.filters[(size_t) b].freq = get (b, "Freq");
        withBypassed.filters[(size_t) b].gainDb = get (b, "Gain");
        withBypassed.filters[(size_t) b].q = get (b, "Q");
        const float d = dotOf (withBypassed, b).getDistanceFrom (pos);
        if (d < bestDist)
        {
            bestDist = d;
            best = b;
        }
    }
    return best;
}

void DelayFilterView::setParam (juce::RangedAudioParameter* p, float value)
{
    if (p == nullptr)
        return;
    const bool alone = dragging < 0;   // outside a drag: a gesture of its own, so it is an undo step
    if (alone)
        p->beginChangeGesture();
    p->setValueNotifyingHost (p->convertTo0to1 (value));
    if (alone)
        p->endChangeGesture();
}

juce::String DelayFilterView::describe (const tp::DelayParams& p, int band) const
{
    juce::ignoreUnused (p);
    const int shape = (int) get (band, "Shape");
    juce::String s;
    s << "Filter " << (band + 1) << ": " << shapeNames[juce::jlimit (0, 6, shape)] << "  " << hz (get (band, "Freq"));
    if (shape <= tp::DelayFilter::highPass)
        s << "  " << slopeNames[juce::jlimit (0, 3, (int) get (band, "Slope"))] << " dB/oct";
    if (! resonant (shape))
        s << "  " << (get (band, "Gain") >= 0 ? "+" : "") << juce::String (get (band, "Gain"), 1) << " dB";
    s << "  Q " << juce::String (get (band, "Q"), 2);
    if (shape <= tp::DelayFilter::bandPass)
        s << "  " << styleNames[juce::jlimit (0, 4, (int) get (band, "Style"))];
    if (const float pan = get (band, "Pan"); std::abs (pan) > 0.5f)
        s << "  pan " << juce::roundToInt (pan);
    if (delay.filterBypassed (band))
        s << "  bypassed";
    return s;
}

// The filters as modulation moves them right now (moving: whether any filter value is modulated).
tp::DelayParams DelayFilterView::modulatedParams (const tp::DelayParams& p, bool& moving) const
{
    auto m = p;
    moving = false;
    for (int b = 0; b < bands; ++b)
        for (const char* field : { "Freq", "Gain", "Q", "Pan" })
        {
            const int t = delay.targetIndex (DelaySection::filterId (b, field));
            if (t < 0 || ! delay.modulated[(size_t) t].load())
                continue;
            moving = true;
            const float v = param (b, field)->convertFrom0to1 (delay.modulatedValue[(size_t) t].load());
            auto& f = m.filters[(size_t) b];
            if (field[0] == 'F')
                f.freq = v;
            else if (field[0] == 'G')
                f.gainDb = v;
            else if (field[0] == 'Q')
                f.q = v;
            else
                f.pan = v / 100.0f;
        }
    return m;
}

// ---------------------------------------------------------------- drawing

void DelayFilterView::paint (juce::Graphics& g)
{
    g.setColour (theme::background);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 8.0f);
    if (! viewOn)
    {
        g.setColour (theme::textDim);
        g.setFont (juce::FontOptions (14.0f));
        g.drawText ("View off (no CPU)", getLocalBounds(), juce::Justification::centred);
        return;
    }

    const auto r = plot();
    const auto p = delay.currentParams (delay.lastBpm.load());
    const double fs = delay.viewSampleRate.load();

    g.setFont (juce::FontOptions (11.0f));
    for (double f : { 20.0, 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
    {
        const float x = xOf (f);
        g.setColour (theme::outline.withAlpha (0.6f));
        g.drawVerticalLine (juce::roundToInt (x), r.getY(), r.getBottom());
        g.setColour (theme::textDim);
        g.drawText (f >= 1000.0 ? juce::String (juce::roundToInt (f / 1000.0)) + "k" : juce::String (juce::roundToInt (f)),
                    juce::Rectangle<float> (x - 20.0f, r.getBottom() + 1.0f, 40.0f, 14.0f), juce::Justification::centred);
    }
    g.setColour (theme::outline);
    g.drawHorizontalLine (juce::roundToInt (r.getCentreY()), r.getX(), r.getRight());
    for (double db : { -gainRange, -gainRange / 2.0f, 0.0f, gainRange / 2.0f, gainRange })
    {
        g.setColour (filterColour.withAlpha (0.7f));
        g.drawText ((db > 0 ? "+" : "") + juce::String (juce::roundToInt (db)), juce::Rectangle<float> (r.getRight() + 3.0f, yOfGain (db) - 7.0f, 28.0f, 14.0f),
                    juce::Justification::centredLeft);
    }

    // the analyzer
    const double binHz = fs / fftSize;
    auto spectrumPath = [&] (const std::vector<float>& s)
    {
        juce::Path path;
        for (int px = 0; px <= (int) r.getWidth(); px += 2)
        {
            const float x = r.getX() + (float) px;
            const int lo = juce::jlimit (1, (int) s.size() - 1, (int) (freqAt (x) / binHz));
            const int hi = juce::jlimit (lo, (int) s.size() - 1, (int) (freqAt (x + 2.0f) / binHz));
            float db = specFloor;
            for (int b = lo; b <= hi; ++b)
                db = std::max (db, s[(size_t) b]);
            const float y = r.getBottom() - r.getHeight() * (db - specFloor) / -specFloor;
            if (px == 0)
                path.startNewSubPath (x, y);
            else
                path.lineTo (x, y);
        }
        return path;
    };
    if (analyzer == 1)
    {
        auto pre = spectrumPath (spectrumPre);
        pre.lineTo (r.getRight(), r.getBottom());
        pre.lineTo (r.getX(), r.getBottom());
        pre.closeSubPath();
        g.setColour (theme::textDim.withAlpha (0.18f));
        g.fillPath (pre);
    }
    if (analyzer != 2)
    {
        g.setColour (theme::text.withAlpha (0.5f));
        g.strokePath (spectrumPath (spectrum), juce::PathStrokeType (1.0f));
    }

    // the curves: left (mid) line, the right (side) line when it differs, and the modulated one
    bool sidesDiffer = p.routing == tp::DelayParams::perChannel;
    for (const auto& f : p.filters)
        sidesDiffer = sidesDiffer || (f.enabled && std::abs (f.pan) > 0.001f);
    bool moving = false;
    const auto mp = modulatedParams (p, moving);
    auto curve = [&] (const tp::DelayParams& params, int side)
    {
        juce::Path path;
        const int steps = juce::jmax (2, (int) r.getWidth() / 3);
        for (int i = 0; i <= steps; ++i)
        {
            const float x = r.getX() + r.getWidth() * (float) i / (float) steps;
            const float y = juce::jlimit (r.getY() - 2.0f, r.getBottom() + 2.0f,
                                          yOfGain (tp::DelayEngine::filterResponseDb (params, freqAt (x), fs, side)));
            if (i == 0)
                path.startNewSubPath (x, y);
            else
                path.lineTo (x, y);
        }
        return path;
    };
    auto main = curve (p, 0);
    juce::Path area (main);
    area.lineTo (r.getRight(), r.getBottom());
    area.lineTo (r.getX(), r.getBottom());
    area.closeSubPath();
    g.setColour (filterColour.withAlpha (0.08f));
    g.fillPath (area);
    g.setColour (filterColour.withAlpha (0.95f));
    g.strokePath (main, juce::PathStrokeType (2.0f));
    if (sidesDiffer)
    {
        juce::Path dashed;
        const float dashes[] = { 5.0f, 4.0f };
        juce::PathStrokeType (1.5f).createDashedStroke (dashed, curve (p, 1), dashes, 2);
        g.setColour (filterColour.withAlpha (0.6f));
        g.fillPath (dashed);
    }
    if (moving)
    {
        g.setColour (theme::accent.withAlpha (0.8f));
        g.strokePath (curve (mp, 0), juce::PathStrokeType (1.0f));
    }
    g.setColour (theme::textDim);
    g.drawText (p.filtersPost ? "Filters after the loop" : "Filters in the loop", juce::Rectangle<float> (r.getX() + 6.0f, r.getY() + 2.0f, 200.0f, 14.0f),
                juce::Justification::centredLeft);

    // dots (bypassed filters too: hollow)
    auto shown = p;
    for (int b = 0; b < bands; ++b)
    {
        if (! isOn (delay, proc, b))
            continue;
        auto& f = shown.filters[(size_t) b];
        f.shape = (int) get (b, "Shape");
        f.freq = get (b, "Freq");
        f.gainDb = get (b, "Gain");
        f.q = get (b, "Q");
        const auto c = dotOf (shown, b);
        const bool hot = hover == b || dragging == b;
        const float radius = hot ? 7.0f : 5.5f;
        if ((selection & (1 << b)) != 0)
        {
            g.setColour (theme::text.withAlpha (0.9f));
            g.drawEllipse (c.x - radius - 3.0f, c.y - radius - 3.0f, 2 * radius + 6.0f, 2 * radius + 6.0f, 1.3f);
        }
        g.setColour (filterColour);
        if (delay.filterBypassed (b))
        {
            g.drawEllipse (c.x - radius, c.y - radius, 2 * radius, 2 * radius, 1.5f);
            g.setColour (filterColour.withAlpha (0.8f));
        }
        else
        {
            g.fillEllipse (c.x - radius, c.y - radius, 2 * radius, 2 * radius);
            g.setColour (theme::background);
        }
        g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
        g.drawText (juce::String (b + 1), juce::Rectangle<float> (c.x - radius, c.y - radius, 2 * radius, 2 * radius), juce::Justification::centred);
    }

    if (selecting && ! selectRect.isEmpty())
    {
        g.setColour (theme::text.withAlpha (0.08f));
        g.fillRect (selectRect);
        g.setColour (theme::text.withAlpha (0.4f));
        g.drawRect (selectRect, 1.0f);
    }

    const int show = dragging >= 0 ? dragging : hover;
    if (show >= 0 && isOn (delay, proc, show))
    {
        const auto c = dotOf (shown, show);
        const auto text = describe (p, show);
        g.setFont (juce::FontOptions (12.0f));
        const float w = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), text) + 14.0f;
        auto box = juce::Rectangle<float> (c.x + 12.0f, c.y - 26.0f, w, 20.0f);
        box = box.withX (juce::jlimit (r.getX(), juce::jmax (r.getX(), r.getRight() - w), box.getX()))
                  .withY (juce::jlimit (r.getY(), r.getBottom() - 20.0f, box.getY()));
        g.setColour (juce::Colour (0xee101216));
        g.fillRoundedRectangle (box, 4.0f);
        g.setColour (filterColour);
        g.drawText (text, box, juce::Justification::centred);
    }
}

// ---------------------------------------------------------------- mouse

void DelayFilterView::mouseMove (const juce::MouseEvent& e)
{
    const int h = hitTest (e.position);
    if (h != hover)
    {
        hover = h;
        repaint();
    }
}

void DelayFilterView::mouseExit (const juce::MouseEvent&)
{
    hover = -1;
    repaint();
}

void DelayFilterView::mouseDown (const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    const int h = hitTest (e.position);
    const auto& m = e.mods;

    if (h < 0)
    {
        if (m.isPopupMenu() || ! plot().contains (e.position))
            return;
        if (m.isCommandDown())
        {
            addFilter (e.position, -1);
            return;
        }
        if (nearCurve (e.position))   // dragging the curve itself makes a bell there
        {
            const int added = addFilter (e.position, tp::DelayFilter::bell, false);
            if (added >= 0)
            {
                selection = 1 << added;
                startDrag (added, e.position);
            }
            return;
        }
        rectangleBase = selection = 0;
        selecting = true;
        selectFrom = e.position;
        selectRect = {};
        repaint();
        return;
    }

    if (m.isPopupMenu())
        return showMenu (h);
    if (m.isAltDown() && m.isCommandDown())
    {
        setParam (param (h, "Shape"), (float) (((int) get (h, "Shape") + 1) % 7));
        return repaint();
    }
    if (m.isAltDown() && m.isShiftDown())
    {
        setParam (param (h, "Slope"), (float) (((int) get (h, "Slope") + 1) % 4));
        return repaint();
    }
    if (m.isAltDown())
    {
        setParam (param (h, "Byp"), delay.filterBypassed (h) ? 0.0f : 1.0f);
        return repaint();
    }
    if (m.isCommandDown() && ! m.isShiftDown())
    {
        selection ^= 1 << h;
        lastClicked = h;
        return repaint();
    }
    if (m.isShiftDown() && lastClicked >= 0)
    {
        for (int b = juce::jmin (lastClicked, h); b <= juce::jmax (lastClicked, h); ++b)
            if (isOn (delay, proc, b))
                selection |= 1 << b;
    }
    else if ((selection & (1 << h)) == 0)
        selection = 1 << h;
    lastClicked = h;
    startDrag (h, e.position);
}

void DelayFilterView::startDrag (int primary, juce::Point<float> from)
{
    dragging = primary;
    dragFrom = from;
    dragBands.clear();
    for (int b = 0; b < bands; ++b)
    {
        if ((selection & (1 << b)) == 0 || ! isOn (delay, proc, b))
            continue;
        const bool res = resonant ((int) get (b, "Shape"));
        dragBands.push_back ({ b, get (b, "Freq"), res ? 20.0 * std::log10 (get (b, "Q") / 0.7071) : get (b, "Gain"), get (b, "Q"), get (b, "Pan") });
        for (const char* f : { "Freq", "Gain", "Q", "Pan" })
            param (b, f)->beginChangeGesture();
    }
}

void DelayFilterView::mouseDrag (const juce::MouseEvent& e)
{
    const auto r = plot();
    if (selecting)
    {
        selectRect = juce::Rectangle<float> (selectFrom, e.position);
        auto shown = delay.currentParams (delay.lastBpm.load());
        selection = rectangleBase;
        for (int b = 0; b < bands; ++b)
        {
            if (! isOn (delay, proc, b))
                continue;
            auto& f = shown.filters[(size_t) b];
            f.shape = (int) get (b, "Shape");
            f.freq = get (b, "Freq");
            f.gainDb = get (b, "Gain");
            f.q = get (b, "Q");
            if (selectRect.contains (dotOf (shown, b)))
                selection |= 1 << b;
        }
        return repaint();
    }
    if (dragging < 0)
        return;

    float dx = e.position.x - dragFrom.x, dy = e.position.y - dragFrom.y;
    if (e.mods.isShiftDown())
    {
        dx *= 0.15f;
        dy *= 0.15f;
    }
    if (e.mods.isAltDown())
        (std::abs (dx) > std::abs (dy) ? dy : dx) = 0.0f;
    const double octaves = dx / r.getWidth() * std::log2 (maxFreq / minFreq);
    for (const auto& d : dragBands)
    {
        if (e.mods.isCommandDown())   // Ctrl: up/down = Q, left/right = pan
        {
            setParam (param (d.band, "Q"), (float) juce::jlimit (0.1, 20.0, d.q * std::pow (2.0, -dy / 60.0)));
            setParam (param (d.band, "Pan"), (float) juce::jlimit (-100.0, 100.0, d.pan + dx / 2.0));
            continue;
        }
        setParam (param (d.band, "Freq"), (float) juce::jlimit (10.0, 20000.0, d.freq * std::pow (2.0, octaves)));
        const double value = d.value - dy / (r.getHeight() * 0.5) * gainRange;
        if (resonant ((int) get (d.band, "Shape")))
            setParam (param (d.band, "Q"), (float) juce::jlimit (0.1, 20.0, 0.7071 * std::pow (10.0, value / 20.0)));
        else
            setParam (param (d.band, "Gain"), (float) juce::jlimit (-30.0, 30.0, value));
    }
    repaint();
}

void DelayFilterView::mouseUp (const juce::MouseEvent&)
{
    for (const auto& d : dragBands)
        for (const char* f : { "Freq", "Gain", "Q", "Pan" })
            param (d.band, f)->endChangeGesture();
    dragBands.clear();
    dragging = -1;
    selecting = false;
    repaint();
}

void DelayFilterView::mouseDoubleClick (const juce::MouseEvent& e)
{
    const int h = hitTest (e.position);
    if (h >= 0)
        return editValues (h);
    if (plot().contains (e.position))
        addFilter (e.position, -1);
}

// A new filter at a point. shape -1: chosen by the place. Returns the filter, or -1 when all six are used.
int DelayFilterView::addFilter (juce::Point<float> at, int shape, bool takeValue)
{
    for (int b = 0; b < bands; ++b)
    {
        if (isOn (delay, proc, b))
            continue;
        const auto r = plot();
        const float edge = (at.x - r.getX()) / r.getWidth();
        if (shape < 0)
        {
            shape = tp::DelayFilter::bell;
            if (edge < 0.08f)
                shape = tp::DelayFilter::highPass;
            else if (edge > 0.92f)
                shape = tp::DelayFilter::lowPass;
            else if (at.y > r.getBottom() - r.getHeight() * 0.15f)
                shape = tp::DelayFilter::notch;
        }
        setParam (param (b, "Shape"), (float) shape);
        setParam (param (b, "Freq"), (float) freqAt (at.x));
        setParam (param (b, "Gain"), takeValue && ! resonant (shape) ? (float) gainAt (at.y) : 0.0f);
        setParam (param (b, "Q"), resonant (shape) && shape != tp::DelayFilter::notch ? 0.7071f : 1.0f);
        setParam (param (b, "Pan"), 0.0f);
        setParam (param (b, "Byp"), 0.0f);
        setParam (param (b, "On"), 1.0f);
        repaint();
        return b;
    }
    return -1;
}

bool DelayFilterView::nearCurve (juce::Point<float> at) const
{
    const auto p = delay.currentParams (delay.lastBpm.load());
    return std::abs (yOfGain (tp::DelayEngine::filterResponseDb (p, freqAt (at.x), delay.viewSampleRate.load(), 0)) - at.y) < 5.0f;
}

void DelayFilterView::showMenu (int h)
{
    juce::PopupMenu menu, styles, slopes;
    const int shape = (int) get (h, "Shape");
    for (int t = 0; t < 7; ++t)
        menu.addItem (1 + t, shapeNames[t], true, t == shape);
    for (int s = 0; s < 5; ++s)
        styles.addItem (100 + s, styleNames[s], true, (int) get (h, "Style") == s);
    for (int s = 0; s < 4; ++s)
        slopes.addItem (200 + s, juce::String (slopeNames[s]) + " dB/oct", true, (int) get (h, "Slope") == s);
    menu.addSeparator();
    menu.addSubMenu ("Style", styles, shape <= tp::DelayFilter::bandPass);
    menu.addSubMenu ("Slope", slopes, shape <= tp::DelayFilter::bandPass);
    menu.addItem (996, "Pan to the middle", std::abs (get (h, "Pan")) > 0.0f);
    menu.addItem (997, "Enter values...");
    menu.addItem (998, "Bypass", true, delay.filterBypassed (h));
    menu.addItem (999, (selection & (1 << h)) != 0 && juce::BigInteger (selection).countNumberOfSetBits() > 1 ? "Delete selected filters" : "Delete filter");
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(),
                        [safe = juce::Component::SafePointer<DelayFilterView> (this), h] (int id)
                        {
                            if (safe == nullptr)
                                return;
                            auto& d = *safe;
                            if (id >= 1 && id <= 7)
                                d.setParam (d.param (h, "Shape"), (float) (id - 1));
                            else if (id >= 100 && id < 105)
                                d.setParam (d.param (h, "Style"), (float) (id - 100));
                            else if (id >= 200 && id < 204)
                                d.setParam (d.param (h, "Slope"), (float) (id - 200));
                            else if (id == 996)
                                d.setParam (d.param (h, "Pan"), 0.0f);
                            else if (id == 997)
                                d.editValues (h);
                            else if (id == 998)
                                d.setParam (d.param (h, "Byp"), d.delay.filterBypassed (h) ? 0.0f : 1.0f);
                            else if (id == 999)
                            {
                                if ((d.selection & (1 << h)) == 0)
                                    d.selection = 1 << h;
                                d.deleteSelected();
                            }
                            d.repaint();
                        });
}

void DelayFilterView::deleteSelected()
{
    for (int b = 0; b < bands; ++b)
        if ((selection & (1 << b)) != 0)
        {
            setParam (param (b, "On"), 0.0f);
            setParam (param (b, "Byp"), 0.0f);
        }
    selection = 0;
    repaint();
}

void DelayFilterView::editValues (int h)
{
    auto text = [this, h] (const char* f) { return param (h, f)->getCurrentValueAsText(); };
    const juce::StringArray names { "Frequency", "Gain (dB)", "Q", "Pan (%)" };
    const juce::StringArray values { text ("Freq"), text ("Gain"), text ("Q"), text ("Pan") };
    auto box = std::make_unique<FilterValues> (names, values,
                                               [safe = juce::Component::SafePointer<DelayFilterView> (this), h] (const juce::StringArray& v)
                                               {
                                                   if (safe == nullptr)
                                                       return;
                                                   auto& d = *safe;
                                                   const char* fields[] = { "Freq", "Gain", "Q", "Pan" };
                                                   for (int i = 0; i < 4; ++i)
                                                   {
                                                       auto* p = d.param (h, fields[i]);
                                                       d.setParam (p, gt::parseValue (v[i], *p));
                                                   }
                                                   d.repaint();
                                               });
    auto shown = delay.currentParams (delay.lastBpm.load());
    shown.filters[(size_t) h].shape = (int) get (h, "Shape");
    shown.filters[(size_t) h].freq = get (h, "Freq");
    shown.filters[(size_t) h].gainDb = get (h, "Gain");
    shown.filters[(size_t) h].q = get (h, "Q");
    const auto dot = dotOf (shown, h).toInt();
    juce::CallOutBox::launchAsynchronously (std::move (box), localAreaToGlobal (juce::Rectangle<int> (dot.x - 6, dot.y - 6, 12, 12)), nullptr);
}

bool DelayFilterView::keyPressed (const juce::KeyPress& key)
{
    if ((key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey) && selection != 0)
    {
        deleteSelected();
        return true;
    }
    if (key == juce::KeyPress::escapeKey && selection != 0)
    {
        selection = 0;
        repaint();
        return true;
    }
    return false;
}

void DelayFilterView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    const int h = dragging >= 0 ? dragging : hitTest (e.position);
    if (h < 0)
        return;
    const int chosen = (selection & (1 << h)) != 0 ? selection : 1 << h;
    for (int b = 0; b < bands; ++b)
    {
        if ((chosen & (1 << b)) == 0)
            continue;
        const int shape = (int) get (b, "Shape");
        if (e.mods.isCommandDown())   // Ctrl+wheel: gain
            setParam (param (b, "Gain"), juce::jlimit (-30.0f, 30.0f, get (b, "Gain") + wheel.deltaY * (e.mods.isShiftDown() ? 1.0f : 6.0f)));
        else if (shape <= tp::DelayFilter::highPass)   // the slope of low and high passes
        {
            const int s = juce::jlimit (0, 3, (int) get (b, "Slope") + (wheel.deltaY > 0 ? 1 : -1));
            setParam (param (b, "Slope"), (float) s);
        }
        else
            setParam (param (b, "Q"), juce::jlimit (0.1f, 20.0f, get (b, "Q") * std::exp (wheel.deltaY * (e.mods.isShiftDown() ? 0.4f : 2.0f))));
    }
    repaint();
}
