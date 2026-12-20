#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "dsp/TailAnalyzer.h"
#include "dsp/TailRenderer.h"
#include <cmath>

namespace
{
    constexpr int numVoices = 16;
    constexpr double maxSourceSeconds = 120.0;
    constexpr int debounceMs = 200;

    juce::String u (const char* utf8) { return juce::String::fromUTF8 (utf8); }

    const juce::StringArray analysisParams { "npartials", "skip", "prominence", "fmin", "fmax" };
    const juce::StringArray renderParams   { "residual", "bandwidth", "loop", "flatten" };

    std::unique_ptr<juce::AudioParameterFloat> floatParam (const char* id, const juce::String& name,
                                                           juce::NormalisableRange<float> range, float def,
                                                           const juce::String& unit, int decimals)
    {
        return std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { id, 1 }, name, range, def,
            juce::AudioParameterFloatAttributes()
                .withLabel (unit)
                .withStringFromValueFunction ([unit, decimals] (float v, int)
                {
                    return juce::String (v, decimals) + (unit.isEmpty() ? juce::String() : " " + unit);
                }));
    }

    juce::NormalisableRange<float> skewed (float lo, float hi, float centre)
    {
        juce::NormalisableRange<float> r (lo, hi);
        r.setSkewForCentre (centre);
        return r;
    }
}

juce::String SillageProcessor::noteName (double midiNote)
{
    const int nearest = (int) std::round (midiNote);
    const int cents = (int) std::round ((midiNote - nearest) * 100.0);
    auto name = juce::MidiMessage::getMidiNoteName (nearest, true, true, 3);
    if (cents != 0)
        name << (cents > 0 ? " +" : " ") << cents << " ct";
    return name;
}

juce::AudioProcessorValueTreeState::ParameterLayout SillageProcessor::createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    // Analysis (re-analyses the sound)
    layout.add (std::make_unique<juce::AudioParameterInt> (juce::ParameterID { "npartials", 1 }, u ("Partiels"), 1, sillage::maxPartials, 32));
    layout.add (floatParam ("skip",       u ("D\xc3\xa9" "but queue"), skewed (0.0f, 2000.0f, 200.0f), 150.0f, "ms", 0));
    layout.add (floatParam ("prominence", u ("\xc3\x89mergence"),  { 0.0f, 40.0f, 0.1f }, 12.0f, "dB", 1));
    layout.add (floatParam ("fmin",       u ("Fr\xc3\xa9q. min"), skewed (10.0f, 2000.0f, 100.0f), 30.0f, "Hz", 0));
    layout.add (floatParam ("fmax",       u ("Fr\xc3\xa9q. max"), skewed (500.0f, 20000.0f, 5000.0f), 10000.0f, "Hz", 0));

    // Rendering (rebuilds the tail)
    layout.add (floatParam ("residual",  u ("R\xc3\xa9sidu"), { 0.0f, 1.0f }, 0.0f, "", 2));
    layout.add (floatParam ("bandwidth", u ("Bande"), skewed (3.0f, 200.0f, 25.0f), 20.0f, "Hz", 1));
    layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { "loop", 1 }, u ("Boucle"), true));
    layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { "flatten", 1 }, u ("Tenue"), false));

    // Real time
    layout.add (floatParam ("mix",      u ("Filtr\xc3\xa9 / Synth"), { 0.0f, 1.0f }, 0.0f, "", 2));
    layout.add (floatParam ("contrast", u ("Contraste"), { 0.0f, 1.0f }, 1.0f, "", 2));
    layout.add (floatParam ("width",    u ("Largeur"), { 0.0f, 1.0f }, 0.6f, "", 2));
    layout.add (floatParam ("attack",   u ("Attaque"), skewed (0.005f, 10.0f, 0.3f), 0.05f, "s", 3));
    layout.add (floatParam ("release",  u ("Rel\xc3\xa2" "chement"), skewed (0.01f, 20.0f, 1.0f), 1.5f, "s", 2));
    layout.add (floatParam ("gain",     u ("Volume"), { -48.0f, 12.0f, 0.1f }, 0.0f, "dB", 1));
    layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { "rootAuto", 1 }, u ("Note auto"), true));
    layout.add (std::make_unique<juce::AudioParameterInt> (juce::ParameterID { "root", 1 }, u ("Note de base"), 0, 127, 60,
        juce::AudioParameterIntAttributes().withStringFromValueFunction ([] (int v, int)
        {
            return juce::MidiMessage::getMidiNoteName (v, true, true, 3);
        })));

    return layout;
}

