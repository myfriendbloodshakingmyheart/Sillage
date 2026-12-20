#include "SillageLookAndFeel.h"

namespace sillage::ui
{

SillageLookAndFeel::SillageLookAndFeel()
{
    setColour (juce::ResizableWindow::backgroundColourId, colours::backgroundTop);
    setColour (juce::Label::textColourId, colours::text);
    setColour (juce::Slider::textBoxTextColourId, colours::text);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::rotarySliderFillColourId, colours::magenta);
    setColour (juce::Slider::rotarySliderOutlineColourId, colours::outline);
    setColour (juce::TextButton::buttonColourId, colours::panel);
    setColour (juce::TextButton::buttonOnColourId, colours::magenta);
    setColour (juce::TextButton::textColourOffId, colours::text);
    setColour (juce::TextButton::textColourOnId, colours::backgroundTop);
    setColour (juce::TooltipWindow::backgroundColourId, colours::panel);
    setColour (juce::TooltipWindow::textColourId, colours::text);
    setColour (juce::TooltipWindow::outlineColourId, colours::magenta);
}

void SillageLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height,
                                           float sliderPos, float startAngle, float endAngle, juce::Slider& slider)
{
    const auto bounds = juce::Rectangle<int> (x, y, width, height).toFloat().reduced (8.0f);
    const auto radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
    const auto centre = bounds.getCentre();
    const auto angle  = startAngle + sliderPos * (endAngle - startAngle);
    const float thickness = juce::jmax (3.0f, radius * 0.16f);
    const float arcRadius = radius - thickness * 0.5f;
    const auto neon = slider.isEnabled() ? slider.findColour (juce::Slider::rotarySliderFillColourId)
                                         : colours::dim.withAlpha (0.5f);

    juce::Path track;
    track.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f, startAngle, endAngle, true);
    g.setColour (colours::outline);
    g.strokePath (track, juce::PathStrokeType (thickness, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    if (sliderPos > 0.001f)
    {
        juce::Path value;
        value.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f, startAngle, angle, true);
        colours::strokeGlow (g, value, neon, thickness);
    }

    // Inner disc with a subtle gradient and a glowing pointer
    const float inner = arcRadius - thickness * 1.3f;
    const auto disc = juce::Rectangle<float> (inner * 2.0f, inner * 2.0f).withCentre (centre);
    g.setGradientFill (juce::ColourGradient (colours::panel.brighter (0.35f), disc.getTopLeft(),
                                             colours::panel.darker (0.4f), disc.getBottomRight(), false));
    g.fillEllipse (disc);
    g.setColour (neon.withAlpha (0.35f));
    g.drawEllipse (disc, 1.0f);

    juce::Path pointer;
    pointer.startNewSubPath (centre.getPointOnCircumference (inner * 0.2f, angle));
    pointer.lineTo (centre.getPointOnCircumference (inner * 0.8f, angle));
    colours::strokeGlow (g, pointer, neon, 2.0f);
}

void SillageLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& button, const juce::Colour&,
                                               bool highlighted, bool down)
{
    const auto r = button.getLocalBounds().toFloat().reduced (3.0f);
    const auto neon = button.findColour (juce::TextButton::buttonOnColourId);
    const bool on = button.getToggleState();

    if (on)
    {
        g.setColour (neon.withAlpha (0.25f));
        g.fillRoundedRectangle (r.expanded (2.5f), 8.0f);
        g.setGradientFill (juce::ColourGradient (neon.brighter (0.25f), r.getTopLeft(), neon.darker (0.2f), r.getBottomLeft(), false));
        g.fillRoundedRectangle (r, 6.0f);
    }
    else
    {
        g.setColour (highlighted ? neon.withAlpha (0.18f) : colours::panel);
        g.fillRoundedRectangle (r, 6.0f);
        g.setColour (neon.withAlpha (highlighted ? 1.0f : 0.7f));
        g.drawRoundedRectangle (r, 6.0f, 1.5f);
    }
    if (down)
    {
        g.setColour (juce::Colours::black.withAlpha (0.2f));
        g.fillRoundedRectangle (r, 6.0f);
    }
}

void SillageLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& button, bool, bool)
{
    g.setFont (getTextButtonFont (button, button.getHeight()));
    g.setColour (button.getToggleState() ? colours::backgroundTop : colours::text);
    g.drawFittedText (button.getButtonText(), button.getLocalBounds().reduced (4, 2), juce::Justification::centred, 1);
}

juce::Font SillageLookAndFeel::getTextButtonFont (juce::TextButton&, int buttonHeight)
{
    return juce::Font (juce::FontOptions (juce::jmin (14.0f, buttonHeight * 0.5f), juce::Font::bold));
}

juce::Label* SillageLookAndFeel::createSliderTextBox (juce::Slider& slider)
{
    auto* label = LookAndFeel_V4::createSliderTextBox (slider);
    label->setFont (juce::Font (juce::FontOptions (12.5f, juce::Font::bold)));
    label->setColour (juce::Label::textColourId, colours::text);
    label->setColour (juce::Label::outlineColourId, juce::Colours::transparentBlack);
    label->setColour (juce::Label::backgroundColourId, juce::Colours::transparentBlack);
    return label;
}

} // namespace sillage::ui
