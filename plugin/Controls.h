#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

// Small helpers for typing values and for the sliders, shared by every page.
namespace gt
{

// "A4" = 440 Hz, "C#3+13" (13 cents up), "Eb2-20". Returns 0 when the text is not a note.
inline double noteToHz (juce::String text)
{
    text = text.trim().removeCharacters (" ");
    if (text.isEmpty())
        return 0.0;
    const int letter = juce::String ("CDEFGAB").indexOfChar (juce::CharacterFunctions::toUpperCase (text[0]));
    if (letter < 0)
        return 0.0;
    constexpr int steps[] = { 0, 2, 4, 5, 7, 9, 11 };
    int semitone = steps[letter], i = 1;
    if (text[i] == '#')
        ++semitone, ++i;
    else if (text[i] == 'b' && text.length() > 2)
        --semitone, ++i;
    int end = i;
    if (text[end] == '-')
        ++end;
    if (! juce::CharacterFunctions::isDigit (text[end]))
        return 0.0;
    while (juce::CharacterFunctions::isDigit (text[end]))
        ++end;
    const int octave = text.substring (i, end).getIntValue();
    const auto rest = text.substring (end);
    if (rest.isNotEmpty() && ! rest.containsOnly ("+-0123456789."))
        return 0.0;
    const double cents = rest.getDoubleValue();
    const int midi = (octave + 1) * 12 + semitone;
    return 440.0 * std::pow (2.0, (midi - 69 + cents / 100.0) / 12.0);
}

// The nearest note and how far off it is: "A4 +3".
inline juce::String hzToNote (double hz)
{
    const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    const double midi = 69.0 + 12.0 * std::log2 (hz / 440.0);
    const int nearest = juce::roundToInt (midi);
    const int cents = juce::roundToInt ((midi - nearest) * 100.0);
    juce::String s = juce::String (names[((nearest % 12) + 12) % 12]) + juce::String (nearest / 12 - 1);
    if (cents != 0)
        s << (cents > 0 ? " +" : " ") << cents;
    return s;
}

// A frequency typed in: "440", "1k", "1.5 kHz", "A4", "C#3+13". Returns `fallback` when it cannot be read.
inline double parseHz (const juce::String& text, double fallback)
{
    if (const double note = noteToHz (text); note > 0.0)
        return note;
    const auto t = text.trim().toLowerCase().removeCharacters (" ");
    if (t.isEmpty() || (! juce::CharacterFunctions::isDigit (t[0]) && t[0] != '.'))
        return fallback;
    double v = t.getDoubleValue();
    if (t.containsChar ('k'))
        v *= 1000.0;
    return v;
}

// Text typed into a value box. On top of plain numbers: "1k" and notes ("A4") for Hz, "2x" for dB (= +6 dB),
// and "50%" for a parameter that is not in % = the middle of its range.
inline float parseValue (const juce::String& text, const juce::RangedAudioParameter& p)
{
    const auto unit = p.getLabel();
    const auto t = text.trim().toLowerCase();
    if (unit == "Hz")
        return (float) parseHz (text, p.convertFrom0to1 (p.getValue()));
    if (unit == "dB" && t.endsWithChar ('x') && t.dropLastCharacters (1).getDoubleValue() > 0.0)
        return (float) juce::Decibels::gainToDecibels (t.dropLastCharacters (1).getDoubleValue());
    if (unit != "%" && t.endsWithChar ('%'))
        return p.convertFrom0to1 (juce::jlimit (0.0f, 1.0f, t.dropLastCharacters (1).getFloatValue() / 100.0f));
    return p.convertFrom0to1 (p.getValueForText (text));
}

// A slider that also: follows the mouse both ways (right or up = more, left or down = less), resets to its default
// on Ctrl+click or double-click, moves 10 times finer while Shift is held when the drag starts (and for the mouse
// wheel), and reads typed values with parseValue().
class FineSlider : public juce::Slider
{
public:
    using juce::Slider::Slider;

    // After the attachment is made (it sets its own text functions).
    void setParameter (juce::RangedAudioParameter& p)
    {
        const auto unit = p.getLabel();
        if (unit.isNotEmpty())
        {
            textFromValueFunction = [&p, unit] (double value)
            {
                auto s = p.getText (p.convertTo0to1 ((float) value), 0);
                if (s.containsChar ('.') && s.containsOnly ("-+0123456789."))
                    s = s.trimCharactersAtEnd ("0").trimCharactersAtEnd (".");
                if (unit == "cents" && (s == "1" || s == "-1"))
                    return s + " cent";
                return s + (unit == "%" || unit == "x" ? unit : " " + unit);
            };
            updateText();
        }
        valueFromTextFunction = [&p] (const juce::String& text) { return (double) parseValue (text, p); };
        setDoubleClickReturnValue (true, p.convertFrom0to1 (p.getDefaultValue()), juce::ModifierKeys::ctrlModifier);
        setSliderSnapsToMousePosition (false);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        fine = e.mods.isShiftDown() && ! e.mods.isCommandDown() && isEnabled();
        juce::Slider::mouseDown (e);
        startProportion = valueToProportionOfLength (getValue());   // after a Ctrl+click reset
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! isEnabled() || ! e.mods.isLeftButtonDown() || (isRotary() && ! fine))   // a knob already goes both ways
            return juce::Slider::mouseDrag (e);
        const double pixels = isRotary() ? 250.0 : (double) juce::jmax (1, getWidth() - 80);   // for the whole range
        const double moved = (fine ? 0.1 : 1.0) * (e.getDistanceFromDragStartX() - e.getDistanceFromDragStartY()) / pixels;
        setValue (proportionOfLengthToValue (juce::jlimit (0.0, 1.0, startProportion + moved)), juce::sendNotificationSync);
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        auto w = wheel;
        if (e.mods.isShiftDown())
        {
            w.deltaX *= 0.1f;
            w.deltaY *= 0.1f;
        }
        juce::Slider::mouseWheelMove (e, w);
    }

private:
    bool fine = false;
    double startProportion = 0.0;
};

} // namespace gt
