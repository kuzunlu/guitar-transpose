#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

// IR import (PLAN 17.2, Extras): reads an impulse response (WAV or AIFF) and sets the reverb to sound like it.
// Measured: decay time per octave, the gap before the reverb, how much energy comes early, left/right likeness and
// the tone. Set: Style Modern, Space and Decay Rate, Brightness, the six Decay Rate EQ bands, Distance, Width,
// Predelay, and the six Post EQ bands (from a render of our own reverb with those settings, against the file).
// The reverb section is switched on. Returns an empty string, or why it failed. Message thread.
namespace IrImport
{
juce::String apply (const juce::File& file, juce::AudioProcessorValueTreeState& state);
bool isImpulseFile (const juce::String& path);
}
