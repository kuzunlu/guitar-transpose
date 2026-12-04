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
    bypass.setTooltip ("Bypass\nAll sections fade out softly; the sound passes as it came in, with no delay. "
                       "Ableton's own on/off switch does the same.");
    size.setTooltip ("Size\nThe window size, fit to the screen (Escape goes back) and the output meter. "
                     "You can also drag the window's corner.");
    bypass.setClickingTogglesState (true);
    bypassAttachment = std::make_unique<juce::ButtonParameterAttachment> (*proc.state().getParameter ("bypass"), bypass);
    bypass.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffd9534f));
    size.onClick = [this] { showSizeMenu(); };

    prev.onClick = [this] { proc.presets().step (-1); };
    next.onClick = [this] { proc.presets().step (1); };
    presetButton.onClick = [this] { showBrowser(); };
    undo.onClick = [this] { proc.history().undo(); };
    redo.onClick = [this] { proc.history().redo(); };
    a.onClick = [this] { proc.history().switchTo (0); };
    b.onClick = [this] { proc.history().switchTo (1); };
    copy.onClick = [this] { proc.history().copyToOther(); };
    midi.onClick = [this] { showMidiMenu(); };

    for (auto* button : { &prev, &presetButton, &next, &undo, &redo, &a, &b, &copy, &midi, &bypass, &size })
        addAndMakeVisible (button);
    timerCallback();
    startTimerHz (10);
}

Toolbar::~Toolbar()
{
    stopTimer();
}

void Toolbar::showSizeMenu()
{
    juce::PopupMenu menu;
    const float scales[] = { 0.75f, 1.0f, 1.25f, 1.5f, 2.0f };
    const char* names[] = { "Small (75 %)", "Medium (100 %)", "Large (125 %)", "Extra large (150 %)", "Huge (200 %)" };
    const auto* top = getTopLevelComponent();
    const float now = top != nullptr ? (float) top->getWidth() / 1080.0f : 1.0f;
    for (int i = 0; i < 5; ++i)
        menu.addItem (1 + i, names[i], true, std::abs (now - scales[i]) < 0.01f);
    menu.addItem (10, "Fit to screen (Escape goes back)");
    menu.addSeparator();
    menu.addItem (20, "Show output meter", true, meterShown != nullptr && meterShown());
    menu.addItem (21, "Safety limiter (nothing above -0.3 dB)", true, proc.state().getRawParameterValue ("safetyLimiter")->load() > 0.5f);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&size),
                        [this, scales] (int id)
                        {
                            if (id >= 1 && id <= 5 && onScale)
                                onScale (scales[id - 1]);
                            else if (id == 10 && onFitScreen)
                                onFitScreen();
                            else if (id == 20 && onMeter && meterShown)
                                onMeter (! meterShown());
                            else if (id == 21)
                            {
                                auto* p = proc.state().getParameter ("safetyLimiter");
                                p->beginChangeGesture();
                                p->setValueNotifyingHost (p->getValue() > 0.5f ? 0.0f : 1.0f);
                                p->endChangeGesture();
                            }
                        });
}

void Toolbar::resized()
{
    auto r = getLocalBounds().reduced (0, 9);
    auto take = [&r] (int w, int gap = 4) { auto c = r.removeFromLeft (w); r.removeFromLeft (gap); return c; };
    prev.setBounds (take (26, 2));
    presetButton.setBounds (take (170, 2));
    next.setBounds (take (26, 14));
    undo.setBounds (take (54));
    redo.setBounds (take (54, 14));
    a.setBounds (take (30, 2));
    b.setBounds (take (30));
    copy.setBounds (take (50, 14));
    midi.setBounds (take (110, 14));
    bypass.setBounds (take (64));
    size.setBounds (take (50, 0));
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
    bypass.setColour (juce::TextButton::textColourOnId, theme::onAccent);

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
    browser->setSize (580, 540);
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
    auto* w = new juce::AlertWindow ("Save preset", "Your presets are saved in the User folder of " + proc.presets().folder().getFullPathName() + ".",
                                     juce::MessageBoxIconType::NoIcon);
    w->addTextEditor ("name", proc.presets().currentName(), "Name");
    w->addTextEditor ("tags", "", "Tags (words, for searching)");
    w->addTextEditor ("author", "", "Author");
    w->addTextEditor ("description", "", "Description");
    w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    auto& presets = proc.presets();
    w->enterModalState (true, juce::ModalCallbackFunction::create ([&presets, w] (int result)
                                                                    {
                                                                        if (result == 1)
                                                                            presets.save (w->getTextEditorContents ("name"),
                                                                                          w->getTextEditorContents ("tags"),
                                                                                          w->getTextEditorContents ("author"),
                                                                                          w->getTextEditorContents ("description"));
                                                                    }),
                        true);
}

