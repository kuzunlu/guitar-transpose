#include "History.h"

History::History (juce::AudioProcessorValueTreeState& s) : state (s)
{
    for (auto* p : state.processor.getParameters())
        p->addListener (this);
    clear();
}

History::~History()
{
    cancelPendingUpdate();
    for (auto* p : state.processor.getParameters())
        p->removeListener (this);
}

void History::parameterGestureChanged (int, bool starting)
{
    if (! starting)
        triggerAsyncUpdate();   // the gesture's last value may still be on its way: store a moment later
}

void History::clear()
{
    steps = { state.copyState() };
    position = 0;
    slots = {};
    slot = 0;
    copyAllowed = true;
}

void History::snapshot()
{
    auto now = state.copyState();
    if (position >= 0 && steps[(size_t) position].isEquivalentTo (now))
        return;
    steps.resize ((size_t) (position + 1));   // a new step drops the redo steps
    steps.push_back (now);
    if ((int) steps.size() > maxSteps)
        steps.erase (steps.begin());
    position = (int) steps.size() - 1;
    copyAllowed = true;
}

void History::restore (const juce::ValueTree& tree)
{
    state.replaceState (tree.createCopy());   // no gestures, so this makes no new step
}

void History::undo()
{
    if (! canUndo())
        return;
    restore (steps[(size_t) --position]);
}

void History::redo()
{
    if (! canRedo())
        return;
    restore (steps[(size_t) ++position]);
}

void History::switchTo (int which)
{
    which = juce::jlimit (0, 1, which);
    if (which == slot)
        return;
    slots[(size_t) slot] = state.copyState();
    slot = which;
    if (slots[(size_t) slot].isValid())
        restore (slots[(size_t) slot]);
    else
        slots[(size_t) slot] = state.copyState();   // the first time, B starts as a copy of A
    snapshot();
    copyAllowed = true;
}

void History::copyToOther()
{
    slots[(size_t) (1 - slot)] = state.copyState();
    copyAllowed = false;   // until something changes again
}
