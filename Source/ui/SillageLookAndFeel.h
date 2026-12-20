#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace sillage::ui
{

namespace colours
{
    const juce::Colour backgroundTop    { 0xff0c0520 };
    const juce::Colour backgroundBottom { 0xff1d0740 };
    const juce::Colour panel            { 0xff150a30 };
    const juce::Colour outline          { 0xff3b1f70 };
    const juce::Colour text             { 0xfff6f1ff };
    const juce::Colour dim              { 0xffa192d6 };

    const juce::Colour cyan    { 0xff00f0ff }; // analysis, waveform
    const juce::Colour magenta { 0xffff2bd6 }; // sound
    const juce::Colour lime    { 0xffb6ff1f }; // play
    const juce::Colour yellow  { 0xffffe600 }; // markers
    const juce::Colour orange  { 0xffff7a00 };

    // Rainbow used for the partials, t from 0 (low) to 1 (high).
    inline juce::Colour rainbow (float t)
    {
        const float hue = std::fmod (0.52f + 0.75f * juce::jlimit (0.0f, 1.0f, t), 1.0f);
        return juce::Colour::fromHSV (hue, 0.85f, 1.0f, 1.0f);
    }

    // Soft neon glow: the same path stroked wide and faint, then narrow and bright.
    inline void strokeGlow (juce::Graphics& g, const juce::Path& path, juce::Colour colour, float thickness)
    {
        g.setColour (colour.withAlpha (0.18f));
        g.strokePath (path, juce::PathStrokeType (thickness * 3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (colour.withAlpha (0.35f));
        g.strokePath (path, juce::PathStrokeType (thickness * 1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (colour);
        g.strokePath (path, juce::PathStrokeType (thickness, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
}

class SillageLookAndFeel : public juce::LookAndFeel_V4
{
public:
    SillageLookAndFeel();

    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height,
                           float sliderPos, float startAngle, float endAngle, juce::Slider&) override;

    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour& backgroundColour,
                               bool highlighted, bool down) override;

    void drawButtonText (juce::Graphics&, juce::TextButton&, bool highlighted, bool down) override;

    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
    juce::Label* createSliderTextBox (juce::Slider&) override;
};

} // namespace sillage::ui
