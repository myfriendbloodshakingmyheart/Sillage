#include "PluginEditor.h"
#include <cmath>

using namespace sillage::ui;

namespace
{
    juce::String u (const char* utf8) { return juce::String::fromUTF8 (utf8); }

    constexpr int editorWidth = 1120, editorHeight = 668;
}

SillageEditor::SillageEditor (SillageProcessor& p)
    : AudioProcessorEditor (p), processor (p),
      keyboard (p.keyboardState, juce::MidiKeyboardComponent::horizontalKeyboard)
{
    setLookAndFeel (&lookAndFeel);

    title.setText ("SILLAGE", juce::dontSendNotification);
    title.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    title.setColour (juce::Label::textColourId, colours::accent);
    addAndMakeVisible (title);

    loadButton.setButtonText ("Charger un son");
    loadButton.onClick = [this] { openFileChooser(); };
    addAndMakeVisible (loadButton);

    for (auto* l : { &fileLabel, &statusLabel, &rootLabel })
    {
        l->setFont (juce::Font (juce::FontOptions (13.0f)));
        addAndMakeVisible (*l);
    }
    statusLabel.setColour (juce::Label::textColourId, colours::dim);
    rootLabel.setJustificationType (juce::Justification::centredRight);

    addAndMakeVisible (waveform);
    addAndMakeVisible (spectrum);
    spectrum.onSelectionChange = [this] (uint64_t mask) { processor.setSelection (mask); };

    const juce::StringArray presetNames { "Tous", "Aucun", "Inverser", "Graves", u ("M\xc3\xa9" "diums"), "Aigus", "Pairs", "Impairs" };
    for (const auto& name : presetNames)
    {
        auto* b = presetButtons.add (new juce::TextButton (name));
        const auto label = b->getButtonText();
        b->onClick = [this, label] { applyPreset (label); };
        addAndMakeVisible (b);
    }
    presetButtons[6]->setTooltip (u ("Harmoniques pairs (2, 4, 6\xe2\x80\xa6) par rapport \xc3\xa0 la fondamentale"));
    presetButtons[7]->setTooltip (u ("Fondamentale et harmoniques impairs (1, 3, 5\xe2\x80\xa6)"));

    selectionHint.setText (u ("Clique un partiel pour l'activer ou le couper, glisse pour en peindre plusieurs."),
                           juce::dontSendNotification);
    selectionHint.setColour (juce::Label::textColourId, colours::dim);
    selectionHint.setFont (juce::Font (juce::FontOptions (12.0f)));
    selectionHint.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (selectionHint);

    addKnob (npartials,  "npartials",  u ("Nombre maximum de partiels gard\xc3\xa9s par l'analyse"));
    addKnob (skip,       "skip",       u ("Marge apr\xc3\xa8s le pic d'attaque avant le d\xc3\xa9" "but de la queue"));
    addKnob (prominence, "prominence", u ("De combien un pic doit d\xc3\xa9passer le bruit de fond pour compter comme partiel"));
    addKnob (fmin,       "fmin",       u ("Fr\xc3\xa9quence la plus grave analys\xc3\xa9" "e"));
    addKnob (fmax,       "fmax",       u ("Fr\xc3\xa9quence la plus aigu\xc3\xab analys\xc3\xa9" "e"));

    addKnob (mix,        "mix",        u ("0 : le vrai son filtr\xc3\xa9. 1 : resynth\xc3\xa8se par sinuso\xc3\xaf" "des."));
    addKnob (residual,   "residual",   u ("Part du son d'origine gard\xc3\xa9" "e hors des partiels (souffle, bruit). 1 = queue intacte."));
    addKnob (bandwidth,  "bandwidth",  u ("Largeur de la bande gard\xc3\xa9" "e autour de chaque partiel. Large : plus de grain, \xc3\xa9troit : plus pur."));
    addKnob (contrast,   "contrast",   u ("Resynth\xc3\xa8se : 0 = tous les partiels au m\xc3\xaame niveau, 1 = niveaux naturels"));
    addKnob (width,      "width",      u ("Resynth\xc3\xa8se : r\xc3\xa9partition des partiels dans la st\xc3\xa9r\xc3\xa9o"));
    addToggle (loop,     "loop",       u ("Boucle sans couture : la note tient tant que la touche est enfonc\xc3\xa9" "e"));
    addToggle (flatten,  "flatten",    u ("Compense la d\xc3\xa9" "croissance naturelle pour obtenir un drone stable"));

    addKnob (attack,     "attack",     u ("Mont\xc3\xa9" "e du son \xc3\xa0 l'appui de la touche"));
    addKnob (release,    "release",    u ("Extinction apr\xc3\xa8s le rel\xc3\xa2" "chement de la touche"));
    addKnob (gain,       "gain",       u ("Volume de sortie"));
    addKnob (root,       "root",       u ("Touche qui joue le son \xc3\xa0 sa hauteur d'origine (si Note auto est coup\xc3\xa9" "e)"));
    addToggle (rootAuto, "rootAuto",   u ("Utilise la fondamentale d\xc3\xa9tect\xc3\xa9" "e : le clavier joue juste"));
    rootAuto.button.onStateChange = [this] { root.slider.setEnabled (! rootAuto.button.getToggleState()); };
    root.slider.setEnabled (! rootAuto.button.getToggleState());

    keyboard.setColour (juce::MidiKeyboardComponent::keyDownOverlayColourId, colours::accent);
    keyboard.setColour (juce::MidiKeyboardComponent::mouseOverKeyOverlayColourId, colours::accent.withAlpha (0.3f));
    keyboard.setAvailableRange (24, 108);
    keyboard.setKeyWidth (16.0f);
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

void SillageEditor::addKnob (Knob& k, const juce::String& paramId, const juce::String& tooltip)
{
    k.slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 76, 16);
    k.slider.setTooltip (tooltip);
    k.slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    k.slider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    k.slider.setColour (juce::Slider::textBoxTextColourId, colours::text);
    addAndMakeVisible (k.slider);
    k.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (processor.apvts, paramId, k.slider);

    k.label.setText (processor.apvts.getParameter (paramId)->getName (32), juce::dontSendNotification);
    k.label.setJustificationType (juce::Justification::centred);
    k.label.setFont (juce::Font (juce::FontOptions (11.5f)));
    k.label.setMinimumHorizontalScale (0.65f);
    k.label.setColour (juce::Label::textColourId, colours::dim);
    addAndMakeVisible (k.label);
}

