#include "PluginEditor.h"

#include "IrImport.h"

using namespace gt;

namespace
{
constexpr int headerHeight = 50;

juce::PropertiesFile::Options settingsOptions()
{
    juce::PropertiesFile::Options o;
    o.applicationName = "Guitar Tools";
    o.folderName = "Kursat";
    o.filenameSuffix = ".settings";
    o.osxLibrarySubFolder = "Application Support";
    return o;
}
} // namespace

GuitarToolsEditor::GuitarToolsEditor (TransposeProcessor& p)
    : AudioProcessorEditor (&p), main (p), settings (settingsOptions())
{
    addAndMakeVisible (main);
    main.getToolbar().onScale = [this] (float scale) { scaleBeforeFit = 0.0f; setScale (scale); };
    main.getToolbar().onFitScreen = [this] { toggleFitScreen(); };
    main.getToolbar().onMeter = [this] (bool on)
    {
        main.setMeterVisible (on);
        settings.reload();
        settings.setValue ("showMeter", on);
        settings.saveIfNeeded();
    };
    main.setMeterVisible (settings.getBoolValue ("showMeter", true));
    main.getToolbar().meterShown = [this] { return settings.getBoolValue ("showMeter", true); };

    setResizable (true, true);
    setResizeLimits (MainView::width / 2, MainView::height / 2, MainView::width * 3, MainView::height * 3);
    getConstrainer()->setFixedAspectRatio ((double) MainView::width / MainView::height);
    const auto scale = (float) juce::jlimit (0.5, 3.0, settings.getDoubleValue ("windowScale", 1.0));
    setSize (juce::roundToInt (MainView::width * scale), juce::roundToInt (MainView::height * scale));
    opened = true;
}

// The MainView keeps its own size; a transform scales it to the window.
void GuitarToolsEditor::resized()
{
    const float scale = (float) getWidth() / (float) MainView::width;
    main.setTransform (juce::AffineTransform::scale (scale));
    main.setBounds (0, 0, MainView::width, MainView::height);
    // not while opening: the size limits first squeeze the empty window to the smallest size
    if (opened && scaleBeforeFit == 0.0f && getWidth() > 0)
    {
        settings.reload();
        settings.setValue ("windowScale", scale);
        settings.saveIfNeeded();
    }
}

void GuitarToolsEditor::setScale (float scale)
{
    setSize (juce::roundToInt (MainView::width * scale), juce::roundToInt (MainView::height * scale));
}

// Fills the screen the window is on (as large as fits, same shape); again (or Escape) goes back.
void GuitarToolsEditor::toggleFitScreen()
{
    if (scaleBeforeFit > 0.0f)
    {
        const float back = scaleBeforeFit;
        scaleBeforeFit = 0.0f;
        return setScale (back);
    }
    const auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForRect (getScreenBounds());
    if (display == nullptr)
        return;
    const auto area = display->userBounds.toNearestInt().reduced (8);
    const float fit = juce::jmin ((float) area.getWidth() / MainView::width, (float) (area.getHeight() - 40) / MainView::height);
    scaleBeforeFit = (float) getWidth() / (float) MainView::width;
    setScale (juce::jlimit (0.5f, 3.0f, fit));
    grabKeyboardFocus();
}

bool GuitarToolsEditor::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey && scaleBeforeFit > 0.0f)
    {
        toggleFitScreen();
        return true;
    }
    return false;
}

