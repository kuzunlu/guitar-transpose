#include "TremoloPage.h"

#include "Theme.h"

using namespace gt;

namespace
{
const juce::Colour rightColour = theme::early;   // the right side, as on the other views
} // namespace

// ================================================================================================ TremoloDisplay

TremoloDisplay::TremoloDisplay (TransposeProcessor& p) : trem (p.tremoloSection())
{
    setTooltip ("What the tremolo does\nLeft: one cycle of the wave as a volume curve (top = full volume). The dots show where "
                "each side is now (yellow: left, blue: right). Harmonic: yellow is the lows, blue the highs. Pan: up is "
                "right, down is left.\nRight: the volume of the last 3 seconds. The small ticks at the bottom are the picks "
                "it heard (used by Restart on pick and Rise).");
}

TremoloDisplay::~TremoloDisplay()
{
    trem.viewWanted = false;
}

void TremoloDisplay::setViewOn (bool on)
{
    viewOn = on;
    updateRunning();
    repaint();
}

void TremoloDisplay::visibilityChanged()
{
    updateRunning();
}

void TremoloDisplay::updateRunning()
{
    const bool run = viewOn && isShowing();
    trem.viewWanted = run;
    if (run)
        startTimerHz (30);
    else
        stopTimer();
}

void TremoloDisplay::resized()
{
    auto r = getLocalBounds().reduced (10);
    waveArea = r.removeFromLeft (juce::jmin (r.getWidth() / 3, r.getHeight() * 2));
    r.removeFromLeft (12);
    historyArea = r;
    columns.assign ((size_t) juce::jmax (1, historyArea.getWidth()), Column {});
    next = 0;
    columnFill = 0.0;
}

