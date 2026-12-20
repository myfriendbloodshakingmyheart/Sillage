#include "PluginEditor.h"
#include <cmath>

using namespace sillage::ui;

namespace
{
    constexpr int editorWidth = 1120, editorHeight = 668;
}

SillageEditor::SillageEditor (SillageProcessor& p)
    : AudioProcessorEditor (p), processor (p),
      keyboard (p.keyboardState, juce::MidiKeyboardComponent::horizontalKeyboard)
{
    setLookAndFeel (&lookAndFeel);

    loadButton.setButtonText ("LOAD SOUND");
    loadButton.setColour (juce::TextButton::buttonOnColourId, colours::yellow);
    loadButton.onClick = [this] { openFileChooser(); };
    addAndMakeVisible (loadButton);

    for (auto* l : { &fileLabel, &statusLabel, &rootLabel })
    {
        l->setFont (juce::Font (juce::FontOptions (13.5f, juce::Font::bold)));
        addAndMakeVisible (*l);
    }
    fileLabel.setColour (juce::Label::textColourId, colours::text);
    statusLabel.setColour (juce::Label::textColourId, colours::lime);
    rootLabel.setColour (juce::Label::textColourId, colours::yellow);
    rootLabel.setJustificationType (juce::Justification::centredRight);

    addAndMakeVisible (waveform);
    addAndMakeVisible (spectrum);
    spectrum.onSelectionChange = [this] (uint64_t mask) { processor.setSelection (mask); };

    struct Preset { const char* name; juce::Colour colour; const char* tip; };
    const Preset presets[] = {
        { "ALL",    colours::cyan,    "Select every partial" },
        { "NONE",   colours::cyan,    "Deselect every partial" },
        { "INVERT", colours::cyan,    "Swap selected and unselected partials" },
        { "LOW",    colours::magenta, "Lowest third of the partials" },
        { "MID",    colours::magenta, "Middle third of the partials" },
        { "HIGH",   colours::magenta, "Highest third of the partials" },
        { "EVEN",   colours::yellow,  "Even harmonics (2, 4, 6...) of the fundamental" },
        { "ODD",    colours::yellow,  "Fundamental and odd harmonics (1, 3, 5...)" },
    };
    for (const auto& preset : presets)
    {
        auto* b = presetButtons.add (new juce::TextButton (preset.name));
        b->setColour (juce::TextButton::buttonOnColourId, preset.colour);
        b->setTooltip (preset.tip);
        const juce::String name (preset.name);
        b->onClick = [this, name] { applyPreset (name); };
        addAndMakeVisible (b);
    }

    selectionHint.setText ("Click a partial to toggle it, drag to paint several.", juce::dontSendNotification);
    selectionHint.setColour (juce::Label::textColourId, colours::dim);
    selectionHint.setFont (juce::Font (juce::FontOptions (12.5f)));
    selectionHint.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (selectionHint);

    addKnob (npartials,  "npartials",  "Maximum number of partials kept by the analysis", colours::cyan);
    addKnob (skip,       "skip",       "Margin after the attack peak before the tail starts", colours::cyan);
    addKnob (prominence, "prominence", "How far a peak must rise above the noise floor to count as a partial", colours::cyan);
    addKnob (fmin,       "fmin",       "Lowest frequency analysed", colours::cyan);
    addKnob (fmax,       "fmax",       "Highest frequency analysed", colours::cyan);

    addKnob (mix,        "mix",        "0: the real sound, filtered. 1: additive resynthesis with sine waves.", colours::magenta);
    addKnob (residual,   "residual",   "How much of the original sound is kept outside the partials (breath, noise). 1 = untouched tail.", colours::magenta);
    addKnob (bandwidth,  "bandwidth",  "Width of the band kept around each partial. Wide: more grain. Narrow: purer.", colours::magenta);
    addKnob (contrast,   "contrast",   "Resynthesis: 0 = all partials at the same level, 1 = natural levels", colours::magenta);
    addKnob (width,      "width",      "Resynthesis: stereo spread of the partials", colours::magenta);
    addToggle (loop,     "loop",       "Seamless loop: the note holds as long as the key is down", colours::magenta);
    addToggle (flatten,  "flatten",    "Compensates the natural decay for a steady drone", colours::magenta);

    addKnob (attack,     "attack",     "Fade-in when a key is pressed", colours::lime);
    addKnob (release,    "release",    "Fade-out after the key is released", colours::lime);
    addKnob (gain,       "gain",       "Output volume", colours::lime);
    addKnob (root,       "root",       "Key that plays the sound at its original pitch (when Auto root is off)", colours::lime);
    addToggle (rootAuto, "rootAuto",   "Uses the detected fundamental: the keyboard plays in tune", colours::lime);
    rootAuto.button.onStateChange = [this] { root.slider.setEnabled (! rootAuto.button.getToggleState()); };
    root.slider.setEnabled (! rootAuto.button.getToggleState());

    keyboard.setColour (juce::MidiKeyboardComponent::keyDownOverlayColourId, colours::magenta);
    keyboard.setColour (juce::MidiKeyboardComponent::mouseOverKeyOverlayColourId, colours::cyan.withAlpha (0.4f));
    keyboard.setColour (juce::MidiKeyboardComponent::blackNoteColourId, juce::Colour (0xff2a0f55));
    keyboard.setColour (juce::MidiKeyboardComponent::keySeparatorLineColourId, juce::Colour (0xffc9b8ff));
    keyboard.setColour (juce::MidiKeyboardComponent::shadowColourId, colours::magenta.withAlpha (0.4f));
    keyboard.setColour (juce::MidiKeyboardComponent::upDownButtonBackgroundColourId, colours::panel);
    keyboard.setColour (juce::MidiKeyboardComponent::upDownButtonArrowColourId, colours::cyan);
    keyboard.setAvailableRange (24, 108);
    keyboard.setOctaveForMiddleC (4);
    addAndMakeVisible (keyboard);

    setSize (editorWidth, editorHeight);
    refresh();
    startTimerHz (15);
}

