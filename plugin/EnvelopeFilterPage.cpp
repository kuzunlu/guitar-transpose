#include "EnvelopeFilterPage.h"

#include "Theme.h"

using namespace gt;

namespace
{
const juce::Colour rightColour = theme::early;
constexpr double lowestHz = 20.0, highestHz = 20000.0;
constexpr float topDb = 30.0f;   // the curve's scale: +-30 dB

float logPosition (double freq) { return (float) (std::log (freq / lowestHz) / std::log (highestHz / lowestHz)); }
} // namespace

// ================================================================================================ EnvelopeFilterDisplay

EnvelopeFilterDisplay::EnvelopeFilterDisplay (TransposeProcessor& p) : filter (p.envelopeFilterSection())
{
    setTooltip ("What the filter does\nTop: the filter's curve right now (yellow; blue is the right side when it differs). "
                "The shaded band is the sweep range, from From to To; the line is where the filter is now.\nBottom: where "
                "the filter was over the last 3 seconds (low notes at the bottom, high at the top).\nRight: the envelope, "
                "how hard you play after Sensitivity. Full = the filter goes all the way to To.");
}

EnvelopeFilterDisplay::~EnvelopeFilterDisplay()
{
    filter.viewWanted = false;
}

void EnvelopeFilterDisplay::setViewOn (bool on)
{
    viewOn = on;
    updateRunning();
    repaint();
}

void EnvelopeFilterDisplay::visibilityChanged()
{
    updateRunning();
}

void EnvelopeFilterDisplay::updateRunning()
{
    const bool run = viewOn && isShowing();
    filter.viewWanted = run;
    if (run)
        startTimerHz (30);
    else
        stopTimer();
}

void EnvelopeFilterDisplay::resized()
{
    auto r = getLocalBounds().reduced (10);
    envelopeArea = r.removeFromRight (40);
    r.removeFromRight (10);
    historyArea = r.removeFromBottom (juce::jmax (40, r.getHeight() / 3));
    r.removeFromBottom (8);
    curveArea = r;
    columns.assign ((size_t) juce::jmax (1, historyArea.getWidth()), Column {});
    next = 0;
    columnFill = 0.0;
}

float EnvelopeFilterDisplay::xOf (double freq) const
{
    return (float) curveArea.getX() + logPosition (freq) * (float) curveArea.getWidth();
}

void EnvelopeFilterDisplay::timerCallback()
{
    const double fs = filter.viewSampleRate.load();
    const double perColumn = historySeconds / (double) columns.size();
    bool any = false;
    const auto scope = filter.frameFifo.read (filter.frameFifo.getNumReady());
    for (int part = 0; part < 2; ++part)
    {
        const int start = part == 0 ? scope.startIndex1 : scope.startIndex2;
        const int count = part == 0 ? scope.blockSize1 : scope.blockSize2;
        for (int k = 0; k < count; ++k)
        {
            const auto& f = filter.frames[(size_t) (start + k)];
            building = { f.freqLeft, f.freqRight };
            freqLeft = f.freqLeft;
            freqRight = f.freqRight;
            envelope = f.envelope;
            any = true;
            columnFill += f.samples / fs;
            while (columnFill >= perColumn)
            {
                columns[(size_t) next] = building;
                next = (next + 1) % (int) columns.size();
                columnFill -= perColumn;
            }
        }
    }
    // live: frames came in the last half second (the section is on and audio runs); otherwise the history stands still
    quietTicks = any ? 0 : quietTicks + 1;
    live = quietTicks < 15;
    if (! live)
        envelope = 0.0f;
    repaint();
}

