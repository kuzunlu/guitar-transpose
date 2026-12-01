#include "Toolbar.h"

#include "IrImport.h"
#include "Theme.h"

using namespace gt;

Toolbar::Toolbar (TransposeProcessor& p) : proc (p)
{
    prev.setTooltip ("Previous preset");
    next.setTooltip ("Next preset");
    presetButton.setTooltip ("Presets\nOpen the preset list: search, favourites, tags, save your own, or import an impulse "
                             "response (IR) to set the reverb from a real room.");
    undo.setTooltip ("Undo\nGoes back one step. A step is made every time you let go of a control or load a preset.");
    redo.setTooltip ("Redo\nGoes forward again after Undo.");
    a.setTooltip ("A\nSettings A. Switch between A and B to compare two sounds.");
    b.setTooltip ("B\nSettings B. The first time, B starts as a copy of A.");
    copy.setTooltip ("Copy\nCopies the settings you hear now into the other slot (A to B, or B to A).");
    midi.setTooltip ("MIDI Learn\nLink a knob on your MIDI controller to a control: choose Learn, touch a control here, "
                     "then move the MIDI knob. Send MIDI to this track in Ableton (MIDI To: this track, Guitar Tools).");

    prev.onClick = [this] { proc.presets().step (-1); };
    next.onClick = [this] { proc.presets().step (1); };
    presetButton.onClick = [this] { showBrowser(); };
    undo.onClick = [this] { proc.history().undo(); };
    redo.onClick = [this] { proc.history().redo(); };
    a.onClick = [this] { proc.history().switchTo (0); };
    b.onClick = [this] { proc.history().switchTo (1); };
    copy.onClick = [this] { proc.history().copyToOther(); };
    midi.onClick = [this] { showMidiMenu(); };

    for (auto* button : { &prev, &presetButton, &next, &undo, &redo, &a, &b, &copy, &midi })
        addAndMakeVisible (button);
    timerCallback();
    startTimerHz (10);
}

void Toolbar::resized()
{
    auto r = getLocalBounds().reduced (0, 9);
    auto take = [&r] (int w, int gap = 4) { auto c = r.removeFromLeft (w); r.removeFromLeft (gap); return c; };
    prev.setBounds (take (26, 2));
    presetButton.setBounds (take (190, 2));
    next.setBounds (take (26, 14));
    undo.setBounds (take (54));
    redo.setBounds (take (54, 14));
    a.setBounds (take (30, 2));
    b.setBounds (take (30));
    copy.setBounds (take (50, 14));
    midi.setBounds (take (120, 0));
}

void Toolbar::timerCallback()
{
    auto& h = proc.history();
    undo.setEnabled (h.canUndo());
    redo.setEnabled (h.canRedo());
    copy.setEnabled (h.canCopy());
    for (auto* button : { &a, &b })
    {
        const bool on = (button == &a) == (h.active() == 0);
        if (on)
            theme::primary (*button);
        else
        {
            button->setColour (juce::TextButton::buttonColourId, theme::panelLight);
            button->setColour (juce::TextButton::textColourOffId, theme::text);
        }
    }
    presetButton.setButtonText (proc.presets().currentName());

    auto& m = proc.midiLearn();
    if (m.isLearning())
    {
        theme::primary (midi);
        const auto target = m.learnTargetName();
        midi.setButtonText (target.isEmpty() ? "Touch a control" : "Move MIDI knob");
    }
    else
    {
        midi.setColour (juce::TextButton::buttonColourId, theme::panelLight);
        midi.setColour (juce::TextButton::textColourOffId, m.isEnabled() ? theme::text : theme::textDim);
        midi.setButtonText ("MIDI Learn");
    }
}

void Toolbar::showBrowser()
{
    auto browser = std::make_unique<PresetBrowser> (proc, *this);
    browser->setSize (520, 440);
    juce::CallOutBox::launchAsynchronously (std::move (browser), presetButton.getScreenBounds(), nullptr);
}

void Toolbar::showMidiMenu()
{
    auto& m = proc.midiLearn();
    juce::PopupMenu menu, clearMenu;
    menu.addItem (1, m.isLearning() ? "Stop learning" : "Learn: touch a control, then move a MIDI knob");
    menu.addItem (2, "Enable MIDI", true, m.isEnabled());
    const auto links = m.links();
    clearMenu.addItem (10, "All links", ! links.empty());
    for (const auto& link : links)
        clearMenu.addItem (100 + link.cc, "CC " + juce::String (link.cc) + "  ->  " + link.parameterName);
    menu.addSubMenu ("Clear", clearMenu, ! links.empty());
    menu.addItem (3, "Revert to saved links");
    menu.addItem (4, "Save links (for new instances)");
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&midi),
                        [this] (int id)
                        {
                            auto& learn = proc.midiLearn();
                            if (id == 1)
                                learn.setLearning (! learn.isLearning());
                            else if (id == 2)
                                learn.setEnabled (! learn.isEnabled());
                            else if (id == 3)
                                learn.revert();
                            else if (id == 4)
                                learn.save();
                            else if (id == 10)
                                learn.clear (-1);
                            else if (id >= 100)
                                learn.clear (id - 100);
                            timerCallback();
                        });
}