SillageEditor::~SillageEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void SillageEditor::addKnob (Knob& k, const juce::String& paramId, const juce::String& tooltip, juce::Colour colour)
{
    k.slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 76, 16);
    k.slider.setTooltip (tooltip);
    k.slider.setColour (juce::Slider::rotarySliderFillColourId, colour);
    k.slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    k.slider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    k.slider.setColour (juce::Slider::textBoxTextColourId, colours::text);
    addAndMakeVisible (k.slider);
    k.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (processor.apvts, paramId, k.slider);

    k.label.setText (processor.apvts.getParameter (paramId)->getName (32).toUpperCase(), juce::dontSendNotification);
    k.label.setJustificationType (juce::Justification::centred);
    k.label.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
    k.label.setMinimumHorizontalScale (0.65f);
    k.label.setColour (juce::Label::textColourId, colour);
    addAndMakeVisible (k.label);
}

void SillageEditor::addToggle (Toggle& t, const juce::String& paramId, const juce::String& tooltip, juce::Colour colour)
{
    t.button.setButtonText (processor.apvts.getParameter (paramId)->getName (32).toUpperCase());
    t.button.setClickingTogglesState (true);
    t.button.setTooltip (tooltip);
    t.button.setColour (juce::TextButton::buttonOnColourId, colour);
    addAndMakeVisible (t.button);
    t.attachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (processor.apvts, paramId, t.button);
}

//==============================================================================
void SillageEditor::timerCallback()
{
    if (processor.getVersion() != lastVersion)
        refresh();
}

void SillageEditor::refresh()
{
    lastVersion = processor.getVersion();
    auto source = processor.getSource();
    auto analysis = processor.getAnalysis();

    fileLabel.setText (source != nullptr ? source->name : juce::String(), juce::dontSendNotification);
    statusLabel.setText (processor.getStatus(), juce::dontSendNotification);

    if (analysis != nullptr && analysis->ok && analysis->fundamental > 0.0)
        rootLabel.setText ("Fundamental: " + juce::String (analysis->fundamental, 1) + " Hz  ("
                           + SillageProcessor::noteName (processor.getDetectedRootNote()) + ")",
                           juce::dontSendNotification);
    else
        rootLabel.setText ({}, juce::dontSendNotification);

    waveform.setData (source, analysis, processor.getTailForDisplay());
    spectrum.setData (analysis, processor.getSelection());
}