void TremoloDisplay::timerCallback()
{
    const double fs = trem.viewSampleRate.load();
    const double perColumn = historySeconds / (double) columns.size();
    bool any = false;
    const auto scope = trem.frameFifo.read (trem.frameFifo.getNumReady());
    for (int part = 0; part < 2; ++part)
    {
        const int start = part == 0 ? scope.startIndex1 : scope.startIndex2;
        const int count = part == 0 ? scope.blockSize1 : scope.blockSize2;
        for (int k = 0; k < count; ++k)
        {
            const auto& f = trem.frames[(size_t) (start + k)];
            building.left = building.left < 0.0f ? f.gainLeft : juce::jmin (building.left, f.gainLeft);
            building.right = building.right < 0.0f ? f.gainRight : juce::jmin (building.right, f.gainRight);
            building.pick = building.pick || f.pick;
            dotCycles = f.cycles;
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
    // live: frames came in the last half second (the section is on and audio runs); otherwise the history stands still
    quietTicks = any ? 0 : quietTicks + 1;
    live = quietTicks < 15;
    repaint();
}

void TremoloDisplay::paint (juce::Graphics& g)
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
    const auto p = trem.currentParams();
    const bool pan = p.type == tp::TremoloParams::pan, harmonic = p.type == tp::TremoloParams::harmonic;
    g.setFont (juce::FontOptions (11.0f));

    // ---- one cycle
    {
        auto r = waveArea.toFloat();
        g.setColour (theme::panelLight);
        g.fillRoundedRectangle (r, 6.0f);
        auto plot = r.reduced (8.0f, 16.0f);
        g.setColour (theme::textDim.withAlpha (0.35f));
        for (float v : { 0.0f, 0.5f, 1.0f })
            g.fillRect (juce::Rectangle<float> (plot.getX(), plot.getBottom() - v * plot.getHeight(), plot.getWidth(), 1.0f));
        g.setColour (theme::textDim);
        g.drawText (pan ? "One cycle (up: right, down: left)" : harmonic ? "One cycle (yellow: lows, blue: highs)" : "One cycle",
                    r.withHeight (16.0f).translated (8.0f, 0.0f), juce::Justification::centredLeft);

        const double d = p.depth, b = p.balance;
        const int cyclesShown = p.shape == tp::lfo::random ? 4 : 1;
        auto valueAt = [&] (double c, bool highs)
        {
            const double w = tp::lfo::wave (p.shape, c, p.smooth, p.symmetry);
            if (pan)
                return 0.5 + 0.5 * d * (2.0 * w - 1.0);
            if (harmonic)
                return highs ? 1.0 - d * juce::jmin (1.0, 1.0 + b) * w : 1.0 - d * juce::jmin (1.0, 1.0 - b) * (1.0 - w);
            return tp::TremoloEngine::volume (p.type, d, w);
        };
        auto pointAt = [&] (double c, bool highs)
        {
            return juce::Point<float> (plot.getX() + (float) (c / cyclesShown) * plot.getWidth(),
                                       plot.getBottom() - (float) valueAt (c, highs) * plot.getHeight());
        };
        for (int curve = 0; curve < (harmonic ? 2 : 1); ++curve)
        {
            juce::Path path;
            const int steps = (int) plot.getWidth();
            for (int i = 0; i <= steps; ++i)
            {
                const auto pt = pointAt ((double) i / steps * cyclesShown, curve == 1);
                i == 0 ? path.startNewSubPath (pt) : path.lineTo (pt);
            }
            g.setColour (curve == 0 ? theme::accent : rightColour);
            g.strokePath (path, juce::PathStrokeType (2.0f));
        }
        if (live && p.shape != tp::lfo::random)
        {
            auto dot = [&] (double c, juce::Colour colour, bool highs)
            {
                const auto pt = pointAt (c - std::floor (c), highs);
                g.setColour (colour);
                g.fillEllipse (juce::Rectangle<float> (9.0f, 9.0f).withCentre (pt));
            };
            if (harmonic)
                dot (dotCycles, rightColour, true);
            else if (p.stereoPhase > 0.0f && ! pan)
                dot (dotCycles + p.stereoPhase, rightColour, false);
            dot (dotCycles, theme::accent, false);
        }
    }

    // ---- the last 3 seconds
    {
        auto r = historyArea.toFloat();
        g.setColour (theme::panelLight);
        g.fillRoundedRectangle (r, 6.0f);
        auto plot = r.reduced (0.0f, 16.0f);
        const float top = pan ? 1.45f : 1.0f;   // Pan lifts one side by up to 3 dB
        g.setColour (theme::textDim.withAlpha (0.35f));
        for (float v : { 0.0f, 0.5f, 1.0f })
            g.fillRect (juce::Rectangle<float> (plot.getX(), plot.getBottom() - v / top * plot.getHeight(), plot.getWidth(), 1.0f));
        g.setColour (theme::textDim);
        g.drawText ("Volume, last 3 seconds", r.withHeight (16.0f).translated (8.0f, 0.0f), juce::Justification::centredLeft);
        g.drawText ("100 %", r.withHeight (16.0f).withTrimmedRight (6.0f), juce::Justification::centredRight);

        const int n = (int) columns.size();
        for (int side = 1; side >= 0; --side)
        {
            juce::Path path;
            bool drawing = false, differs = false;
            for (int i = 0; i < n; ++i)
            {
                const auto& c = columns[(size_t) ((next + i) % n)];
                const float v = side == 0 ? c.left : c.right;
                if (v < 0.0f)
                {
                    drawing = false;
                    continue;
                }
                differs = differs || std::abs (c.left - c.right) > 0.01f;
                const juce::Point<float> pt (plot.getX() + (float) i, plot.getBottom() - juce::jlimit (0.0f, 1.0f, v / top) * plot.getHeight());
                drawing ? path.lineTo (pt) : path.startNewSubPath (pt);
                drawing = true;
            }
            if (side == 1 && ! differs)
                continue;   // both sides the same: one line
            g.setColour (side == 0 ? theme::accent : rightColour);
            g.strokePath (path, juce::PathStrokeType (1.8f));
        }
        g.setColour (theme::accent.withAlpha (0.8f));
        for (int i = 0; i < n; ++i)
            if (columns[(size_t) ((next + i) % n)].pick)
                g.fillRect (juce::Rectangle<float> (plot.getX() + (float) i, r.getBottom() - 10.0f, 2.0f, 8.0f));
    }
}

// ================================================================================================ TremoloPage

TremoloPage::TremoloPage (TransposeProcessor& p)
    : proc (p), display (p), grid (p.state(), 4), meter (p, TransposeProcessor::levelTremolo)
{
    auto& state = proc.state();
    tremOn.setTooltip ("Tremolo on/off\nThe volume goes up and down in a steady pulse. It comes after the Doubler and before "
                       "the Delay and Reverb, so the echoes repeat the pulsing. Off, it uses no CPU. It never adds delay.");
    onAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, "tremOn", tremOn);
    addAndMakeVisible (tremOn);

    type.addItemList (state.getParameter ("tmType")->getAllValueStrings(), 1);
    type.setTooltip ("Type\nStandard: a clean volume pulse.\nOptical: like old amps with a lamp and a light cell: the volume "
                     "drops fast and comes back slowly, a soft throb.\nBias: like a tube amp's bias tremolo: the volume moves "
                     "in steps that sound even to the ear, with a little warmth on the loud part.\nHarmonic: the lows and the "
                     "highs take turns (when one is loud the other is quiet), a swirling, almost phaser-like sound. It has "
                     "its own settings on the right.\nPan: the sound moves between left and right (a mono track gets Standard).");
    typeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, "tmType", type);
    addAndMakeVisible (type);

    sectionPresets.setTooltip ("Tremolo presets\nSave or load only the Tremolo's settings; the other sections stay.");
    sectionPresets.onClick = [this] { gt::showSectionPresetMenu (proc, sectionPresets, "Tremolo"); };
    addAndMakeVisible (sectionPresets);
    viewOn.setTooltip ("View on/off\nThe live picture of the tremolo. Off: nothing is drawn or measured, so it uses no CPU.");
    viewAttachment = std::make_unique<juce::ParameterAttachment> (*state.getParameter ("tmView"),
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

    // ---- speed and depth
    grid.addSlider ("tmRate", "Rate", "Rate\nHow many pulses per second (Hz). Not used while Sync is on.");
    grid.addCombo ("tmSync", "Sync", "Sync\nLocks the pulse to the song's tempo: one cycle every this note value (D = dotted, "
                                     "T = triplet). While the song plays, the pulse sits on the beat. Off: Rate sets the speed.");
    grid.addSlider ("tmDepth", "Depth", "Depth\nHow far the volume goes down. 0 % = no change. 100 % = down to silence.");
    grid.addCombo ("tmShape", "Shape", "Shape\nThe form of the pulse.\nSine: smooth and round. Triangle: even up and down. "
                                       "Square: on/off, a choppy stutter. Ramp up: fades in, then drops. Ramp down: drops, "
                                       "then fades out. Random: a new level every cycle.");
    grid.addSlider ("tmSmooth", "Smooth", "Smooth\nRounds the hard edges of Square, the ramps and Random. 0 % = hard "
                                          "chops, 100 % = soft.");
    grid.nextColumn();
    // ---- the wave's form and the stereo
    grid.addSlider ("tmSymmetry", "Symmetry", "Symmetry\nMoves the quietest point of the wave earlier (-) or later (+) in "
                                              "the cycle. With Square it changes how long the sound stays on.");
    grid.addSlider ("tmPhase", "Phase", "Phase\nWhere in the wave the pulse starts. With Sync: where it sits against the beat. "
                                        "With Restart on pick: where it starts at each pick.");
    grid.addSlider ("tmStereo", "Stereo", "Stereo phase\nHow far the right side runs ahead of the left. 0 = both together. "
                                          "180 = they take turns (one loud while the other is quiet). Not used by Pan.");
    grid.addSlider ("tmOutput", "Output", "Output level\nThe level coming out of the section.");
    grid.nextColumn();
    // ---- playing
    grid.addToggle ("tmRestart", "Restart on pick", "Restart on pick\nThe wave starts again from its top every time you pick "
                                                    "a note, so every note gets the same pulse. (With Sync, the pulse no "
                                                    "longer sits on the beat, but its speed still follows the tempo.)");
    grid.addSlider ("tmRise", "Rise", "Rise\nAfter each pick, the depth grows from nothing to full over this time: the note "
                                      "starts clean and the tremolo comes in. 0 = off.");
    grid.addSlider ("tmSens", "Sensitivity", "Sensitivity\nHow loud your playing counts for the pick detection and the "
                                             "Dynamics controls. Turn it up for a quiet guitar.");
    grid.addSlider ("tmEnvDepth", "Dyn > Depth", "Dynamics to depth\n+: the harder you play, the deeper the tremolo. -: "
                                                 "the harder you play, the less tremolo, so it comes in as the note dies away.");
    grid.addSlider ("tmEnvRate", "Dyn > Rate", "Dynamics to rate\n+: the harder you play, the faster the pulse (up to 4 "
                                               "times). -: slower. Not used while Sync is on.");
    grid.nextColumn();
    // ---- Harmonic only
    grid.addSlider ("tmCrossover", "Crossover", "Crossover (Harmonic)\nWhere the sound is split into lows and highs. "
                                                "Lower: more of the guitar moves with the highs. Around 500-1000 Hz is "
                                                "the classic sound.");
    grid.addCombo ("tmSplit", "Split", "Split (Harmonic)\nVintage: a gentle split (12 dB per octave), the lows and highs "
                                       "overlap, like old amps. Clean: a sharp split (24 dB per octave), a clearer swirl.");
    grid.addSlider ("tmBalance", "Balance", "Balance (Harmonic)\nWhere the movement is. 0 = the lows and highs move "
                                            "the same amount. -: only the lows move. +: only the highs move.");

    // later, on the message loop: JUCE tells this listener before the stored value has changed
    for (const char* id : { "tmType", "tmSync", "tmShape" })
    {
        auto& w = *watchers.emplace_back (std::make_unique<juce::ParameterAttachment> (*state.getParameter (id), [this] (float) { triggerAsyncUpdate(); }));
        juce::ignoreUnused (w);
    }
    updateUsed();
}

