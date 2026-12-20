#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace sillage::ui
{

namespace colours
{
    const juce::Colour background { 0xff101217 };
    const juce::Colour panel      { 0xff181b22 };
    const juce::Colour outline    { 0xff2a2f3a };
    const juce::Colour text       { 0xffe4e2dd };
    const juce::Colour dim        { 0xff7c8494 };
    const juce::Colour accent     { 0xffe8a33d }; // amber: selected partials, values
    const juce::Colour cool       { 0xff5fa8b3 }; // teal: spectrum, waveform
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
