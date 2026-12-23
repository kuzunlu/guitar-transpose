#include "FuzzPage.h"

#include "Theme.h"

using namespace gt;

// ================================================================================================ FuzzDisplay

FuzzDisplay::FuzzDisplay (TransposeProcessor& p) : fuzz (p.fuzzSection())
{
    setTooltip ("What the fuzz does\nLeft: the wave of your guitar (blue) and of the fuzz (yellow), both drawn at full "
                "height. When the top and the bottom of the yellow wave are not equally wide, you hear warmth (even "
                "harmonics).\nRight: the last 3 seconds. Blue: how loud you play. Yellow: how much warmth there is; it climbs "
                "while Bloom comes in, and reaches the top when Starve chokes the note. Dark: the gate is closed.");
}

FuzzDisplay::~FuzzDisplay()
{
    fuzz.viewWanted = false;
}

void FuzzDisplay::setViewOn (bool on)
{
    viewOn = on;
    updateRunning();
    repaint();
}

void FuzzDisplay::visibilityChanged()
{
    updateRunning();
}

void FuzzDisplay::updateRunning()
{
    const bool run = viewOn && isShowing();
    fuzz.viewWanted = run;
    if (run)
        startTimerHz (30);
    else
        stopTimer();
}

void FuzzDisplay::resized()
{
    auto r = getLocalBounds().reduced (10);
    waveArea = r.removeFromLeft (r.getWidth() * 2 / 5);
    r.removeFromLeft (12);
    historyArea = r;
    columns.assign ((size_t) juce::jmax (1, historyArea.getWidth()), Column {});
    next = 0;
    columnFill = 0.0;
}

