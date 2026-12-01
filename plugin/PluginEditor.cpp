#include "PluginEditor.h"

#include "IrImport.h"

using namespace gt;

namespace
{
constexpr int rowHeight = 34;
constexpr int headerHeight = 50;
}

GuitarToolsEditor::GuitarToolsEditor (TransposeProcessor& p)
    : AudioProcessorEditor (&p), proc (p), view (p), reverbPage (p), toolbar (p)
{
    setLookAndFeel (&lnf);
    tooltips.setLookAndFeel (&lnf);
    auto& state = proc.state();

    // --- Transpose ---
    transposeOn.setTooltip ("Transpose on/off\nShifts the guitar up or down in pitch, so you can play in a lower tuning "
                            "without retuning. Beta: Live mode is a temporary engine (about 40 ms late, Ableton makes up for it).");
    transposeOnAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, "transposeOn", transposeOn);
    addAndMakeVisible (transposeOn);

    addRow (transposeRows, "transpose", "Transpose", "Transpose\nHow many semitones up or down. -2 = one whole step down (E standard to D standard).");
    addRow (transposeRows, "fine", "Fine", "Fine\nA small extra shift in cents (100 cents = 1 semitone).");
    addRow (transposeRows, "mix", "Mix", "Mix\n100 % = only the shifted guitar. Lower values blend in the original.");
    addRow (transposeRows, "output", "Output", "Output\nVolume after the transpose section.");

    modeLabel.setText ("Mode", juce::dontSendNotification);
    modeLabel.setColour (juce::Label::textColourId, theme::textDim);
    addAndMakeVisible (modeLabel);
    mode.addItemList ({ "Live", "Studio" }, 1);
    mode.setTooltip ("Mode (Transpose and Doubler)\nLive: for playing, small delay. Studio: better sound, for recorded "
                     "tracks. Transpose adds about 120 ms of delay, the Doubler about 0.7 s: it listens ahead to find "
                     "every pick, lets takes come early as well as late, and gives the copies new overtone detail. "
                     "Ableton makes up for the delay on playback.");
    modeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, "mode", mode);
    addAndMakeVisible (mode);

    // --- Doubler ---
    doublerOn.setTooltip ("Doubler on/off\nMakes the part sound like 2 or 4 real takes: every take plays each note a little "
                          "early or late, a little sharp or flat, louder or softer, brighter or darker, like a player "
                          "recording the part again. The original is take 1. Needs a stereo track.");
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
    addRow (doublerRows, "pitch", "Pitch", "Pitch spread\nHow far a copy may be out of tune on a note, at most (cents). "
                                           "Real takes: 3-10 cents. More gives a chorus-like sound.");
    addRow (doublerRows, "pitchJitter", "Pitch jitter", "Pitch jitter\nHow much the tuning changes from note to note.");
    addRow (doublerRows, "wander", "Wander", "Pitch wander\nSlow pitch movement inside a long note, like finger pressure changing (cents).");
    addRow (doublerRows, "levelSpread", "Level", "Level spread\nHow much louder or softer a copy may play each note (dB).");
    addRow (doublerRows, "toneSpread", "Tone", "Tone spread\nHow much brighter or darker a copy may play each note "
                                               "(picking harder or softer, or nearer the bridge).");
    addRow (doublerRows, "decorr", "Decorrelation", "Decorrelation\nGives the copies their own fine detail, so two takes on one "
                                                    "side do not cancel like a flanger. Keep it high for 4 takes.\n"
                                                    "Live: scrambles the detail above 600 Hz. Studio: each overtone of a copy "
                                                    "drifts a little and starts slightly out of tune at every pick, like a new pluck.");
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
    addChildComponent (reverbPage);

    tabs.addTab ("Transpose & Doubler", theme::panel, -1);
    tabs.addTab ("Reverb", theme::panel, -1);
    tabs.getTabButton (0)->setTooltip ("Transpose & Doubler\nThe first two sections: pitch shift, then the double or quad takes.");
    tabs.getTabButton (1)->setTooltip ("Reverb\nThe room every take plays in: three styles, decay and tone EQs, ducking, gate and freeze.");
    tabs.setCurrentTabIndex (0);
    tabs.addChangeListener (this);
    addAndMakeVisible (tabs);
    addAndMakeVisible (toolbar);

    setSize (1080, 740);
    showTab (0);
}

GuitarToolsEditor::~GuitarToolsEditor()
{
    tabs.removeChangeListener (this);
    tooltips.setLookAndFeel (nullptr);
    setLookAndFeel (nullptr);
}