void SillageEditor::applyPreset (const juce::String& name)
{
    auto analysis = processor.getAnalysis();
    if (analysis == nullptr || ! analysis->ok) return;

    const int n = (int) analysis->partials.size();
    const uint64_t all = sillage::allPartialsMask (n);
    uint64_t mask = 0;

    auto range = [&] (int from, int to)
    {
        uint64_t m = 0;
        for (int i = from; i < to; ++i) m |= uint64_t (1) << i;
        return m;
    };
    auto harmonics = [&] (bool even)
    {
        uint64_t m = 0;
        const double f0 = analysis->fundamental;
        for (int i = 0; i < n; ++i)
        {
            const int h = f0 > 0.0 ? std::max (1, (int) std::round (analysis->partials[(size_t) i].freq / f0)) : i + 1;
            if ((h % 2 == 0) == even) m |= uint64_t (1) << i;
        }
        return m;
    };

    if      (name == "ALL")    mask = all;
    else if (name == "NONE")   mask = 0;
    else if (name == "INVERT") mask = ~processor.getSelection() & all;
    else if (name == "LOW")    mask = range (0, (n + 2) / 3);
    else if (name == "MID")    mask = range ((n + 2) / 3, (2 * n + 2) / 3);
    else if (name == "HIGH")   mask = range ((2 * n + 2) / 3, n);
    else if (name == "EVEN")   mask = harmonics (true);
    else if (name == "ODD")    mask = harmonics (false);

    processor.setSelection (mask);
    spectrum.setData (analysis, mask);
}

void SillageEditor::openFileChooser()
{
    chooser = std::make_unique<juce::FileChooser> ("Choose a sound", juce::File(),
                                                   "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& fc)
                          {
                              const auto file = fc.getResult();
                              if (file.existsAsFile())
                                  processor.loadSample (file);
                          });
}

bool SillageEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& f : files)
        if (juce::File (f).hasFileExtension ("wav;aif;aiff;flac;ogg;mp3"))
            return true;
    return false;
}

void SillageEditor::filesDropped (const juce::StringArray& files, int, int)
{
    for (const auto& f : files)
        if (processor.loadSample (juce::File (f)))
            break;
}

//==============================================================================
void SillageEditor::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();

    // Deep violet background with two soft neon glows
    g.setGradientFill (juce::ColourGradient (colours::backgroundTop, 0.0f, 0.0f,
                                             colours::backgroundBottom, 0.0f, bounds.getBottom(), false));
    g.fillAll();
    g.setGradientFill (juce::ColourGradient (colours::magenta.withAlpha (0.22f), bounds.getRight(), 0.0f,
                                             colours::magenta.withAlpha (0.0f), bounds.getRight() - 520.0f, 0.0f, true));
    g.fillAll();
    g.setGradientFill (juce::ColourGradient (colours::cyan.withAlpha (0.16f), 0.0f, bounds.getBottom(),
                                             colours::cyan.withAlpha (0.0f), 480.0f, bounds.getBottom(), true));
    g.fillAll();

    // Title in a neon gradient, with a glow
    const juce::Rectangle<float> titleArea (12.0f, 12.0f, 140.0f, 34.0f);
    const juce::Font titleFont (juce::FontOptions (26.0f, juce::Font::bold));
    juce::GlyphArrangement glyphs;
    glyphs.addFittedText (titleFont, "SILLAGE", titleArea.getX(), titleArea.getY(), titleArea.getWidth(),
                          titleArea.getHeight(), juce::Justification::centredLeft, 1);
    juce::Path titlePath;
    glyphs.createPath (titlePath);
    colours::strokeGlow (g, titlePath, colours::magenta.withAlpha (0.6f), 1.0f);
    juce::ColourGradient titleGradient (colours::cyan, titleArea.getX(), 0.0f, colours::yellow, titleArea.getRight() - 20.0f, 0.0f, false);
    titleGradient.addColour (0.5, colours::magenta);
    g.setGradientFill (titleGradient);
    g.fillPath (titlePath);

    auto drawGroup = [&] (juce::Rectangle<int> r, const juce::String& name, juce::Colour neon)
    {
        const auto rf = r.toFloat();
        g.setColour (colours::panel.withAlpha (0.85f));
        g.fillRoundedRectangle (rf, 10.0f);
        g.setGradientFill (juce::ColourGradient (neon.withAlpha (0.18f), rf.getTopLeft(),
                                                 neon.withAlpha (0.0f), rf.getTopLeft().translated (0.0f, 60.0f), false));
        g.fillRoundedRectangle (rf, 10.0f);
        juce::Path border;
        border.addRoundedRectangle (rf.reduced (0.5f), 10.0f);
        colours::strokeGlow (g, border, neon.withAlpha (0.7f), 1.0f);
        g.setColour (neon);
        g.setFont (juce::Font (juce::FontOptions (13.0f, juce::Font::bold)));
        g.drawText (name, r.reduced (12, 6).removeFromTop (16), juce::Justification::left);
    };
    drawGroup (analysisArea, "ANALYSIS", colours::cyan);
    drawGroup (soundArea, "SOUND", colours::magenta);
    drawGroup (playArea, "PLAY", colours::lime);
}

