#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include "dsp/SillageTypes.h"
#include "dsp/SillageVoice.h"
#include <atomic>
#include <memory>

class SillageProcessor : public juce::AudioProcessor,
                         public sillage::VoiceContext,
                         private juce::AudioProcessorValueTreeState::Listener,
                         private juce::Timer
{
public:
    SillageProcessor();
    ~SillageProcessor() override;

    // AudioProcessor
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Sillage"; }
    bool acceptsMidi() const override  { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 20.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // VoiceContext
    sillage::RenderedTail::Ptr getCurrentTail() override;
    double getRootNote() override;

    // Used by the editor (message thread)
    bool loadSample (const juce::File& file, bool keepSelection = false);
    void setSelection (uint64_t mask);
    uint64_t getSelection() const { return selectionMask.load(); }

    sillage::SourceAudio::Ptr getSource() const        { return source; }
    sillage::AnalysisResult::Ptr getAnalysis() const   { return analysis; }
    sillage::RenderedTail::Ptr getTailForDisplay()     { return getCurrentTail(); }
    juce::String getStatus() const                     { return status; }
    bool isBusy() const                                { return busy; }
    int getVersion() const                             { return version.load(); }
    double getDetectedRootNote() const                 { return detectedRoot.load(); }

    juce::AudioProcessorValueTreeState apvts;
    juce::MidiKeyboardState keyboardState;

    static juce::String noteName (double midiNote);

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    void parameterChanged (const juce::String& id, float value) override;
    void timerCallback() override;
    void launchJob (bool reanalyse);
    sillage::AnalysisSettings currentAnalysisSettings() const;
    sillage::RenderSettings currentRenderSettings() const;
    void installTail (sillage::RenderedTail::Ptr tail);

    juce::Synthesiser synth;
    juce::AudioFormatManager formatManager;

    sillage::SourceAudio::Ptr source;
    sillage::AnalysisResult::Ptr analysis;

    juce::SpinLock tailLock;
    sillage::RenderedTail::Ptr currentTail;
    // Keeps every tail a voice may still hold, so that none is ever freed on the audio thread.
    juce::ReferenceCountedArray<sillage::RenderedTail> keepAlive;

    std::atomic<uint64_t> selectionMask { ~uint64_t (0) };
    std::atomic<bool> analysisDirty { false }, renderDirty { false };
    std::atomic<juce::int64> lastChangeMs { 0 };
    std::atomic<int> version { 0 };
    std::atomic<double> detectedRoot { 60.0 };
    bool keepSelectionOnNextAnalysis = false;

    juce::ThreadPool pool { juce::ThreadPoolOptions{}.withNumberOfThreads (1) };
    int jobGeneration = 0;
    bool busy = false;
    juce::String status;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SillageProcessor)
};