void EnvelopeFilterDisplay::paint (juce::Graphics& g)
{
    g.setColour (theme::panel);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 8.0f);
    if (! viewOn)
    {
        g.setColour (theme::textDim);
        g.setFont (juce::FontOptions (13.0f));
        g.drawText ("View off", getLocalBounds(), juce::Justification::centred);
        return;
    }
    const auto p = filter.currentParams();
    const double fs = filter.viewSampleRate.load();
    g.setFont (juce::FontOptions (11.0f));

    // ---- the curve
    auto r = curveArea.toFloat();
    g.setColour (theme::panelLight);
    g.fillRoundedRectangle (r, 6.0f);
    const float lo = juce::jmin (xOf (p.fromHz), xOf (p.toHz)), hi = juce::jmax (xOf (p.fromHz), xOf (p.toHz));
    g.setColour (theme::accent.withAlpha (0.08f));
    g.fillRect (juce::Rectangle<float> (lo, r.getY(), juce::jmax (2.0f, hi - lo), r.getHeight()));
    g.setColour (theme::textDim.withAlpha (0.3f));
    for (double f : { 100.0, 1000.0, 10000.0 })
        g.fillRect (juce::Rectangle<float> (xOf (f), r.getY(), 1.0f, r.getHeight()));
    const float zeroY = r.getCentreY();
    g.fillRect (juce::Rectangle<float> (r.getX(), zeroY, r.getWidth(), 1.0f));
    g.setColour (theme::textDim);
    for (auto [f, text] : { std::pair { 100.0, "100" }, std::pair { 1000.0, "1k" }, std::pair { 10000.0, "10k" } })
        g.drawText (text, juce::Rectangle<float> (xOf (f) + 3.0f, r.getBottom() - 16.0f, 40.0f, 14.0f), juce::Justification::centredLeft);
    g.drawText ("From", juce::Rectangle<float> (xOf (p.fromHz) + 3.0f, r.getY() + 2.0f, 40.0f, 14.0f), juce::Justification::centredLeft);
    g.drawText ("To", juce::Rectangle<float> (xOf (p.toHz) + 3.0f, r.getY() + 2.0f, 40.0f, 14.0f), juce::Justification::centredLeft);

    auto curve = [&] (double cutoff, juce::Colour colour)
    {
        juce::Path path;
        const int steps = (int) r.getWidth();
        for (int i = 0; i <= steps; ++i)
        {
            const double f = lowestHz * std::pow (highestHz / lowestHz, (double) i / steps);
            const float db = juce::jlimit (-topDb, topDb, (float) tp::EnvelopeFilterEngine::responseDb (p, cutoff, f, fs));
            const juce::Point<float> pt (r.getX() + (float) i, zeroY - db / topDb * r.getHeight() * 0.5f);
            i == 0 ? path.startNewSubPath (pt) : path.lineTo (pt);
        }
        g.setColour (colour);
        g.strokePath (path, juce::PathStrokeType (2.0f));
        g.setColour (colour.withAlpha (0.6f));
        g.fillRect (juce::Rectangle<float> (xOf (cutoff), r.getY(), 1.5f, r.getHeight()));
    };
    // while it is off: where it would sit with no playing
    const double restLeft = live ? freqLeft : tp::EnvelopeFilterEngine::frequencyAt (p, p.control == tp::EnvelopeFilterParams::pedal ? p.pedalPosition
                                                                                         : p.control == tp::EnvelopeFilterParams::envelope && p.down ? 1.0 : 0.0);
    if (live && std::abs (std::log (freqRight / freqLeft)) > 0.01)
        curve (freqRight, rightColour);
    curve (restLeft, theme::accent);

    // ---- where it was
    auto h = historyArea.toFloat();
    g.setColour (theme::panelLight);
    g.fillRoundedRectangle (h, 6.0f);
    g.setColour (theme::textDim);
    g.drawText ("Filter, last 3 seconds (the sweep range, low at the bottom)", h.withHeight (14.0f).translated (6.0f, 1.0f),
                juce::Justification::centredLeft);
    // the sweep range fills the height (a little room above and below)
    const double bottomHz = juce::jmin (p.fromHz, p.toHz) / 1.15, topHz = juce::jmax (p.fromHz, p.toHz) * 1.15;
    auto yOf = [&] (float f)
    {
        const float pos = (float) (std::log (f / bottomHz) / std::log (topHz / bottomHz));
        return h.getBottom() - 2.0f - juce::jlimit (0.0f, 1.0f, pos) * (h.getHeight() - 4.0f);
    };
    const int n = (int) columns.size();
    for (int side = 1; side >= 0; --side)
    {
        juce::Path path;
        bool drawing = false, differs = false;
        for (int i = 0; i < n; ++i)
        {
            const auto& c = columns[(size_t) ((next + i) % n)];
            const float f = side == 0 ? c.left : c.right;
            if (f <= 0.0f)
            {
                drawing = false;
                continue;
            }
            differs = differs || std::abs (std::log (c.left / c.right)) > 0.01f;
            const juce::Point<float> pt (h.getX() + (float) i, yOf (f));
            drawing ? path.lineTo (pt) : path.startNewSubPath (pt);
            drawing = true;
        }
        if (side == 1 && ! differs)
            continue;
        g.setColour (side == 0 ? theme::accent : rightColour);
        g.strokePath (path, juce::PathStrokeType (1.8f));
    }

    // ---- the envelope
    auto e = envelopeArea.toFloat();
    g.setColour (theme::textDim);
    g.drawText ("ENV", e.removeFromBottom (14.0f), juce::Justification::centred);
    g.setColour (theme::panelLight);
    g.fillRoundedRectangle (e, 4.0f);
    g.setColour (p.control == tp::EnvelopeFilterParams::envelope ? theme::accent : theme::textDim);
    g.fillRoundedRectangle (e.withTop (e.getBottom() - envelope * e.getHeight()), 4.0f);
}