MainView::MainView (TransposeProcessor& p)
    : ComponentMovementWatcher (this), proc (p), view (p), transposeMeter (p, TransposeProcessor::levelTranspose), doublerMeter (p, TransposeProcessor::levelDoubler),
      compressorPage (p), filterPage (p), fuzzPage (p), tremoloPage (p), reverbPage (p), delayPage (p), studioPage (p), toolbar (p), meter (p)
{
    setLookAndFeel (&lnf);
    tooltips.setLookAndFeel (&lnf);
    auto& state = proc.state();

    // --- Transpose ---
    transposeOn.setTooltip ("Transpose on/off\nShifts the guitar up or down in pitch, so you can play in a lower tuning "
                            "without retuning. It is 2 ms late for down-shifts, 7 ms for up-shifts. Off, or at 0 st, it "
                            "adds no delay and uses no CPU.");
    transposeOnAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, "transposeOn", transposeOn);
    addAndMakeVisible (transposeOn);

    addRow (transposeRows, "transpose", "Transpose", "Transpose\nHow many semitones up or down. -2 = one whole step down (E standard to D standard).");
    addRow (transposeRows, "fine", "Fine", "Fine\nA small extra shift in cents (100 cents = 1 semitone).");
    addRow (transposeRows, "mix", "Mix", "Mix\n100 % = only the shifted guitar. Lower values blend in the original.");
    addRow (transposeRows, "output", "Output", "Output\nVolume after the transpose section.");
    addRow (transposeRows, "toneMatch", "Tone match",
            "Tone match\nA shifter moves the pickup's tone peak down with the notes, which sounds dull and woolly. On a "
            "guitar that is really tuned down, that peak stays where it is. This puts it back (a fixed EQ: the same "
            "settings always sound the same). 0 % = off.");
    addRow (transposeRows, "pickupFreq", "Pickup", "Pickup\nWhere your pickup's tone peak is (Hz). Learn sets it for you.");
    addRow (transposeRows, "pickupRes", "Resonance", "Resonance\nHow sharp your pickup's tone peak is. Learn sets it for you.");
    learnButton.setTooltip ("Learn\nPlay for about 20 seconds: single notes and chords all over the neck, with the "
                            "pickup you use. It then sets Pickup and Resonance once and stops listening. Click again to stop early.");
    addAndMakeVisible (learnButton);

    modeLabel.setText ("Doubler mode", juce::dontSendNotification);
    modeLabel.setColour (juce::Label::textColourId, theme::textDim);
    addAndMakeVisible (modeLabel);
    mode.addItemList ({ "Live", "Studio" }, 1);
    mode.setTooltip ("Doubler mode\nUse Live while playing. Studio listens ahead for picks, lets takes come early or late "
                     "and varies the overtones. It adds about 0.7 s of delay, which Ableton compensates on playback.\n"
                     "This setting only affects Doubler. For a recorded pitch shift, use the Studio render tab.");
    modeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, "mode", mode);
    addAndMakeVisible (mode);

    // --- Doubler ---
    doublerOn.setTooltip ("Doubler on/off\nMakes the part sound like 2 or 4 real takes: every take plays each note a little "
                          "early or late, a little sharp or flat, louder or softer, brighter or darker, like a player "
                          "recording the part again. The original is take 1. Needs a stereo track. Off, it adds no delay "
                          "and uses no CPU.");
    doublerOnAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, "doubler", doublerOn);
    addAndMakeVisible (doublerOn);

    takesLabel.setText ("Takes", juce::dontSendNotification);
    takesLabel.setColour (juce::Label::textColourId, theme::textDim);
    addAndMakeVisible (takesLabel);
    takes.addItemList ({ "2 (double)", "3", "4 (quad, beta)" }, 1);
    takes.setTooltip ("Takes\nHow many takes, the original included. 2 = original left, copy right. "
                      "4 = two on each side (quad tracking). The quad is beta: it can still sound a bit phasey.");
    takesAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, "takes", takes);
    addAndMakeVisible (takes);

    theme::primary (newTakesButton);
    newTakesButton.setTooltip ("New takes\nRolls a new set of takes: new timing, pitch and tone for every note. "
                               "The same setting always sounds the same, and it is saved with the project.");
    newTakesButton.onClick = [this] { newTakes(); };
    addAndMakeVisible (newTakesButton);

    // first column: timing and pitch; second column: the rest
    addRow (doublerRows, "timing", "Timing", "Timing spread\nHow far a take may land after the beat, at most. "
                                             "Tight players: 3-8 ms. Loose: 15-25 ms. The original moves too, so no take is always first.");
    addRow (doublerRows, "timingJitter", "Jitter", "Timing jitter\nHow much the timing changes from note to note. "
                                                   "0 % = the same offset on every note. 100 % = a new offset on every note.");
    addRow (doublerRows, "timingDrift", "Drift", "Timing drift\nHow fast the player rushes or drags over several notes. "
                                                 "Low = slow, long stretches of rushing or dragging.");
    addRow (doublerRows, "pitch", "Pitch", "Pitch spread\nHow far a copy may start sharp or flat. It settles towards the "
                                           "original tuning as the note rings. Try 4 to 6 cents for a subtle double.");
    addRow (doublerRows, "pitchJitter", "Pitch jitter", "Pitch jitter\nHow much the tuning changes from note to note.");
    addRow (doublerRows, "wander", "Wander", "Pitch wander\nSlow pitch movement inside a long note, like finger pressure changing (cents).");
    addRow (doublerRows, "levelSpread", "Level", "Level spread\nHow much louder or softer a copy may play each note (dB).");
    addRow (doublerRows, "toneSpread", "Tone", "Tone spread\nHow much brighter or darker a copy may play each note "
                                               "(picking harder or softer, or nearer the bridge).");
    addRow (doublerRows, "decorr", "Decorrelation", "Decorrelation\nChanges the balance and phase of each copy's overtones "
                                                    "on each pick. Studio also lets the overtones drift independently. "
                                                    "Keep it high for 4 takes.");
    addRow (doublerRows, "width", "Width", "Width\n100 % = takes panned hard left and right. 0 % = all in the middle.");
    addRow (doublerRows, "copies", "Copies level", "Copies level\nVolume of the copies against the original (dB).");

    doublerViewOn.setTooltip ("View on/off\nThe live picture of the doubler below. Off: nothing is drawn or measured, "
                              "so it uses no CPU.");
    doublerViewAttachment = std::make_unique<juce::ParameterAttachment> (*state.getParameter ("dbView"),
                                                                         [this] (float v)
                                                                         {
                                                                             doublerViewOn.setToggleState (v > 0.5f, juce::dontSendNotification);
                                                                             view.setViewOn (v > 0.5f);
                                                                         });
    doublerViewOn.onClick = [this] { doublerViewAttachment->setValueAsCompleteGesture (doublerViewOn.getToggleState() ? 1.0f : 0.0f); };
    doublerViewAttachment->sendInitialUpdate();
    addAndMakeVisible (doublerViewOn);

    addAndMakeVisible (view);
    addAndMakeVisible (transposeMeter);
    addAndMakeVisible (doublerMeter);
    addChildComponent (compressorPage);
    addChildComponent (filterPage);
    addChildComponent (fuzzPage);
    addChildComponent (tremoloPage);
    addChildComponent (reverbPage);
    addChildComponent (delayPage);
    addChildComponent (studioPage);

    tabs.addTab ("Compressor", theme::panel, -1);
    tabs.addTab ("Envelope Filter", theme::panel, -1);
    tabs.addTab ("Transpose & Doubler", theme::panel, -1);
    tabs.addTab ("Fuzz", theme::panel, -1);
    tabs.addTab ("Tremolo", theme::panel, -1);
    tabs.addTab ("Delay", theme::panel, -1);
    tabs.addTab ("Reverb", theme::panel, -1);
    tabs.addTab ("Studio render", theme::panel, -1);
    tabs.getTabButton (tabCompressor)->setTooltip ("Compressor\nThe first section: evens out the level. 16 styles, upward "
                                                   "compression, Auto gain, a side chain with its own EQ, and Learn.");
    tabs.getTabButton (tabFilter)->setTooltip ("Envelope Filter\nA filter that moves with your playing (envelope filter), "
                                               "with a wave (auto wah) or with a pedal (wah).");
    tabs.getTabButton (tabFuzz)->setTooltip ("Fuzz\nA warm fuzz pedal: four voices, warmth that stays with the note, bloom, "
                                             "and clear chords. Its place in the sound is between Transpose and the Doubler.");
    tabs.getTabButton (tabTremolo)->setTooltip ("Tremolo\nThe volume pulses: five types (Standard, Optical, Bias, Harmonic, "
                                                "Pan), six wave shapes, tempo sync, and control from your playing.");
    tabs.getTabButton (tabTranspose)->setTooltip ("Transpose & Doubler\nPitch shift, then the double or quad takes.");
    tabs.getTabButton (tabDelay)->setTooltip ("Delay\nEchoes: four modes, 33 styles, taps and rhythm patterns, filters, effects and modulation.");
    tabs.getTabButton (tabReverb)->setTooltip ("Reverb\nThe room every take plays in: six styles, decay and tone EQs, ducking, gate and freeze.");
    tabs.getTabButton (tabStudio)->setTooltip ("Studio render\nTranspose a recorded DI track with the best quality (not real time), "
                                       "then drag the result back into Ableton.");
    tabs.setCurrentTabIndex (tabTranspose);
    tabs.addChangeListener (this);
    addAndMakeVisible (tabs);
    addAndMakeVisible (toolbar);
    addAndMakeVisible (meter);

    setSize (width, height);
    showTab (tabTranspose);
}