void Toolbar::openOther()
{
    chooser = std::make_unique<juce::FileChooser> ("Open a preset", proc.presets().folder(), "*.gtpreset");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& c)
                          {
                              if (c.getResult().existsAsFile())
                                  proc.presets().load (c.getResult());
                          });
}

void Toolbar::chooseFolder()
{
    chooser = std::make_unique<juce::FileChooser> ("Choose the preset folder", proc.presets().folder());
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                          [this] (const juce::FileChooser& c)
                          {
                              if (c.getResult().isDirectory())
                                  proc.presets().setFolder (c.getResult());
                          });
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
    search.setTextToShowWhenEmpty ("Search names, tags and folders", theme::textDim);
    search.onTextChange = [this] { refresh(); };
    search.onReturnKey = [this] { list.selectRow (0); list.grabKeyboardFocus(); };
    favouritesOnly.onClick = [this] { refresh(); };
    favouritesOnly.setTooltip ("Show only the presets marked with a star.");
    list.setModel (this);
    list.setRowHeight (26);
    list.setColour (juce::ListBox::backgroundColourId, theme::background);
    list.setWantsKeyboardFocus (true);

    save.setTooltip ("Save\nOverwrites the loaded preset (your own presets only). Otherwise it asks for a name.");
    save.onClick = [this]
    {
        if (proc.presets().saveCurrent())
            return refresh();
        auto& tb = toolbar;
        close();
        tb.saveAs();
    };
    saveAs.onClick = [this] { auto& tb = toolbar; close(); tb.saveAs(); };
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
    importIr.onClick = [this] { auto& tb = toolbar; close(); tb.chooseIr(); };
    options.onClick = [this] { showOptions(); };

    detailsTitle.setColour (juce::Label::textColourId, theme::textDim);
    author.setTextToShowWhenEmpty ("Author", theme::textDim);
    tags.setTextToShowWhenEmpty ("Tags (words, for searching)", theme::textDim);
    description.setTextToShowWhenEmpty ("Description", theme::textDim);
    description.setMultiLine (true, true);
    for (auto* e : { &author, &tags, &description })
    {
        e->onFocusLost = [this] { saveDetails(); };
        e->onReturnKey = [this] { saveDetails(); };
    }

    for (juce::Component* c : { (juce::Component*) &search, (juce::Component*) &favouritesOnly, (juce::Component*) &list,
                                (juce::Component*) &save, (juce::Component*) &saveAs, (juce::Component*) &remove,
                                (juce::Component*) &importIr, (juce::Component*) &options, (juce::Component*) &detailsTitle,
                                (juce::Component*) &author, (juce::Component*) &tags, (juce::Component*) &description })
        addAndMakeVisible (c);
    setWantsKeyboardFocus (true);
    refresh();
    for (int i = 0; i < (int) entries.size(); ++i)   // start on the loaded preset
        if (entries[(size_t) i].name == proc.presets().currentName())
            list.selectRow (i);
}

void PresetBrowser::visibilityChanged()
{
    if (isShowing())
        list.grabKeyboardFocus();
}

void PresetBrowser::refresh()
{
    const auto all = proc.presets().list();
    entries = proc.presets().list (search.getText(), favouritesOnly.getToggleState());
    programs.clear();
    for (const auto& e : entries)
    {
        int n = -1;
        for (int i = 0; i < (int) all.size(); ++i)
            if (all[(size_t) i].file == e.file)
                n = i;
        programs.push_back (n);
    }
    list.updateContent();
    list.repaint();
    selectedRowsChanged (list.getSelectedRow());
}

// Closes the call-out this browser lives in (it deletes the browser later, not now).
void PresetBrowser::close()
{
    if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
        box->dismiss();
}

void PresetBrowser::showOptions()
{
    auto& presets = proc.presets();
    juce::PopupMenu menu;
    menu.addItem (1, "Type To Search", true, presets.typeToSearch());
    menu.addItem (2, "Enable MIDI Program Changes", true, presets.programChangesEnabled());
    menu.addSeparator();
    menu.addItem (3, "Save As Default (new instances start with it)");
    menu.addItem (4, "Open Other Preset...");
    menu.addItem (5, "Change Preset Folder...");
    menu.addItem (6, "Back to the Standard Folder");
    menu.addItem (7, "Restore Factory Presets");
    menu.addItem (8, "Refresh");
    menu.addItem (9, "Show the Folder");
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&options),
                        [safe = juce::Component::SafePointer<PresetBrowser> (this)] (int id)
                        {
                            if (safe == nullptr)
                                return;
                            auto& b = *safe;
                            auto& ps = b.proc.presets();
                            auto& tb = b.toolbar;
                            switch (id)
                            {
                                case 1: ps.setTypeToSearch (! ps.typeToSearch()); break;
                                case 2: ps.setProgramChangesEnabled (! ps.programChangesEnabled()); break;
                                case 3: ps.saveAsDefault(); break;
                                case 4: b.close(); tb.openOther(); return;
                                case 5: b.close(); tb.chooseFolder(); return;
                                case 6: ps.setFolder ({}); break;
                                case 7: ps.restoreFactory(); break;
                                case 9: ps.folder().startAsProcess(); break;
                                default: break;
                            }
                            b.refresh();
                        });
}

