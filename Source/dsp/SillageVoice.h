#pragma once

#include "SillageTypes.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <atomic>

namespace sillage
{

// What a voice needs from the plugin, without depending on it (keeps the DSP testable).
struct VoiceContext
{
    virtual ~VoiceContext() = default;
    virtual RenderedTail::Ptr getCurrentTail() = 0;
    virtual double getRootNote() = 0; // MIDI note (may be fractional) at which the tail plays unchanged

    // Real-time parameters, read once per block.
    std::atomic<float>* mix      = nullptr; // 0 = filtered sample, 1 = resynthesis
    std::atomic<float>* contrast = nullptr; // resynthesis: 0 = equal amplitudes, 1 = natural
    std::atomic<float>* width    = nullptr; // resynthesis stereo spread
    std::atomic<float>* attack   = nullptr; // seconds
    std::atomic<float>* release  = nullptr; // seconds
    std::atomic<float>* gainDb   = nullptr;
};

class SillageSound : public juce::SynthesiserSound
{
public:
    bool appliesToNote (int) override    { return true; }
    bool appliesToChannel (int) override { return true; }
};

class SillageVoice : public juce::SynthesiserVoice
{
public:
    explicit SillageVoice (VoiceContext& context);

    bool canPlaySound (juce::SynthesiserSound*) override;
    void startNote (int midiNote, float velocity, juce::SynthesiserSound*, int pitchWheel) override;
    void stopNote (float velocity, bool allowTailOff) override;
    void pitchWheelMoved (int value) override;
    void controllerMoved (int, int) override {}
    void renderNextBlock (juce::AudioBuffer<float>&, int startSample, int numSamples) override;
    using juce::SynthesiserVoice::renderNextBlock;

private:
    float readSample (double pos) const;
    void updateRates();

    VoiceContext& ctx;
    RenderedTail::Ptr tail;
    juce::ADSR adsr;

    double position = 0.0, pitchRatio = 1.0, bendRatio = 1.0, rate = 1.0;
    float velocityGain = 1.0f;
    juce::SmoothedValue<float> mixSmooth, gainSmooth;

    struct Osc { double phase = 0.0, baseInc = 0.0, inc = 0.0; float amp = 0.0f, gainL = 0.0f, gainR = 0.0f; };
    std::array<Osc, maxPartials> oscs;
    int numOscs = 0;
};

} // namespace sillage