void MainView::setMeterVisible (bool on)
{
    meter.setVisible (on);
    repaint();
}

MainView::~MainView()
{
    tabs.removeChangeListener (this);
    tooltips.setLookAndFeel (nullptr);
    setLookAndFeel (nullptr);
}

MainView::Row& MainView::addRow (std::vector<std::unique_ptr<Row>>& rows, const juce::String& id,
                                                   const juce::String& name, const juce::String& tip)
{
    auto& row = *rows.emplace_back (std::make_unique<Row>());
    row.label.setText (name, juce::dontSendNotification);
    row.label.setColour (juce::Label::textColourId, theme::textDim);
    row.label.setTooltip (tip);
    knobs::makeKnob (row.slider);
    row.slider.setTooltip (tip);
    row.attachment = std::make_unique<SliderAttachment> (proc.state(), id, row.slider);
    row.slider.setParameter (*proc.state().getParameter (id));
    addAndMakeVisible (row.label);
    addAndMakeVisible (row.slider);
    return row;
}

// The knobs of rows, in groups: groupOf[i] is the group of rows[i].
std::vector<knobs::Item> MainView::knobItems (std::vector<std::unique_ptr<Row>>& rows, std::initializer_list<int> groupOf)
{
    std::vector<knobs::Item> items;
    int i = 0;
    for (int group : groupOf)
    {
        auto& row = *rows[(size_t) i++];
        items.push_back ({ &row.label, &row.slider, knobs::Item::knob, group });
    }
    return items;
}

