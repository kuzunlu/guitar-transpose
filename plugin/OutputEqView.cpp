#include "OutputEqView.h"

#include "Theme.h"

using namespace gt;

namespace
{
constexpr float specFloor = -96.0f;   // the bottom of the spectrum
constexpr float range = 30.0f;        // the curves: -30 ... +30 dB over the height
const juce::Colour placeColours[5] { theme::accent, theme::early, theme::late, theme::good, theme::takeColours[3] };   // Stereo L R M S
const juce::StringArray placeNames { "Stereo", "Left", "Right", "Mid", "Side" };
} // namespace

OutputEqView::OutputEqView (TransposeProcessor& p, const juce::String& prefixToUse, outeq::Tap& tapToUse, const juce::String& tooltip)
    : proc (p), prefix (prefixToUse), tap (tapToUse), bound (p.state(), prefixToUse)
{
    setTooltip (tooltip + "\nClick empty space: a new band (near the edges: a low or high cut). Click a dot: that band on/off. "
                          "Double-click a dot: remove it. Drag a dot: frequency and gain (Shift: finer). Mouse wheel on a dot: "
                          "Q (how narrow). Right-click: type, slope, placement (stereo, left, right, mid, side), remove.");
    eqOn = p.state().getRawParameterValue (outeq::onId (prefix));
    history.assign (fftSize, 0.0f);
    fftData.assign (2 * fftSize, 0.0f);
    spectrum.assign (fftSize / 2 + 1, specFloor);
    window.resize (fftSize);
    for (int i = 0; i < fftSize; ++i)
        window[(size_t) i] = 0.5f - 0.5f * std::cos (2.0f * juce::MathConstants<float>::pi * (float) i / (float) fftSize);
}

OutputEqView::~OutputEqView()
{
    tap.wanted = false;
}

void OutputEqView::visibilityChanged()
{
    const bool run = isShowing();
    tap.wanted = run;
    if (run)
        startTimerHz (15);
    else
        stopTimer();
}