SillageProcessor::SillageProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "SillageState", createLayout())
{
    formatManager.registerBasicFormats();

    mix      = apvts.getRawParameterValue ("mix");
    contrast = apvts.getRawParameterValue ("contrast");
    width    = apvts.getRawParameterValue ("width");
    attack   = apvts.getRawParameterValue ("attack");
    release  = apvts.getRawParameterValue ("release");
    gainDb   = apvts.getRawParameterValue ("gain");

    synth.addSound (new sillage::SillageSound());
    for (int i = 0; i < numVoices; ++i)
        synth.addVoice (new sillage::SillageVoice (*this));

    for (auto& id : analysisParams) apvts.addParameterListener (id, this);
    for (auto& id : renderParams)   apvts.addParameterListener (id, this);

    status = u ("Charge un son (glisser-d\xc3\xa9poser ou bouton \xc2\xab Charger \xc2\xbb)");
    startTimerHz (20);
}

SillageProcessor::~SillageProcessor()
{
    alive->store (false);
    stopTimer();
    for (auto& id : analysisParams) apvts.removeParameterListener (id, this);
    for (auto& id : renderParams)   apvts.removeParameterListener (id, this);
    pool.removeAllJobs (true, 10000);
}

bool SillageProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo();
}

void SillageProcessor::prepareToPlay (double sampleRate, int)
{
    synth.setCurrentPlaybackSampleRate (sampleRate);
    keyboardState.reset();
}

void SillageProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    buffer.clear();
    keyboardState.processNextMidiBuffer (midi, 0, buffer.getNumSamples(), true);
    synth.renderNextBlock (buffer, midi, 0, buffer.getNumSamples());
}

sillage::RenderedTail::Ptr SillageProcessor::getCurrentTail()
{
    const juce::SpinLock::ScopedLockType lock (tailLock);
    return currentTail;
}

double SillageProcessor::getRootNote()
{
    if (apvts.getRawParameterValue ("rootAuto")->load() > 0.5f)
        return detectedRoot.load();
    return (double) apvts.getRawParameterValue ("root")->load();
}

//==============================================================================
bool SillageProcessor::loadSample (const juce::File& file, bool keepSelection)
{
    std::unique_ptr<juce::AudioFormatReader> reader (formatManager.createReaderFor (file));
    if (reader == nullptr)
    {
        status = u ("Format non reconnu : ") + file.getFileName();
        ++version;
        return false;
    }

    const auto length = (int) std::min<juce::int64> (reader->lengthInSamples,
                                                      (juce::int64) (reader->sampleRate * maxSourceSeconds));
    const int channels = (int) reader->numChannels;
    juce::AudioBuffer<float> temp (channels, length);
    reader->read (&temp, 0, length, 0, true, true);

    sillage::SourceAudio::Ptr newSource = new sillage::SourceAudio();
    newSource->sampleRate = reader->sampleRate;
    newSource->name = file.getFileName();
    newSource->path = file.getFullPathName();
    newSource->mono.setSize (1, length);
    newSource->mono.clear();
    for (int c = 0; c < channels; ++c)
        newSource->mono.addFrom (0, 0, temp, c, 0, length, 1.0f / (float) channels);

    source = newSource;
    keepSelectionOnNextAnalysis = keepSelection;
    analysisDirty = false;
    renderDirty = false;
    launchJob (true);
    return true;
}

void SillageProcessor::setSelection (uint64_t mask)
{
    selectionMask = mask;
    renderDirty = true;
    lastChangeMs = juce::Time::currentTimeMillis();
    ++version;
}

void SillageProcessor::parameterChanged (const juce::String& id, float)
{
    // May be called from the audio thread (automation): only flags here.
    if (analysisParams.contains (id)) analysisDirty = true;
    else                              renderDirty = true;
    lastChangeMs = juce::Time::currentTimeMillis();
}

void SillageProcessor::timerCallback()
{
    // Tails that no voice holds any more can now be freed, here on the message thread.
    for (int i = keepAlive.size(); --i >= 0;)
        if (keepAlive.getObjectPointerUnchecked (i)->getReferenceCount() == 1
              && keepAlive.getObjectPointerUnchecked (i) != currentTail.get())
            keepAlive.remove (i);

    if (source == nullptr || ! (analysisDirty || renderDirty))
        return;
    if (juce::Time::currentTimeMillis() - lastChangeMs.load() < debounceMs)
        return;

    const bool reanalyse = analysisDirty.exchange (false) || analysis == nullptr;
    renderDirty = false;
    launchJob (reanalyse);
}