void MainView::newTakes()
{
    auto* seed = proc.state().getParameter ("seed");
    const int current = (int) seed->convertFrom0to1 (seed->getValue());
    int next = juce::Random::getSystemRandom().nextInt (99) + 1;   // 1 ... 99
    if (next >= current)
        ++next;                                                    // never the same one again
    seed->beginChangeGesture();
    seed->setValueNotifyingHost (seed->convertTo0to1 ((float) next));
    seed->endChangeGesture();
}

void MainView::changeListenerCallback (juce::ChangeBroadcaster*)
{
    showTab (tabs.getCurrentTabIndex());
}

// The host attaches the editor after its controls have become visible. JUCE only notifies
// the parent in that case. Start the active displays then, and stop them when the host hides us.
void MainView::componentVisibilityChanged()
{
    view.visibilityChanged();
    transposeMeter.visibilityChanged();
    doublerMeter.visibilityChanged();
    meter.visibilityChanged();
    compressorPage.visibilityChanged();
    filterPage.visibilityChanged();
    fuzzPage.visibilityChanged();
    tremoloPage.visibilityChanged();
    delayPage.visibilityChanged();
    reverbPage.visibilityChanged();
}

bool MainView::isInterestedInFileDrag (const juce::StringArray& files)
{
    return files.size() == 1 && (IrImport::isImpulseFile (files[0]) || StudioRender::isAudioFile (files[0]));
}

// A file dropped on the Studio render tab is the DI to render. Elsewhere, an impulse response sets the reverb
// (and shows its tab).
void MainView::filesDropped (const juce::StringArray& files, int, int)
{
    if (tabs.getCurrentTabIndex() == tabStudio)
    {
        studioPage.setSource (juce::File (files[0]));
        return;
    }
    if (! IrImport::isImpulseFile (files[0]))
        return;
    toolbar.importIr (juce::File (files[0]));
    tabs.setCurrentTabIndex (tabReverb);
}

// Every child belongs to one tab, except the tab row, the toolbar, the meter and the tooltip window.
void MainView::showTab (int tab)
{
    for (auto* c : getChildren())
        if (c != &tabs && c != &tooltips && c != &toolbar && c != &meter)
            c->setVisible (c == &compressorPage ? tab == tabCompressor
                           : c == &filterPage   ? tab == tabFilter
                           : c == &fuzzPage     ? tab == tabFuzz
                           : c == &tremoloPage  ? tab == tabTremolo
                           : c == &reverbPage   ? tab == tabReverb
                           : c == &delayPage    ? tab == tabDelay
                           : c == &studioPage   ? tab == tabStudio
                                                : tab == tabTranspose);
    repaint();
}

void MainView::paint (juce::Graphics& g)
{
    g.fillAll (theme::background);

    auto header = getLocalBounds().removeFromTop (headerHeight).reduced (16, 0);
    g.setColour (theme::text);
    g.setFont (juce::FontOptions (22.0f, juce::Font::bold));
    g.drawText ("Guitar Tools", header, juce::Justification::centredLeft);
    g.setColour (theme::textDim);
    g.setFont (juce::FontOptions (13.0f));
    // with the meter showing, the version moves up and the meter sits under it
    g.drawText ("v" JucePlugin_VersionString "   by Kursat", meter.isVisible() ? header.withHeight (30) : header, juce::Justification::centredRight);

    if (tabs.getCurrentTabIndex() != tabTranspose)
        return;
    for (auto panel : { transposePanel, doublerPanel })
    {
        g.setColour (theme::panel);
        g.fillRoundedRectangle (panel.toFloat(), 8.0f);
    }
    // the sound goes from Transpose to Doubler
    g.setColour (theme::textDim);
    const float y = (float) transposePanel.getY() + 26.0f, x0 = (float) transposePanel.getRight() + 2.0f;
    juce::Path arrow;
    arrow.addArrow ({ x0, y, x0 + 8.0f, y }, 1.5f, 7.0f, 5.0f);
    g.fillPath (arrow);
}

