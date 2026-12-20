#pragma once

#include "PluginProcessor.h"
#include "ui/SillageLookAndFeel.h"
#include "ui/WaveformView.h"
#include "ui/SpectrumView.h"

class SillageEditor : public juce::AudioProcessorEditor,
                      public juce::FileDragAndDropTarget,
                      private juce::Timer
{
public:
    explicit SillageEditor (SillageProcessor&);
    ~SillageEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int, int) override;

private:
    struct Knob
    {
        juce::Slider slider { juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow };
        juce::Label label;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    };

    struct Toggle
    {
        juce::TextButton button;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachment;
    };

    void addKnob (Knob&, const juce::String& paramId, const juce::String& tooltip, juce::Colour colour);
    void addToggle (Toggle&, const juce::String& paramId, const juce::String& tooltip, juce::Colour colour);
    void timerCallback() override;
    void refresh();
    void openFileChooser();
    void applyPreset (const juce::String& name);
    void layoutGroup (juce::Rectangle<int> area, std::initializer_list<Knob*> knobs, std::initializer_list<Toggle*> toggles);

    SillageProcessor& processor;
    sillage::ui::SillageLookAndFeel lookAndFeel;
    juce::TooltipWindow tooltipWindow { this, 600 };

    juce::Label fileLabel, statusLabel, rootLabel;
    juce::TextButton loadButton;
    std::unique_ptr<juce::FileChooser> chooser;

    sillage::ui::WaveformView waveform;
    sillage::ui::SpectrumView spectrum;
    juce::OwnedArray<juce::TextButton> presetButtons;
    juce::Label selectionHint;

    Knob npartials, skip, prominence, fmin, fmax;
    Knob mix, residual, bandwidth, contrast, width;
    Knob attack, release, gain, root;
    Toggle loop, flatten, rootAuto;

    juce::MidiKeyboardComponent keyboard;

    juce::Rectangle<int> analysisArea, soundArea, playArea;
    int lastVersion = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SillageEditor)
};