sillage::AnalysisSettings SillageProcessor::currentAnalysisSettings() const
{
    sillage::AnalysisSettings s;
    s.maxPartials  = (int) apvts.getRawParameterValue ("npartials")->load();
    s.skipMs       = apvts.getRawParameterValue ("skip")->load();
    s.prominenceDb = apvts.getRawParameterValue ("prominence")->load();
    s.fMin         = apvts.getRawParameterValue ("fmin")->load();
    s.fMax         = std::max (s.fMin + 10.0, (double) apvts.getRawParameterValue ("fmax")->load());
    return s;
}

sillage::RenderSettings SillageProcessor::currentRenderSettings() const
{
    sillage::RenderSettings s;
    s.residual    = apvts.getRawParameterValue ("residual")->load();
    s.bandwidthHz = apvts.getRawParameterValue ("bandwidth")->load();
    s.loop        = apvts.getRawParameterValue ("loop")->load() > 0.5f;
    s.flatten     = apvts.getRawParameterValue ("flatten")->load() > 0.5f;
    return s;
}

void SillageProcessor::launchJob (bool reanalyse)
{
    if (source == nullptr)
        return;

    const int generation = ++jobGeneration;
    auto src = source;
    auto previous = analysis;
    auto aSettings = currentAnalysisSettings();
    auto rSettings = currentRenderSettings();
    const uint64_t mask = selectionMask.load();
    const bool keepMask = keepSelectionOnNextAnalysis;
    keepSelectionOnNextAnalysis = false;
    auto aliveFlag = alive;

    busy = true;
    status = reanalyse ? u ("Analyse\xe2\x80\xa6") : u ("Rendu\xe2\x80\xa6");
    ++version;

    pool.addJob ([this, generation, src, previous, aSettings, rSettings, mask, reanalyse, keepMask, aliveFlag]
    {
        auto an = reanalyse ? sillage::analyseTail (*src, aSettings) : previous;
        const uint64_t useMask = (reanalyse && ! keepMask) ? sillage::allPartialsMask ((int) an->partials.size()) : mask;
        auto tail = sillage::renderTail (*src, *an, useMask, rSettings);

        juce::MessageManager::callAsync ([this, generation, an, tail, useMask, aliveFlag]
        {
            if (! aliveFlag->load() || generation != jobGeneration)
                return;

            analysis = an;
            selectionMask = useMask;
            if (an->fundamental > 0.0)
                detectedRoot = 69.0 + 12.0 * std::log2 (an->fundamental / 440.0);
            installTail (an->ok ? tail : nullptr);
            busy = false;
            status = an->message;
            ++version;
        });
    });
}

void SillageProcessor::installTail (sillage::RenderedTail::Ptr tail)
{
    if (tail != nullptr)
        keepAlive.add (tail);

    const juce::SpinLock::ScopedLockType lock (tailLock);
    currentTail = tail;
}

//==============================================================================
void SillageProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto state = apvts.copyState();
    state.setProperty ("samplePath", source != nullptr ? source->path : juce::String(), nullptr);
    state.setProperty ("selection", juce::String::toHexString ((juce::int64) selectionMask.load()), nullptr);
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, dest);
}

void SillageProcessor::setStateInformation (const void* data, int size)
{
    auto xml = getXmlFromBinary (data, size);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType()))
        return;

    auto state = juce::ValueTree::fromXml (*xml);
    const auto path = state.getProperty ("samplePath").toString();
    const auto selection = state.getProperty ("selection").toString();
    apvts.replaceState (state);

    if (selection.isNotEmpty())
        selectionMask = (uint64_t) selection.getHexValue64();

    const juce::File file (path);
    if (path.isNotEmpty() && file.existsAsFile())
    {
        auto aliveFlag = alive;
        auto load = [this, file, aliveFlag] { if (aliveFlag->load()) loadSample (file, true); };
        if (juce::MessageManager::getInstance()->isThisTheMessageThread()) load();
        else juce::MessageManager::callAsync (load);
    }
    else if (path.isNotEmpty())
    {
        status = u ("Son introuvable : ") + path;
        ++version;
    }
}

juce::AudioProcessorEditor* SillageProcessor::createEditor()
{
    return new SillageEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new SillageProcessor();
}