// ================================================================================================ EnvelopeFilterPage

EnvelopeFilterPage::EnvelopeFilterPage (TransposeProcessor& p)
    : proc (p), display (p), grid (p.state(), 4), meter (p, TransposeProcessor::levelFilter)
{
    auto& state = proc.state();
    filterOn.setTooltip ("Envelope filter on/off\nA filter that moves: with your playing (an envelope filter), with a wave "
                         "(an auto wah) or with a pedal. It comes right after the Compressor. Off, it uses no CPU. It never "
                         "adds delay.");
    onAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, "envFilterOn", filterOn);
    addAndMakeVisible (filterOn);

    control.addItemList (state.getParameter ("efControl")->getAllValueStrings(), 1);
    control.setTooltip ("Control\nWhat moves the filter.\nEnvelope: your playing. Pick harder and the filter opens further "
                        "(the funk 'quack').\nLFO: a steady wave (an auto wah).\nPedal: the Pedal control. Use MIDI Learn on "
                        "it with an expression pedal and it works like a wah pedal.");
    controlAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, "efControl", control);
    addAndMakeVisible (control);

    sectionPresets.setTooltip ("Envelope filter presets\nSave or load only the Envelope filter's settings; the other sections stay.");
    sectionPresets.onClick = [this] { gt::showSectionPresetMenu (proc, sectionPresets, "Envelope Filter"); };
    addAndMakeVisible (sectionPresets);
    viewOn.setTooltip ("View on/off\nThe live picture of the filter. Off: nothing is drawn or measured, so it uses no CPU.");
    viewAttachment = std::make_unique<juce::ParameterAttachment> (*state.getParameter ("efView"),
                                                                  [this] (float v)
                                                                  {
                                                                      viewOn.setToggleState (v > 0.5f, juce::dontSendNotification);
                                                                      display.setViewOn (v > 0.5f);
                                                                  });
    viewOn.onClick = [this] { viewAttachment->setValueAsCompleteGesture (viewOn.getToggleState() ? 1.0f : 0.0f); };
    viewAttachment->sendInitialUpdate();
    addAndMakeVisible (viewOn);
    addAndMakeVisible (meter);
    addAndMakeVisible (display);
    addAndMakeVisible (grid);

    // ---- the filter
    grid.addCombo ("efType", "Type", "Type\nWah: a narrow, vocal peak, like a wah pedal.\nLow pass: lets the lows through, "
                                     "the classic envelope filter.\nBand pass: only a band around the filter, thin and nasal.\n"
                                     "High pass: takes the lows away.\nPeak: lifts a band, the rest stays.\nNotch: cuts a "
                                     "narrow band, a hollow, phaser-like sound.");
    grid.addCombo ("efSlope", "Slope", "Slope\n12 dB: gentle. 24 dB: steeper, a stronger effect. Only for Low pass, Band "
                                       "pass and High pass.");
    grid.addSlider ("efResonance", "Resonance", "Resonance\nA peak at the filter's frequency. More = a sharper, more vocal "
                                                "sound. High settings can get loud.");
    grid.addSlider ("efDrive", "Drive", "Drive\nDirt before the filter: soft clipping that adds grit and sustain. 0 = clean.");
    grid.addSlider ("efMix", "Mix", "Mix\nHow much filtered sound against the original. Below 100 % some of the plain guitar "
                                    "stays in.");
    grid.nextColumn();
    // ---- the range
    grid.addSlider ("efFrom", "From", "From\nWhere the filter sits when you are not playing (Envelope), at the bottom of "
                                      "the wave (LFO) or with the pedal back (Pedal).");
    grid.addSlider ("efTo", "To", "To\nWhere the filter goes when you play hard (Envelope), at the top of the wave (LFO) or "
                                  "with the pedal down (Pedal). It may be lower than From: then it sweeps down.");
    grid.addSlider ("efPedal", "Pedal", "Pedal\nWith Control Pedal: where the filter sits between From and To. Right-click > "
                                        "MIDI Learn and move an expression pedal to play it like a wah pedal.");
    grid.addSlider ("efStereo", "Stereo", "Stereo phase\nHow far the right side's wave runs ahead of the left (Control LFO). "
                                          "180 = while one side is open the other is closed.");
    grid.addSlider ("efOutput", "Output", "Output level\nThe level coming out of the section.");
    grid.nextColumn();
    // ---- the envelope
    grid.addSlider ("efSens", "Sensitivity", "Sensitivity\nHow much your playing moves the filter. Turn it up for a quiet "
                                             "guitar or soft playing; down if the filter always goes all the way.");
    grid.addSlider ("efAttack", "Attack", "Attack\nHow fast the filter opens when you pick. Short = a sharp 'quack'. Long = a "
                                          "slow swell.");
    grid.addSlider ("efRelease", "Release", "Release\nHow fast the filter closes again as the note gets quieter.");
    grid.addCombo ("efDirection", "Direction", "Direction\nUp: playing harder moves the filter toward To. Down: toward From, "
                                               "so loud notes sound darker.");
    grid.nextColumn();
    // ---- the LFO
    grid.addCombo ("efLfoShape", "LFO shape", "LFO shape\nThe form of the wave that moves the filter (Control LFO). Random "
                                              "jumps to a new place every cycle: the 'talking robot' sound.");
    grid.addSlider ("efLfoSmooth", "LFO smooth", "LFO smooth\nRounds the steps of Square, the ramps and Random. 0 % = hard "
                                                 "jumps, 100 % = slow glides.");
    grid.addSlider ("efLfoRate", "LFO rate", "LFO rate\nHow many sweeps per second (Hz). Not used while LFO sync is on.");
    grid.addCombo ("efLfoSync", "LFO sync", "LFO sync\nLocks the sweep to the song's tempo: one cycle every this note value "
                                            "(D = dotted, T = triplet). Off: LFO rate sets the speed.");
    grid.addSlider ("efLfoPhase", "LFO phase", "LFO phase\nWhere in the wave the sweep starts. With LFO sync: where it sits "
                                               "against the beat.");

    // later, on the message loop: JUCE tells this listener before the stored value has changed
    for (const char* id : { "efControl", "efType", "efLfoSync", "efLfoShape" })
        watchers.emplace_back (std::make_unique<juce::ParameterAttachment> (*state.getParameter (id), [this] (float) { triggerAsyncUpdate(); }));
    updateUsed();
}