void SillageEditor::layoutGroup (juce::Rectangle<int> area, std::initializer_list<Knob*> knobs,
                                 std::initializer_list<Toggle*> toggles)
{
    auto r = area.reduced (10, 6);
    r.removeFromTop (20);
    if (toggles.size() > 0)
    {
        auto column = r.removeFromRight (90).reduced (2, 4);
        const int h = 30;
        int y = column.getY() + (column.getHeight() - (int) toggles.size() * (h + 8)) / 2;
        for (auto* t : toggles) { t->button.setBounds (column.getX(), y, column.getWidth(), h); y += h + 8; }
    }
    const int cell = r.getWidth() / (int) knobs.size();
    for (auto* k : knobs)
    {
        auto c = r.removeFromLeft (cell);
        k->label.setBounds (c.removeFromTop (16));
        k->slider.setBounds (c.reduced (2, 0));
    }
}

void SillageEditor::resized()
{
    auto r = getLocalBounds().reduced (12);

    auto header = r.removeFromTop (34);
    header.removeFromLeft (140); // title, painted
    loadButton.setBounds (header.removeFromLeft (140).reduced (0, 2));
    header.removeFromLeft (12);
    rootLabel.setBounds (header.removeFromRight (320));
    fileLabel.setBounds (header.removeFromLeft (250));
    statusLabel.setBounds (header);

    r.removeFromTop (8);
    waveform.setBounds (r.removeFromTop (78));
    r.removeFromTop (8);

    keyboard.setBounds (r.removeFromBottom (56));
    keyboard.setKeyWidth ((float) keyboard.getWidth() / 50.0f); // 50 white keys from C1 to C8
    r.removeFromBottom (10);

    auto groups = r.removeFromBottom (150);
    r.removeFromBottom (8);

    auto presets = r.removeFromBottom (30);
    for (auto* b : presetButtons)
        b->setBounds (presets.removeFromLeft (84).reduced (2, 0));
    selectionHint.setBounds (presets);
    r.removeFromBottom (8);
    spectrum.setBounds (r);

    const int gap = 10;
    const int total = groups.getWidth() - 2 * gap;
    analysisArea = groups.removeFromLeft (total * 30 / 100);
    groups.removeFromLeft (gap);
    soundArea = groups.removeFromLeft (total * 40 / 100);
    groups.removeFromLeft (gap);
    playArea = groups;

    layoutGroup (analysisArea, { &npartials, &skip, &prominence, &fmin, &fmax }, {});
    layoutGroup (soundArea, { &mix, &residual, &bandwidth, &contrast, &width }, { &loop, &flatten });
    layoutGroup (playArea, { &attack, &release, &gain, &root }, { &rootAuto });
}