void Toolbar::chooseIr()
{
    chooser = std::make_unique<juce::FileChooser> ("Import an impulse response", juce::File(), "*.wav;*.aif;*.aiff");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& c)
                          {
                              if (c.getResult().existsAsFile())
                                  importIr (c.getResult());
                          });
}

void Toolbar::saveAs()
{
    auto* w = new juce::AlertWindow ("Save preset", "Your presets are saved in Documents/Kursat/Guitar Tools/Presets/User.",
                                     juce::MessageBoxIconType::NoIcon);
    w->addTextEditor ("name", proc.presets().currentName(), "Name");
    w->addTextEditor ("tags", "", "Tags (words, for searching)");
    w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    auto& presets = proc.presets();
    w->enterModalState (true, juce::ModalCallbackFunction::create ([&presets, w] (int result)
                                                                    {
                                                                        if (result == 1)
                                                                            presets.save (w->getTextEditorContents ("name"),
                                                                                          w->getTextEditorContents ("tags"));
                                                                    }),
                        true);
}

void Toolbar::importIr (const juce::File& file)
{
    const auto error = IrImport::apply (file, proc.state());
    if (error.isNotEmpty())
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "IR import", error);
    else
        proc.history().snapshot();
}

// ---------------------------------------------------------------- preset browser

PresetBrowser::PresetBrowser (TransposeProcessor& p, Toolbar& t) : proc (p), toolbar (t)
{
    search.setTextToShowWhenEmpty ("Search names and tags", theme::textDim);
    search.onTextChange = [this] { refresh(); };
    favouritesOnly.onClick = [this] { refresh(); };
    favouritesOnly.setTooltip ("Show only the presets marked with a star.");
    list.setModel (this);
    list.setRowHeight (26);
    list.setColour (juce::ListBox::backgroundColourId, theme::background);

    save.onClick = [this] { auto& t = toolbar; close(); t.saveAs(); };
    remove.setTooltip ("Delete the selected preset (your own presets only).");
    remove.onClick = [this]
    {
        const int row = list.getSelectedRow();
        if (row >= 0 && row < (int) entries.size() && ! entries[(size_t) row].factory)
            proc.presets().remove (entries[(size_t) row].file);
        refresh();
    };
    importIr.setTooltip ("Import IR\nChoose an impulse response (WAV or AIFF). The reverb is set to sound like it, as normal "
                         "settings you can still change. You can also drop the file on the window.");
    importIr.onClick = [this] { auto& t = toolbar; close(); t.chooseIr(); };
    openFolder.onClick = [this] { proc.presets().folder().startAsProcess(); };

    for (juce::Component* c : { (juce::Component*) &search, (juce::Component*) &favouritesOnly, (juce::Component*) &list,
                                (juce::Component*) &save, (juce::Component*) &remove, (juce::Component*) &importIr,
                                (juce::Component*) &openFolder })
        addAndMakeVisible (c);
    refresh();
}

void PresetBrowser::refresh()
{
    entries = proc.presets().list (search.getText(), favouritesOnly.getToggleState());
    list.updateContent();
    list.repaint();
}

// Closes the call-out this browser lives in (it deletes the browser later, not now).
void PresetBrowser::close()
{
    if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
        box->dismiss();
}

void PresetBrowser::paint (juce::Graphics& g)
{
    g.fillAll (theme::panel);
}

void PresetBrowser::resized()
{
    auto r = getLocalBounds().reduced (10);
    auto top = r.removeFromTop (28);
    favouritesOnly.setBounds (top.removeFromRight (110));
    top.removeFromRight (8);
    search.setBounds (top);
    r.removeFromTop (8);
    auto bottom = r.removeFromBottom (28);
    r.removeFromBottom (8);
    list.setBounds (r);
    for (auto* b : { &save, &remove, &importIr, &openFolder })
    {
        b->setBounds (bottom.removeFromLeft (bottom.getWidth() / 4 + 1).reduced (2, 0));
    }
}

void PresetBrowser::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected)
{
    if (row < 0 || row >= (int) entries.size())
        return;
    const auto& e = entries[(size_t) row];
    if (selected || e.name == proc.presets().currentName())
    {
        g.setColour (theme::panelLight);
        g.fillRect (0, 0, width, height);
    }
    g.setColour (e.favourite ? theme::accent : theme::textDim.withAlpha (0.5f));
    g.setFont (juce::FontOptions (16.0f));
    g.drawText (e.favourite ? juce::String::fromUTF8 ("\xe2\x98\x85") : juce::String::fromUTF8 ("\xe2\x98\x86"), 4, 0, 22, height,
                juce::Justification::centred);
    g.setColour (theme::text);
    g.setFont (juce::FontOptions (14.0f));
    g.drawText (e.name, 30, 0, width / 2 - 30, height, juce::Justification::centredLeft);
    g.setColour (theme::textDim);
    g.setFont (juce::FontOptions (12.0f));
    g.drawText (e.tags, width / 2, 0, width / 2 - 70, height, juce::Justification::centredLeft);
    g.drawText (e.folder, width - 70, 0, 64, height, juce::Justification::centredRight);
}

void PresetBrowser::listBoxItemClicked (int row, const juce::MouseEvent& e)
{
    if (row < 0 || row >= (int) entries.size())
        return;
    const auto& entry = entries[(size_t) row];
    if (e.x < 28)   // the star
        proc.presets().setFavourite (entry.file, ! entry.favourite);
    else
        proc.presets().load (entry.file);
    refresh();
}