void SillageEditor::addToggle (Toggle& t, const juce::String& paramId, const juce::String& tooltip)
{
    t.button.setButtonText (processor.apvts.getParameter (paramId)->getName (32));
    t.button.setClickingTogglesState (true);
    t.button.setTooltip (tooltip);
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
        rootLabel.setText (u ("Fondamentale : ") + juce::String (analysis->fundamental, 1) + " Hz  ("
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

    if      (name == "Tous")                mask = all;
    else if (name == "Aucun")               mask = 0;
    else if (name == "Inverser")            mask = ~processor.getSelection() & all;
    else if (name == "Graves")              mask = range (0, (n + 2) / 3);
    else if (name == u ("M\xc3\xa9" "diums")) mask = range ((n + 2) / 3, (2 * n + 2) / 3);
    else if (name == "Aigus")               mask = range ((2 * n + 2) / 3, n);
    else if (name == "Pairs")               mask = harmonics (true);
    else if (name == "Impairs")             mask = harmonics (false);

    processor.setSelection (mask);
    spectrum.setData (analysis, mask);
}

void SillageEditor::openFileChooser()
{
    chooser = std::make_unique<juce::FileChooser> ("Choisir un son", juce::File(),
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
    g.fillAll (colours::background);

    auto drawGroup = [&] (juce::Rectangle<int> r, const juce::String& name)
    {
        g.setColour (colours::panel);
        g.fillRoundedRectangle (r.toFloat(), 8.0f);
        g.setColour (colours::outline);
        g.drawRoundedRectangle (r.toFloat().reduced (0.5f), 8.0f, 1.0f);
        g.setColour (colours::accent);
        g.setFont (juce::Font (juce::FontOptions (12.0f, juce::Font::bold)));
        g.drawText (name, r.reduced (12, 6).removeFromTop (16), juce::Justification::left);
    };
    drawGroup (analysisArea, "ANALYSE");
    drawGroup (soundArea, "SON");
    drawGroup (playArea, "JEU");
}

void SillageEditor::layoutGroup (juce::Rectangle<int> area, std::initializer_list<Knob*> knobs,
                                 std::initializer_list<Toggle*> toggles)
{
    auto r = area.reduced (10, 6);
    r.removeFromTop (20);
    if (toggles.size() > 0)
    {
        auto column = r.removeFromRight (84).reduced (2, 4);
        const int h = 28;
        const int top = column.getY() + (column.getHeight() - (int) toggles.size() * (h + 8)) / 2;
        int y = top;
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
    title.setBounds (header.removeFromLeft (120));
    loadButton.setBounds (header.removeFromLeft (140).reduced (0, 3));
    header.removeFromLeft (10);
    rootLabel.setBounds (header.removeFromRight (300));
    fileLabel.setBounds (header.removeFromLeft (260));
    statusLabel.setBounds (header);

    r.removeFromTop (8);
    waveform.setBounds (r.removeFromTop (78));
    r.removeFromTop (8);

    keyboard.setBounds (r.removeFromBottom (56));
    keyboard.setKeyWidth ((float) keyboard.getWidth() / 50.0f); // 50 white keys from C0 to C7
    r.removeFromBottom (10);

    auto groups = r.removeFromBottom (150);
    r.removeFromBottom (8);

    auto presets = r.removeFromBottom (28);
    for (auto* b : presetButtons)
    {
        b->setBounds (presets.removeFromLeft (84).reduced (2, 0));
    }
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