GuitarToolsEditor::Row& GuitarToolsEditor::addRow (std::vector<std::unique_ptr<Row>>& rows, const juce::String& id,
                                                   const juce::String& name, const juce::String& tip)
{
    auto& row = *rows.emplace_back (std::make_unique<Row>());
    row.label.setText (name, juce::dontSendNotification);
    row.label.setColour (juce::Label::textColourId, theme::textDim);
    row.label.setTooltip (tip);
    row.slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 76, 22);
    row.slider.setTooltip (tip);
    row.attachment = std::make_unique<SliderAttachment> (proc.state(), id, row.slider);
    addAndMakeVisible (row.label);
    addAndMakeVisible (row.slider);
    return row;
}

void GuitarToolsEditor::layoutRows (std::vector<std::unique_ptr<Row>>& rows, int first, int count, juce::Rectangle<int> area, int columns)
{
    const int perColumn = (count + columns - 1) / columns;
    const int columnWidth = area.getWidth() / columns;
    for (int i = 0; i < count; ++i)
    {
        auto r = juce::Rectangle<int> (area.getX() + (i / perColumn) * columnWidth, area.getY() + (i % perColumn) * rowHeight,
                                       columnWidth - (columns > 1 ? 16 : 0), rowHeight);
        auto& row = *rows[(size_t) (first + i)];
        row.label.setBounds (r.removeFromLeft (100));
        row.slider.setBounds (r.reduced (0, 4));
    }
}

void GuitarToolsEditor::newTakes()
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

void GuitarToolsEditor::changeListenerCallback (juce::ChangeBroadcaster*)
{
    showTab (tabs.getCurrentTabIndex());
}

bool GuitarToolsEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    return files.size() == 1 && IrImport::isImpulseFile (files[0]);
}

// An impulse response dropped on the window sets the reverb (and shows its tab).
void GuitarToolsEditor::filesDropped (const juce::StringArray& files, int, int)
{
    toolbar.importIr (juce::File (files[0]));
    tabs.setCurrentTabIndex (1);
}

// Every child belongs to one tab, except the tab row, the toolbar and the tooltip window.
void GuitarToolsEditor::showTab (int tab)
{
    for (auto* c : getChildren())
        if (c != &tabs && c != &tooltips && c != &toolbar)
            c->setVisible (c == &reverbPage ? tab == 1 : tab == 0);
    repaint();
}

void GuitarToolsEditor::paint (juce::Graphics& g)
{
    g.fillAll (theme::background);

    auto header = getLocalBounds().removeFromTop (headerHeight).reduced (16, 0);
    g.setColour (theme::text);
    g.setFont (juce::FontOptions (22.0f, juce::Font::bold));
    g.drawText ("Guitar Tools", header, juce::Justification::centredLeft);
    g.setColour (theme::textDim);
    g.setFont (juce::FontOptions (13.0f));
    g.drawText ("v" JucePlugin_VersionString "   by Kursat", header, juce::Justification::centredRight);

    if (tabs.getCurrentTabIndex() != 0)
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

void GuitarToolsEditor::resized()
{
    auto r = getLocalBounds().reduced (12, 0);
    toolbar.setBounds (r.withHeight (headerHeight).withTrimmedLeft (170).withTrimmedRight (140));
    r.removeFromTop (headerHeight);
    tabs.setBounds (r.removeFromTop (32));
    r.removeFromTop (8);
    reverbPage.setBounds (r.withTrimmedBottom (12));
    auto top = r.removeFromTop (272);
    r.removeFromTop (12);
    view.setBounds (r.withTrimmedBottom (12));

    transposePanel = top.removeFromLeft (350);
    top.removeFromLeft (12);
    doublerPanel = top;

    auto t = transposePanel.reduced (14, 12);
    transposeOn.setBounds (t.removeFromTop (28).removeFromLeft (200));
    t.removeFromTop (8);
    layoutRows (transposeRows, 0, 2, t.removeFromTop (rowHeight * 2), 1);   // Transpose, Fine
    auto modeRow = t.removeFromTop (rowHeight);
    modeLabel.setBounds (modeRow.removeFromLeft (100));
    mode.setBounds (modeRow.removeFromLeft (140).reduced (0, 4));
    layoutRows (transposeRows, 2, 2, t.removeFromTop (rowHeight * 2), 1);   // Mix, Output

    auto d = doublerPanel.reduced (14, 12);
    auto head = d.removeFromTop (28);
    doublerOn.setBounds (head.removeFromLeft (120));
    head.removeFromLeft (16);
    takesLabel.setBounds (head.removeFromLeft (50));
    takes.setBounds (head.removeFromLeft (170));
    newTakesButton.setBounds (head.removeFromRight (120));
    head.removeFromRight (8);
    doublerViewOn.setBounds (head.removeFromRight (70));
    d.removeFromTop (8);
    layoutRows (doublerRows, 0, (int) doublerRows.size(), d, 2);
}