void PresetBrowser::selectedRowsChanged (int row)
{
    const bool valid = row >= 0 && row < (int) entries.size();
    const bool own = valid && ! entries[(size_t) row].factory;
    detailsTitle.setText (valid ? entries[(size_t) row].name + (own ? "" : "   (factory preset: details cannot be changed)") : "No preset selected",
                          juce::dontSendNotification);
    author.setText (valid ? entries[(size_t) row].author : juce::String(), false);
    tags.setText (valid ? entries[(size_t) row].tags : juce::String(), false);
    description.setText (valid ? entries[(size_t) row].description : juce::String(), false);
    for (auto* e : { &author, &tags, &description })
        e->setReadOnly (! own);
    remove.setEnabled (own);
    save.setButtonText (proc.presets().canSaveCurrent() ? "Save" : "Save...");
}

void PresetBrowser::saveDetails()
{
    const int row = list.getSelectedRow();
    if (row < 0 || row >= (int) entries.size() || entries[(size_t) row].factory)
        return;
    auto& e = entries[(size_t) row];
    if (e.author == author.getText() && e.tags == tags.getText() && e.description == description.getText())
        return;
    proc.presets().setDetails (e.file, tags.getText(), author.getText(), description.getText());
    e.author = author.getText();
    e.tags = tags.getText();
    e.description = description.getText();
    list.repaint();
}

bool PresetBrowser::keyPressed (const juce::KeyPress& key)
{
    const int row = list.getSelectedRow();
    const bool valid = row >= 0 && row < (int) entries.size();
    if (key == juce::KeyPress::returnKey && valid)
    {
        proc.presets().load (entries[(size_t) row].file);
        close();
        return true;
    }
    if (key == juce::KeyPress::rightKey && valid)
    {
        proc.presets().load (entries[(size_t) row].file);
        list.repaint();
        return true;
    }
    if (key == juce::KeyPress::escapeKey)
    {
        close();
        return true;
    }
    if (key.getTextCharacter() == '[' || key.getTextCharacter() == ']')
    {
        proc.presets().step (key.getTextCharacter() == '[' ? -1 : 1);
        refresh();
        return true;
    }
    // Type To Search: letters and digits typed in the list go into the search box
    const auto c = key.getTextCharacter();
    if (proc.presets().typeToSearch() && ! search.hasKeyboardFocus (false) && juce::CharacterFunctions::isLetterOrDigit (c)
        && ! key.getModifiers().isCommandDown())
    {
        search.grabKeyboardFocus();
        search.insertTextAtCaret (juce::String::charToString (c));
        return true;
    }
    return false;
}

void PresetBrowser::paint (juce::Graphics& g)
{
    g.fillAll (theme::panel);
}

void PresetBrowser::resized()
{
    auto r = getLocalBounds().reduced (10);
    auto top = r.removeFromTop (28);
    options.setBounds (top.removeFromLeft (76));
    top.removeFromLeft (8);
    favouritesOnly.setBounds (top.removeFromRight (110));
    top.removeFromRight (8);
    search.setBounds (top);
    r.removeFromTop (8);
    auto bottom = r.removeFromBottom (28);
    r.removeFromBottom (8);
    auto details = r.removeFromBottom (112);
    r.removeFromBottom (6);
    list.setBounds (r);
    detailsTitle.setBounds (details.removeFromTop (22));
    auto line = details.removeFromTop (26).reduced (0, 2);
    author.setBounds (line.removeFromLeft (line.getWidth() / 2 - 4));
    line.removeFromLeft (8);
    tags.setBounds (line);
    details.removeFromTop (4);
    description.setBounds (details);
    for (auto* b : { &save, &saveAs, &remove, &importIr })
        b->setBounds (bottom.removeFromLeft (bottom.getWidth() / 4 + 1).reduced (2, 0));
}