void MainView::resized()
{
    auto r = getLocalBounds().reduced (12, 0);
    toolbar.setBounds (r.withHeight (headerHeight).withTrimmedLeft (170).withTrimmedRight (140));
    meter.setBounds (r.getRight() - 124, 30, 120, 12);
    r.removeFromTop (headerHeight);
    tabs.setBounds (r.removeFromTop (32));
    r.removeFromTop (8);
    compressorPage.setBounds (r.withTrimmedBottom (12));
    filterPage.setBounds (r.withTrimmedBottom (12));
    fuzzPage.setBounds (r.withTrimmedBottom (12));
    tremoloPage.setBounds (r.withTrimmedBottom (12));
    reverbPage.setBounds (r.withTrimmedBottom (12));
    delayPage.setBounds (r.withTrimmedBottom (8));
    studioPage.setBounds (r.withTrimmedBottom (12));
    auto top = r.removeFromTop (340);
    r.removeFromTop (12);
    view.setBounds (r.withTrimmedBottom (12));

    transposePanel = top.removeFromLeft (350);
    top.removeFromLeft (12);
    doublerPanel = top;

    auto t = transposePanel.reduced (14, 12);
    auto transposeHead = t.removeFromTop (28);
    transposeOn.setBounds (transposeHead.removeFromLeft (180));
    transposeMeter.setBounds (transposeHead.removeFromRight (120).reduced (0, 4));
    t.removeFromTop (8);
    // Transpose and Fine; Mix, Output and Tone match; Pickup, Resonance and Learn
    auto transposeItems = knobItems (transposeRows, { 0, 0, 1, 1, 1, 2, 2 });
    transposeItems.push_back ({ nullptr, &learnButton, knobs::Item::toggle, 2 });
    knobs::layout (transposeItems, t);

    auto d = doublerPanel.reduced (14, 12);
    auto head = d.removeFromTop (28);
    doublerOn.setBounds (head.removeFromLeft (120));
    head.removeFromLeft (16);
    takesLabel.setBounds (head.removeFromLeft (50));
    takes.setBounds (head.removeFromLeft (170));
    head.removeFromLeft (10);
    doublerMeter.setBounds (head.removeFromLeft (116).reduced (0, 4));
    newTakesButton.setBounds (head.removeFromRight (120));
    head.removeFromRight (8);
    doublerViewOn.setBounds (head.removeFromRight (70));
    d.removeFromTop (8);
    // timing; pitch; level and tone; decorrelation, width and the copies' level
    auto doublerItems = knobItems (doublerRows, { 0, 0, 0, 1, 1, 1, 2, 2, 3, 3, 3 });
    doublerItems.insert (doublerItems.begin(), { &modeLabel, &mode, knobs::Item::combo, 0 });
    knobs::layout (doublerItems, d.removeFromTop (2 * knobs::maxRowHeight));
}

// ---------------------------------------------------------------- LearnButton

LearnButton::LearnButton (TransposeProcessor& p) : juce::TextButton ("Learn"), proc (p) {}

void LearnButton::clicked()
{
    auto& learner = proc.toneLearner();
    if (learner.listening())
    {
        learner.cancel();
        stopTimer();
        setButtonText ("Learn");
        return;
    }
    learner.start();
    setButtonText ("0 %");
    startTimerHz (10);
}

void LearnButton::timerCallback()
{
    auto& learner = proc.toneLearner();
    if (learner.listening())
    {
        setButtonText (juce::String (juce::roundToInt (learner.progress() * 100.0f)) + " %");
        return;
    }
    stopTimer();
    setButtonText ("Learn");
    if (! learner.done())
        return;
    const auto r = learner.result();
    learner.cancel();   // used once; it never changes anything again by itself
    if (! r.ok)
        return;
    auto set = [this] (const char* id, double value)
    {
        if (auto* param = proc.state().getParameter (id))
        {
            param->beginChangeGesture();
            param->setValueNotifyingHost (param->convertTo0to1 ((float) value));
            param->endChangeGesture();
        }
    };
    set ("pickupFreq", r.pickupHz);
    set ("pickupRes", r.resonance);
}