// The newest samples in; the spectrum of the last fftSize samples rises at once and falls 1.5 dB per frame.
void OutputEqView::timerCallback()
{
    const auto scope = tap.fifo.read (tap.fifo.getNumReady());
    auto take = [this] (int start, int size)
    {
        for (int i = 0; i < size; ++i)
        {
            history[(size_t) historyWrite] = tap.samples[(size_t) (start + i)];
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

juce::Rectangle<float> OutputEqView::plot() const
{
    return getLocalBounds().toFloat().reduced (8.0f, 8.0f).withTrimmedBottom (12.0f);
}

float OutputEqView::xOf (double freq) const
{
    const auto r = plot();
    return r.getX() + r.getWidth() * (float) (std::log (freq / 20.0) / std::log (1000.0));
}

double OutputEqView::freqAt (float x) const
{
    const auto r = plot();
    return juce::jlimit (20.0, 20000.0, 20.0 * std::pow (1000.0, (double) ((x - r.getX()) / r.getWidth())));
}

float OutputEqView::yOf (double db) const
{
    const auto r = plot();
    return r.getCentreY() - r.getHeight() * 0.5f * (float) juce::jlimit (-1.0, 1.0, db / range);
}

double OutputEqView::gainAt (float y) const
{
    const auto r = plot();
    return juce::jlimit ((double) -range, (double) range, (double) ((r.getCentreY() - y) / (r.getHeight() * 0.5f)) * range);
}

juce::RangedAudioParameter* OutputEqView::param (int band, const char* field) const
{
    return proc.state().getParameter (outeq::id (prefix, band, field));
}

float OutputEqView::value (int band, const char* field) const
{
    auto* p = param (band, field);
    return p->convertFrom0to1 (p->getValue());
}

void OutputEqView::set (int band, const char* field, float v)
{
    auto* p = param (band, field);
    p->setValueNotifyingHost (p->convertTo0to1 (v));
}

bool OutputEqView::usesGain (int type)
{
    return type == tp::OutputEqBand::bell || type == tp::OutputEqBand::lowShelf || type == tp::OutputEqBand::highShelf
           || type == tp::OutputEqBand::tiltShelf;
}

juce::Point<float> OutputEqView::dotOf (int band) const
{
    const int type = (int) value (band, "Type");
    return { xOf (value (band, "Freq")), yOf (usesGain (type) ? value (band, "Gain") : 0.0) };
}

int OutputEqView::bandAt (juce::Point<float> pos) const
{
    int best = -1;
    float bestDistance = 10.0f;
    for (int b = 0; b < tp::OutputEq::bands; ++b)
        if (value (b, "On") > 0.5f)
            if (const float d = dotOf (b).getDistanceFrom (pos); d < bestDistance)
            {
                best = b;
                bestDistance = d;
            }
    return best;
}

int OutputEqView::addBand (juce::Point<float> at)
{
    for (int b = 0; b < tp::OutputEq::bands; ++b)
        if (value (b, "On") < 0.5f)
        {
            const double freq = freqAt (at.x);
            const int type = freq < 50.0 ? tp::OutputEqBand::lowCut : freq > 12000.0 ? tp::OutputEqBand::highCut : tp::OutputEqBand::bell;
            for (const char* field : { "Type", "Freq", "Gain", "Byp", "On" })
                param (b, field)->beginChangeGesture();
            set (b, "Type", (float) type);
            set (b, "Freq", (float) freq);
            set (b, "Gain", type == tp::OutputEqBand::bell ? (float) gainAt (at.y) : 0.0f);
            set (b, "Byp", 0.0f);
            set (b, "On", 1.0f);
            for (const char* field : { "Type", "Freq", "Gain", "Byp", "On" })
                param (b, field)->endChangeGesture();
            return b;
        }
    return -1;
}

void OutputEqView::paint (juce::Graphics& g)
{
    const auto r = plot();
    g.setColour (theme::panel);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 8.0f);
    g.setColour (theme::background);
    g.fillRect (r);

    // the spectrum of the wet sound, behind everything: -96 ... 0 dBFS over the height; each pixel shows its loudest bin
    {
        const double rate = tap.sampleRate.load();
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
    const auto bands = bound.read();
    const double fs = tap.sampleRate.load();
    std::array<bool, tp::OutputEq::bands> on {};
    for (int b = 0; b < tp::OutputEq::bands; ++b)
        on[(size_t) b] = value (b, "On") > 0.5f;
    const int width = (int) r.getWidth();
    if (bands != drawn || on != drawnOn || fs != drawnRate || width != drawnWidth)
    {
        drawn = bands;
        drawnOn = on;
        drawnRate = fs;
        drawnWidth = width;
        for (int place = 0; place < 5; ++place)
        {
            auto& c = curves[(size_t) place];
            c.clear();
            bool used = false;
            for (const auto& band : bands)
                used = used || (band.enabled && band.placement == place);
            if (! used)
                continue;
            c.assign ((size_t) width + 1, 0.0f);
            for (const auto& band : bands)
                if (band.enabled && band.placement == place)
                    for (int i = 0; i <= width; ++i)
                        c[(size_t) i] += (float) tp::OutputEq::responseDb (band, freqAt (r.getX() + (float) i), fs);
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

    const bool eqIsOn = eqOn->load() > 0.5f;   // switched by the power button beside the page's EQ button
    for (int b = 0; b < tp::OutputEq::bands; ++b)
    {
        if (! on[(size_t) b])
            continue;
        const bool bypassed = value (b, "Byp") > 0.5f;
        const auto dot = dotOf (b);
        const auto colour = placeColours[juce::jlimit (0, 4, (int) value (b, "Place"))].withMultipliedAlpha (eqIsOn ? 1.0f : 0.4f);
        const juce::Rectangle<float> d (dot.x - 7.0f, dot.y - 7.0f, 14.0f, 14.0f);
        if (bypassed)
        {
            g.setColour (colour.withAlpha (0.5f));
            g.drawEllipse (d, 1.5f);
        }
        else
        {
            g.setColour (colour);
            g.fillEllipse (d);
        }
        g.setColour (bypassed ? theme::textDim : theme::onAccent);
        g.drawText (juce::String (b + 1), d, juce::Justification::centred);
    }
    g.setColour (theme::textDim);
    g.setFont (juce::FontOptions (13.0f));
    if (std::none_of (on.begin(), on.end(), [] (bool o) { return o; }))
        g.drawText ("Click to add a band", r, juce::Justification::centred);
    else if (! eqIsOn)
        g.drawText ("EQ off (the bands are kept)", r.withTrimmedBottom (r.getHeight() * 0.6f), juce::Justification::centred);
}

void OutputEqView::toggleBypass (int band)
{
    param (band, "Byp")->beginChangeGesture();
    set (band, "Byp", value (band, "Byp") > 0.5f ? 0.0f : 1.0f);
    param (band, "Byp")->endChangeGesture();
}

void OutputEqView::mouseDown (const juce::MouseEvent& e)
{
    if (e.getNumberOfClicks() == 1)
        justAdded = toggledByClick = -1;
    int b = bandAt (e.position);
    if (b < 0)
    {
        // a click on empty space makes a band there; holding the button down drags it at once
        if (e.mods.isPopupMenu() || ! plot().contains (e.position) || (b = addBand (e.position)) < 0)
            return;
        justAdded = b;
    }
    else if (e.mods.isPopupMenu())
        return showMenu (b);
    else if (e.mods.isAltDown())   // the old way to bypass still works
        return toggleBypass (b);
    dragging = b;
    dragFrom = e.position;
    startFreq = value (b, "Freq");
    startGain = value (b, "Gain");
    param (b, "Freq")->beginChangeGesture();
    param (b, "Gain")->beginChangeGesture();
}

void OutputEqView::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging < 0)
        return;
    const float scale = e.mods.isShiftDown() ? 0.1f : 1.0f;
    const auto r = plot();
    const auto moved = (e.position - dragFrom) * scale;
    set (dragging, "Freq", (float) juce::jlimit (20.0, 20000.0, startFreq * std::pow (1000.0, (double) (moved.x / r.getWidth()))));
    if (usesGain ((int) value (dragging, "Type")))
        set (dragging, "Gain", juce::jlimit (-range, range, startGain - moved.y / (r.getHeight() * 0.5f) * range));
}

void OutputEqView::mouseUp (const juce::MouseEvent& e)
{
    if (dragging < 0)
        return;
    param (dragging, "Freq")->endChangeGesture();
    param (dragging, "Gain")->endChangeGesture();
    // a plain click on a dot (no drag, not the click that made it): that band on/off
    if (! e.mouseWasDraggedSinceMouseDown() && e.getNumberOfClicks() == 1 && dragging != justAdded)
    {
        toggleBypass (dragging);
        toggledByClick = dragging;
    }
    dragging = -1;
}

// JUCE calls this after the second click's mouseUp
void OutputEqView::mouseDoubleClick (const juce::MouseEvent& e)
{
    const int b = bandAt (e.position);
    if (b < 0 || b == justAdded)
        return;   // a double-click on empty space makes one band, as before
    if (b == toggledByClick)
        toggleBypass (b);   // the first click switched it: back as it was, so Undo brings it back the same
    param (b, "On")->beginChangeGesture();
    set (b, "On", 0.0f);
    param (b, "On")->endChangeGesture();
    justAdded = toggledByClick = -1;
}

void OutputEqView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    const int b = bandAt (e.position);
    if (b < 0)
        return;
    const float step = wheel.deltaY * (e.mods.isShiftDown() ? 0.2f : 2.0f);
    param (b, "Q")->beginChangeGesture();
    set (b, "Q", juce::jlimit (0.1f, 10.0f, value (b, "Q") * std::exp (step)));
    param (b, "Q")->endChangeGesture();
}

void OutputEqView::showMenu (int band)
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
    menu.addSubMenu ("Slope", slopes, type == tp::OutputEqBand::lowCut || type == tp::OutputEqBand::highCut);
    menu.addSubMenu ("Placement", places);
    menu.addItem (1, "Bypass", true, value (band, "Byp") > 0.5f);
    menu.addItem (2, "Remove");
    juce::Component::SafePointer<OutputEqView> safe (this);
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