void PresetBrowser::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected)
{
    if (row < 0 || row >= (int) entries.size())
        return;
    const auto& e = entries[(size_t) row];
    if (selected || e.name == proc.presets().currentName())
    {
        g.setColour (selected ? theme::panelLight : theme::panelLight.withAlpha (0.5f));
        g.fillRect (0, 0, width, height);
    }
    g.setColour (e.favourite ? theme::accent : theme::textDim.withAlpha (0.5f));
    g.setFont (juce::FontOptions (16.0f));
    g.drawText (e.favourite ? juce::String::fromUTF8 ("\xe2\x98\x85") : juce::String::fromUTF8 ("\xe2\x98\x86"), 4, 0, 22, height,
                juce::Justification::centred);
    juce::String name = e.name;
    if (proc.presets().programChangesEnabled() && row < (int) programs.size() && programs[(size_t) row] >= 0)
        name = "(" + juce::String (programs[(size_t) row] / 128) + "/" + juce::String (programs[(size_t) row] % 128) + ") " + name;
    g.setColour (e.name == proc.presets().currentName() ? theme::accent : theme::text);
    g.setFont (juce::FontOptions (14.0f));
    g.drawText (name, 30, 0, width / 2 - 30, height, juce::Justification::centredLeft);
    g.setColour (theme::textDim);
    g.setFont (juce::FontOptions (12.0f));
    g.drawText (e.tags, width / 2, 0, width / 2 - 70, height, juce::Justification::centredLeft);
    g.drawText (e.folder, width - 70, 0, 64, height, juce::Justification::centredRight);
}

// A click on the star marks a favourite; a click on the name loads the preset (the browser stays open).
void PresetBrowser::listBoxItemClicked (int row, const juce::MouseEvent& e)
{
    if (row < 0 || row >= (int) entries.size())
        return;
    const auto& entry = entries[(size_t) row];
    if (e.x < 28)
        proc.presets().setFavourite (entry.file, ! entry.favourite);
    else
        proc.presets().load (entry.file);
    refresh();
}

void PresetBrowser::listBoxItemDoubleClicked (int row, const juce::MouseEvent&)
{
    if (row >= 0 && row < (int) entries.size())
        close();
}

// ---------------------------------------------------------------- output meter

OutputMeter::OutputMeter (TransposeProcessor& p) : proc (p)
{
    setTooltip ("Output level\nLeft (top) and right (bottom) coming out of the plugin, with the recent peak. Red near 0 dB. "
                "A red frame: the safety limiter is holding the output under -0.3 dB (Size menu: switch it off).");
}

void OutputMeter::visibilityChanged()
{
    if (isShowing())
        startTimerHz (30);
    else
        stopTimer();
}

void OutputMeter::timerCallback()
{
    if (! isShowing())
        return stopTimer();
    for (size_t ch = 0; ch < 2; ++ch)
    {
        const float db = juce::Decibels::gainToDecibels (proc.outputPeak[ch].exchange (0.0f), -90.0f);
        level[ch] = juce::jmax (db, level[ch] - 1.2f);   // falls about 36 dB per second
        if (db >= hold[ch] || ++holdFrames[ch] > 45)
        {
            hold[ch] = juce::jmax (db, level[ch]);
            holdFrames[ch] = 0;
        }
    }
    if (proc.limiterGain.exchange (1.0f) < 0.99f)
        limitFrames = 30;
    else if (limitFrames > 0)
        --limitFrames;
    repaint();
}

void OutputMeter::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    auto xOf = [&r] (float db) { return r.getX() + r.getWidth() * juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 66.0f); };   // -60 ... +6 dB
    for (int ch = 0; ch < 2; ++ch)
    {
        const auto bar = juce::Rectangle<float> (r.getX(), r.getY() + (float) ch * r.getHeight() / 2.0f, r.getWidth(), r.getHeight() / 2.0f - 1.0f);
        g.setColour (theme::panelLight);
        g.fillRect (bar);
        const float x = xOf (level[(size_t) ch]);
        g.setColour (level[(size_t) ch] > -0.5f ? juce::Colour (0xffd9534f) : level[(size_t) ch] > -6.0f ? theme::accent : juce::Colour (0xff5cb85c));
        g.fillRect (bar.withRight (x));
        g.setColour (hold[(size_t) ch] > -0.5f ? juce::Colour (0xffd9534f) : theme::text);
        g.fillRect (juce::Rectangle<float> (xOf (hold[(size_t) ch]) - 1.0f, bar.getY(), 2.0f, bar.getHeight()));
    }
    g.setColour (theme::textDim.withAlpha (0.6f));
    g.fillRect (juce::Rectangle<float> (xOf (0.0f), r.getY(), 1.0f, r.getHeight()));   // 0 dB
    if (limitFrames > 0)   // the safety limiter is working
    {
        g.setColour (juce::Colour (0xffd9534f));
        g.drawRect (r, 1.5f);
    }
}
