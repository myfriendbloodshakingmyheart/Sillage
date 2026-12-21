#pragma once

// JUCE wrapper around the shared sillage::Voice.

#include <juce_audio_basics/juce_audio_basics.h>
#include "core/Voice.h"
#include <atomic>

namespace sillage
{

// What a voice needs from the plugin.
struct VoiceContext
{
    virtual ~VoiceContext() = default;
    virtual TailPtr getCurrentTail() = 0;
    virtual double getRootNote() = 0; // MIDI note (may be fractional) at which the tail plays unchanged

    std::atomic<float>* mix      = nullptr;
    std::atomic<float>* contrast = nullptr;
    std::atomic<float>* width    = nullptr;
    std::atomic<float>* attack   = nullptr;
    std::atomic<float>* release  = nullptr;
    std::atomic<float>* gainDb   = nullptr;

    VoiceParams params() const
    {
        auto load = [] (std::atomic<float>* p, float fallback) { return p != nullptr ? p->load (std::memory_order_relaxed) : fallback; };
        VoiceParams v;
        v.mix      = load (mix, 0.0f);
        v.contrast = load (contrast, 1.0f);
        v.width    = load (width, 0.6f);
        v.attack   = load (attack, 0.05f);
        v.release  = load (release, 1.5f);
        v.gainDb   = load (gainDb, 0.0f);
        return v;
    }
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
    explicit SillageVoice (VoiceContext& context) : ctx (context) {}

    bool canPlaySound (juce::SynthesiserSound* s) override { return dynamic_cast<SillageSound*> (s) != nullptr; }

    void setCurrentPlaybackSampleRate (double newRate) override
    {
        juce::SynthesiserVoice::setCurrentPlaybackSampleRate (newRate);
        if (newRate > 0.0)
            voice.prepare (newRate);
    }

    void startNote (int midiNote, float velocity, juce::SynthesiserSound*, int pitchWheel) override
    {
        voice.start (ctx.getCurrentTail(), midiNote, ctx.getRootNote(), velocity, ctx.params());
        if (! voice.isActive())
        {
            clearCurrentNote();
            return;
        }
        pitchWheelMoved (pitchWheel);
    }

    void stopNote (float, bool allowTailOff) override
    {
        if (allowTailOff)
            voice.release (ctx.params());
        else
        {
            voice.kill();
            clearCurrentNote();
        }
    }

    void pitchWheelMoved (int value) override { voice.setBend (2.0 * (value - 8192) / 8192.0); } // +-2 semitones
    void controllerMoved (int, int) override {}

    void renderNextBlock (juce::AudioBuffer<float>& output, int startSample, int numSamples) override
    {
        if (! voice.isActive())
            return;
        float* left  = output.getWritePointer (0) + startSample;
        float* right = output.getNumChannels() > 1 ? output.getWritePointer (1) + startSample : nullptr;
        voice.render (left, right, numSamples, ctx.params());
        if (! voice.isActive())
            clearCurrentNote();
    }
    using juce::SynthesiserVoice::renderNextBlock;

private:
    VoiceContext& ctx;
    Voice voice;
};

} // namespace sillage