void EnvelopeFilterPage::updateUsed()
{
    const auto p = proc.envelopeFilterSection().currentParams();
    const bool env = p.control == tp::EnvelopeFilterParams::envelope, lfo = p.control == tp::EnvelopeFilterParams::lfoControl;
    for (const char* id : { "efSens", "efAttack", "efRelease", "efDirection" })
        grid.setUsed (id, env);
    for (const char* id : { "efLfoShape", "efLfoSync", "efLfoPhase", "efStereo" })
        grid.setUsed (id, lfo);
    grid.setUsed ("efLfoRate", lfo && p.lfoSyncBeats <= 0.0);
    grid.setUsed ("efLfoSmooth", lfo && p.lfoShape != tp::lfo::sine && p.lfoShape != tp::lfo::triangle);
    grid.setUsed ("efPedal", p.control == tp::EnvelopeFilterParams::pedal);
    grid.setUsed ("efSlope", p.type == tp::EnvelopeFilterParams::lowPass || p.type == tp::EnvelopeFilterParams::bandPass
                                 || p.type == tp::EnvelopeFilterParams::highPass);
}

void EnvelopeFilterPage::visibilityChanged()
{
    display.visibilityChanged();
    meter.visibilityChanged();
}

void EnvelopeFilterPage::paint (juce::Graphics& g)
{
    g.setColour (theme::panel);
    g.fillRoundedRectangle (header.toFloat(), 8.0f);
}

void EnvelopeFilterPage::resized()
{
    auto r = getLocalBounds();
    header = r.removeFromTop (40);
    auto h = header.reduced (10, 6);
    filterOn.setBounds (h.removeFromLeft (164));
    h.removeFromLeft (8);
    control.setBounds (h.removeFromLeft (120));
    h.removeFromLeft (8);
    sectionPresets.setBounds (h.removeFromLeft (76));
    h.removeFromLeft (8);
    viewOn.setBounds (h.removeFromLeft (64));
    meter.setBounds (h.removeFromLeft (110).reduced (0, 2));

    r.removeFromTop (8);
    grid.setBounds (r.removeFromBottom (ControlGrid::rowsPerColumn * ControlGrid::rowHeight));
    display.setBounds (r.withTrimmedBottom (12));
}