void TremoloPage::updateUsed()
{
    const auto p = proc.tremoloSection().currentParams();
    const bool harmonic = p.type == tp::TremoloParams::harmonic, synced = p.syncBeats > 0.0;
    for (const char* id : { "tmCrossover", "tmSplit", "tmBalance" })
        grid.setShown (id, harmonic);
    grid.setUsed ("tmRate", ! synced);
    grid.setUsed ("tmEnvRate", ! synced);
    grid.setUsed ("tmSmooth", p.shape == tp::lfo::square || p.shape == tp::lfo::rampUp || p.shape == tp::lfo::rampDown
                                  || p.shape == tp::lfo::random);
    grid.setUsed ("tmSymmetry", p.shape != tp::lfo::random);
    grid.setUsed ("tmStereo", p.type != tp::TremoloParams::pan);
    repaint();
}

void TremoloPage::visibilityChanged()
{
    display.visibilityChanged();
    meter.visibilityChanged();
}

void TremoloPage::paint (juce::Graphics& g)
{
    g.setColour (theme::panel);
    g.fillRoundedRectangle (header.toFloat(), 8.0f);
}

void TremoloPage::resized()
{
    auto r = getLocalBounds();
    header = r.removeFromTop (40);
    auto h = header.reduced (10, 6);
    tremOn.setBounds (h.removeFromLeft (118));
    h.removeFromLeft (8);
    type.setBounds (h.removeFromLeft (130));
    h.removeFromLeft (8);
    sectionPresets.setBounds (h.removeFromLeft (76));
    h.removeFromLeft (8);
    viewOn.setBounds (h.removeFromLeft (64));
    meter.setBounds (h.removeFromLeft (110).reduced (0, 2));

    r.removeFromTop (8);
    grid.setBounds (r.removeFromBottom (ControlGrid::rowsPerColumn * ControlGrid::rowHeight));
    display.setBounds (r.withTrimmedBottom (12));
}