void FuzzDisplay::timerCallback()
{
    const double fs = fuzz.viewSampleRate.load();
    const auto length = (size_t) (waveSeconds * fs);
    if (ringIn.size() != 3 * length)
    {
        ringIn.assign (3 * length, 0.0f);
        ringOut.assign (3 * length, 0.0f);
        ringPos = 0;
    }
    const double perColumn = historySeconds / (double) columns.size();
    bool any = false;
    const auto scope = fuzz.frameFifo.read (fuzz.frameFifo.getNumReady());
    for (int part = 0; part < 2; ++part)
    {
        const int start = part == 0 ? scope.startIndex1 : scope.startIndex2;
        const int count = part == 0 ? scope.blockSize1 : scope.blockSize2;
        for (int k = 0; k < count; ++k)
        {
            const auto& f = fuzz.frames[(size_t) (start + k)];
            any = true;
            for (int i = 0; i < f.samples; ++i)
            {
                ringIn[ringPos] = f.in[(size_t) i];
                ringOut[ringPos] = f.out[(size_t) i];
                ringPos = (ringPos + 1) % ringIn.size();
            }
            // the level falls slowly on the screen, or every swing of a low string would show as a spike
            shownLevel = juce::jmax (f.input, shownLevel - 200.0f * (float) (f.samples / fs));
            building.input = juce::jmax (building.input, shownLevel);
            building.warmth = f.warmth;
            building.gate = f.gate;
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
    if (any)
    {
        // the picture starts where the guitar's wave climbs through zero after its lowest point, so it stands still
        const auto size = ringIn.size();
        auto at = [&] (const std::vector<float>& ring, size_t i) { return ring[(ringPos + i) % size]; };
        size_t from = 0;
        for (size_t i = 1; i < 2 * length; ++i)
            if (at (ringIn, i) < at (ringIn, from))
                from = i;
        while (from < 2 * length && at (ringIn, from) < 0.0f)
            ++from;
        from = juce::jmin (from, 2 * length - 1);
        shownIn.resize (length);
        shownOut.resize (length);
        for (size_t i = 0; i < length; ++i)
        {
            shownIn[i] = at (ringIn, from + i);
            shownOut[i] = at (ringOut, from + i);
        }
    }
    repaint();
}

void FuzzDisplay::paint (juce::Graphics& g)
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
    g.setFont (juce::FontOptions (11.0f));

    // ---- the waves
    {
        auto r = waveArea.toFloat();
        g.setColour (theme::panelLight);
        g.fillRoundedRectangle (r, 6.0f);
        auto plot = r.reduced (8.0f, 18.0f);
        g.setColour (theme::textDim.withAlpha (0.35f));
        g.fillRect (juce::Rectangle<float> (plot.getX(), plot.getCentreY(), plot.getWidth(), 1.0f));
        g.setColour (theme::textDim);
        g.drawText ("The wave (blue: guitar, yellow: fuzz)", r.withHeight (16.0f).translated (8.0f, 0.0f), juce::Justification::centredLeft);
        auto draw = [&] (const std::vector<float>& wave, juce::Colour colour, float thickness)
        {
            float top = 0.0f;
            for (float v : wave)
                top = juce::jmax (top, std::abs (v));
            if (top < 1.0e-4f)
                return;   // silence: nothing to draw
            juce::Path path;
            const int steps = (int) plot.getWidth();
            for (int i = 0; i <= steps; ++i)
            {
                const auto n = juce::jmin (wave.size() - 1, (size_t) ((double) i / steps * (double) wave.size()));
                const juce::Point<float> pt (plot.getX() + (float) i, plot.getCentreY() - 0.5f * plot.getHeight() * wave[n] / top);
                i == 0 ? path.startNewSubPath (pt) : path.lineTo (pt);
            }
            g.setColour (colour);
            g.strokePath (path, juce::PathStrokeType (thickness));
        };
        draw (shownIn, theme::early.withAlpha (0.7f), 1.4f);
        draw (shownOut, theme::accent, 2.0f);
    }

    // ---- the last 3 seconds
    {
        auto r = historyArea.toFloat();
        g.setColour (theme::panelLight);
        g.fillRoundedRectangle (r, 6.0f);
        auto plot = r.withTrimmedTop (18.0f).withTrimmedBottom (2.0f);
        const int n = (int) columns.size();
        juce::Path line;
        bool drawing = false;
        for (int i = 0; i < n; ++i)
        {
            const auto& c = columns[(size_t) ((next + i) % n)];
            if (c.gate < 0.0f)
            {
                drawing = false;
                continue;
            }
            const float x = plot.getX() + (float) i;
            const float h = plot.getHeight() * juce::jlimit (0.0f, 1.0f, (c.input + 72.0f) / 72.0f);
            g.setColour (theme::early.withAlpha (0.35f));
            g.fillRect (juce::Rectangle<float> (x, plot.getBottom() - h, 1.0f, h));
            if (c.gate < 0.99f)
            {
                g.setColour (theme::background.withAlpha (0.55f * (1.0f - c.gate)));
                g.fillRect (juce::Rectangle<float> (x, plot.getY(), 1.0f, plot.getHeight()));
            }
            if (c.gate < 0.05f)   // silence: no warmth to show
            {
                drawing = false;
                continue;
            }
            const juce::Point<float> pt (x, plot.getBottom() - plot.getHeight() * juce::jlimit (0.0f, 1.0f, c.warmth));
            drawing ? line.lineTo (pt) : line.startNewSubPath (pt);
            drawing = true;
        }
        g.setColour (theme::accent);
        g.strokePath (line, juce::PathStrokeType (1.8f));
        g.setColour (theme::textDim);
        g.drawText ("Last 3 seconds (blue: how loud you play, yellow: warmth)", r.withHeight (16.0f).translated (8.0f, 0.0f), juce::Justification::centredLeft);
        g.drawText ("yellow at the top = choked (Starve)", r.withHeight (16.0f).withTrimmedRight (6.0f), juce::Justification::centredRight);
    }
}

// ================================================================================================ FuzzPage

FuzzPage::FuzzPage (TransposeProcessor& p)
    : proc (p), display (p), grid (p.state(), 4), meter (p, TransposeProcessor::levelFuzz)
{
    auto& state = proc.state();
    fuzzOn.setTooltip ("Fuzz on/off\nA warm fuzz pedal. It comes after Transpose (which needs the clean guitar) and before "
                       "the Doubler. Off, it uses no CPU. It never adds delay.");
    onAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, "fuzzOn", fuzzOn);
    addAndMakeVisible (fuzzOn);

    voice.addItemList (state.getParameter ("fzVoice")->getAllValueStrings(), 1);
    voice.setTooltip ("Voice\nVelvet: one soft clipping stage, round and smooth.\nWool: two stages with the highs taken out "
                      "between them, and less mids: thick, with long sustain.\nRasp: the highs are pushed into two hard "
                      "stages: bright and biting.\nOctave: adds a note one octave higher. It is clearest on single notes "
                      "above the 7th fret, with the neck pickup.");
    voiceAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, "fzVoice", voice);
    addAndMakeVisible (voice);

    sectionPresets.setTooltip ("Fuzz presets\nSave or load only the Fuzz's settings; the other sections stay.");
    sectionPresets.onClick = [this] { gt::showSectionPresetMenu (proc, sectionPresets, "Fuzz"); };
    addAndMakeVisible (sectionPresets);
    viewOn.setTooltip ("View on/off\nThe live picture of the fuzz. Off: nothing is drawn or measured, so it uses no CPU.");
    viewAttachment = std::make_unique<juce::ParameterAttachment> (*state.getParameter ("fzView"),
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

    // ---- the fuzz and how it moves
    grid.addSlider ("fzFuzz", "Fuzz", "Fuzz\nHow hard the guitar is pushed into the clipping. More = more sustain and more dirt. "
                                      "The volume stays about the same.");
    grid.addSlider ("fzWarmth", "Warmth", "Warmth\nHow much the wave leans to one side, which adds even harmonics (the octave): "
                                          "full and round. 0 % = even on both sides: hollow and buzzy. In most fuzzes this "
                                          "changes with how hard you play. Here it stays the same from the pick to the end of the note.");
    grid.addSlider ("fzBloom", "Bloom", "Bloom\nExtra warmth that grows while a note rings: it starts tight and opens up. It "
                                        "starts again at every pick.");
    grid.addSlider ("fzBloomTime", "Bloom time", "Bloom time\nHow long the bloom takes to come in (most of it).");
    grid.addSlider ("fzTouch", "Touch", "Touch\nPlaying softer, or turning down your guitar's volume, also turns the fuzz "
                                        "down, so it cleans up. 0 % = always full fuzz.");
    grid.nextColumn();
    // ---- chords and lows
    grid.addSlider ("fzClarity", "Clarity", "Clarity\nKeeps chords from turning to mud: the low, middle and high strings are "
                                            "fuzzed more and more apart from each other. 0 % = all together, like a normal pedal.");
    grid.addSlider ("fzTight", "Tight", "Tight\nTakes the lows away before the fuzz. Higher = tighter riffs and palm mutes; "
                                        "lower = bigger and looser.");
    grid.addSlider ("fzBody", "Body", "Body\nThe clean lows of your guitar, mixed in under the fuzz and held as even as the fuzz. "
                                      "Together with Tight: a tight fuzz with a full bottom.");
    grid.addSlider ("fzStarve", "Starve", "Starve\nLike a pedal with a dying battery: notes get thin and spluttery as they fade, "
                                          "then choke. Higher = they choke sooner. 0 % = off.");
    grid.nextColumn();
    // ---- tone
    grid.addSlider ("fzLoad", "Pickup load", "Pickup load\nAn old fuzz pedal weighs down the pickup, so it loses highs before "
                                             "the fuzz. That makes the fuzz itself smoother. (The Tone knob works after the fuzz.)");
    grid.addSlider ("fzTone", "Tone", "Tone\nTakes the highs away after the fuzz. Lower = darker.");
    grid.addSlider ("fzMids", "Mids", "Mids\nThe middle (around 650 Hz). Less = scooped, more = it cuts through a mix.");
    grid.addToggle ("fzSpeaker", "Speaker", "Speaker\nThe sound of a guitar speaker, which takes away the fizz. Switch it off "
                                            "when an amp sim or a speaker comes after this plugin.");
    grid.nextColumn();
    // ---- levels
    grid.addSlider ("fzInput", "Input", "Input\nTurn it up for a quiet guitar, or down for a very loud one. Touch, Starve "
                                        "and the fuzz count from a normal pick at about -12 dB.");
    grid.addSlider ("fzGate", "Gate", "Gate\nBelow this level the fuzz closes, so it does not lift the hiss and hum between "
                                      "notes. It listens to your guitar before the fuzz. -100 = off.");
    grid.addSlider ("fzMix", "Mix", "Mix\n100 % = only the fuzz. Lower values blend in the clean guitar.");
    grid.addSlider ("fzOutput", "Output", "Output level\nThe level coming out of the section.");

    // later, on the message loop: JUCE tells this listener before the stored value has changed
    watchers.push_back (std::make_unique<juce::ParameterAttachment> (*state.getParameter ("fzBloom"), [this] (float) { triggerAsyncUpdate(); }));
    updateUsed();
}

void FuzzPage::updateUsed()
{
    grid.setUsed ("fzBloomTime", proc.fuzzSection().currentParams().bloom > 0.0f);
}

void FuzzPage::visibilityChanged()
{
    display.visibilityChanged();
    meter.visibilityChanged();
}

void FuzzPage::paint (juce::Graphics& g)
{
    g.setColour (theme::panel);
    g.fillRoundedRectangle (header.toFloat(), 8.0f);
}

void FuzzPage::resized()
{
    auto r = getLocalBounds();
    header = r.removeFromTop (40);
    auto h = header.reduced (10, 6);
    fuzzOn.setBounds (h.removeFromLeft (118));
    h.removeFromLeft (8);
    voice.setBounds (h.removeFromLeft (130));
    h.removeFromLeft (8);
    sectionPresets.setBounds (h.removeFromLeft (76));
    h.removeFromLeft (8);
    viewOn.setBounds (h.removeFromLeft (64));
    meter.setBounds (h.removeFromLeft (110).reduced (0, 2));

    r.removeFromTop (8);
    grid.setBounds (r.removeFromBottom (ControlGrid::rowsPerColumn * ControlGrid::rowHeight));
    display.setBounds (r.withTrimmedBottom (12));
}
