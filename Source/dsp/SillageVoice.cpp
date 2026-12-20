#include "SillageVoice.h"
#include <cmath>

namespace sillage
{

namespace
{
    constexpr int tableSize = 4096;

    const float* sineTable()
    {
        static const auto table = []
        {
            std::array<float, tableSize + 1> t {};
            for (int i = 0; i <= tableSize; ++i)
                t[(size_t) i] = (float) std::sin (juce::MathConstants<double>::twoPi * i / tableSize);
            return t;
        }();
        return table.data();
    }

    inline float sineLookup (double phase) // phase in [0, 1)
    {
        const double idx = phase * tableSize;
        const int i = (int) idx;
        const float t = (float) (idx - i);
        const float* s = sineTable();
        return s[i] + t * (s[i + 1] - s[i]);
    }

    inline float hermite (float xm1, float x0, float x1, float x2, float t)
    {
        const float c = (x1 - xm1) * 0.5f;
        const float v = x0 - x1;
        const float w = c + v;
        const float a = w + v + (x2 - x0) * 0.5f;
        const float b = w + a;
        return (((a * t) - b) * t + c) * t + x0;
    }

    inline float load (std::atomic<float>* p, float fallback)
    {
        return p != nullptr ? p->load (std::memory_order_relaxed) : fallback;
    }
}

SillageVoice::SillageVoice (VoiceContext& context) : ctx (context)
{
    sineTable(); // build the table outside the audio thread
}

bool SillageVoice::canPlaySound (juce::SynthesiserSound* s)
{
    return dynamic_cast<SillageSound*> (s) != nullptr;
}

void SillageVoice::startNote (int midiNote, float velocity, juce::SynthesiserSound*, int pitchWheel)
{
    tail = ctx.getCurrentTail();
    if (tail == nullptr || tail->audio.getNumSamples() < 4)
    {
        tail = nullptr;
        clearCurrentNote();
        return;
    }

    const double sr = getSampleRate();
    pitchRatio = std::pow (2.0, (midiNote - ctx.getRootNote()) / 12.0);
    pitchWheelMoved (pitchWheel);
    position = 0.0;
    velocityGain = 0.25f + 0.75f * velocity * velocity;

    mixSmooth.reset (sr, 0.05);
    mixSmooth.setCurrentAndTargetValue (load (ctx.mix, 0.0f));
    gainSmooth.reset (sr, 0.05);
    gainSmooth.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (load (ctx.gainDb, 0.0f)));

    // Resynthesis oscillators.
    const float contrast = load (ctx.contrast, 1.0f);
    const float width    = load (ctx.width, 0.6f);
    double maxAmp = 0.0;
    for (const auto& p : tail->selected) maxAmp = std::max (maxAmp, p.amp);

    numOscs = 0;
    for (size_t i = 0; i < tail->selected.size() && numOscs < maxPartials; ++i)
    {
        const auto& p = tail->selected[i];
        auto& o = oscs[(size_t) numOscs];
        o.baseInc = p.freq / sr;
        o.phase   = std::fmod (i * 0.6180339887, 1.0); // spread phases: no peak at the start
        o.amp     = maxAmp > 0.0 ? (float) (maxAmp * std::pow (p.amp / maxAmp, (double) contrast)) : 0.0f;
        const double pan = 0.5 + 0.5 * width * std::sin ((double) i * 2.39996); // golden angle
        o.gainL = (float) (std::cos (pan * juce::MathConstants<double>::halfPi) * juce::MathConstants<double>::sqrt2);
        o.gainR = (float) (std::sin (pan * juce::MathConstants<double>::halfPi) * juce::MathConstants<double>::sqrt2);
        ++numOscs;
    }
    updateRates();

    adsr.setSampleRate (sr);
    adsr.setParameters ({ std::max (0.005f, load (ctx.attack, 0.05f)), 0.0f, 1.0f,
                          std::max (0.01f, load (ctx.release, 1.5f)) });
    adsr.reset();
    adsr.noteOn();
}

void SillageVoice::stopNote (float, bool allowTailOff)
{
    if (allowTailOff)
    {
        adsr.setParameters ({ std::max (0.005f, load (ctx.attack, 0.05f)), 0.0f, 1.0f,
                              std::max (0.01f, load (ctx.release, 1.5f)) });
        adsr.noteOff();
    }
    else
    {
        adsr.reset();
        tail = nullptr;
        clearCurrentNote();
    }
}

void SillageVoice::pitchWheelMoved (int value)
{
    const double semitones = 2.0 * (value - 8192) / 8192.0; // +-2 semitones
    bendRatio = std::pow (2.0, semitones / 12.0);
    updateRates();
}

void SillageVoice::updateRates()
{
    const double ratio = pitchRatio * bendRatio;
    if (tail != nullptr)
        rate = ratio * tail->sampleRate / getSampleRate();

    for (int i = 0; i < numOscs; ++i)
    {
        auto& o = oscs[(size_t) i];
        o.inc = o.baseInc * ratio;
    }
}

float SillageVoice::readSample (double pos) const
{
    const float* data = tail->audio.getReadPointer (0);
    const int n = tail->audio.getNumSamples();
    const int i0 = (int) pos;
    const float t = (float) (pos - i0);

    auto at = [&] (int i)
    {
        if (tail->looping && i >= tail->loopEnd)
            i -= tail->loopEnd - tail->loopStart;
        return (i >= 0 && i < n) ? data[i] : 0.0f;
    };
    return hermite (at (i0 - 1), at (i0), at (i0 + 1), at (i0 + 2), t);
}

void SillageVoice::renderNextBlock (juce::AudioBuffer<float>& output, int startSample, int numSamples)
{
    if (! isVoiceActive() || tail == nullptr)
        return;

    mixSmooth.setTargetValue (juce::jlimit (0.0f, 1.0f, load (ctx.mix, 0.0f)));
    gainSmooth.setTargetValue (juce::Decibels::decibelsToGain (load (ctx.gainDb, 0.0f)));

    const int n = tail->audio.getNumSamples();
    const double nyquistInc = 0.45; // skip partials transposed above 0.45 * sample rate
    float* left  = output.getWritePointer (0);
    float* right = output.getNumChannels() > 1 ? output.getWritePointer (1) : nullptr;

    for (int s = 0; s < numSamples; ++s)
    {
        if (! tail->looping && position >= n - 1)
        {
            adsr.reset();
            tail = nullptr;
            clearCurrentNote();
            return;
        }

        const float env  = adsr.getNextSample();
        const float mix  = mixSmooth.getNextValue();
        const float gain = gainSmooth.getNextValue() * velocityGain * env;

        float dry = 0.0f, resL = 0.0f, resR = 0.0f;
        if (mix < 0.999f)
            dry = readSample (position);

        if (mix > 0.001f && numOscs > 0)
        {
            const float level = tail->envelope.empty() ? 1.0f
                              : tail->envelope[std::min (tail->envelope.size() - 1, (size_t) (position / tail->envHop))];
            for (int i = 0; i < numOscs; ++i)
            {
                auto& o = oscs[(size_t) i];
                if (o.inc < nyquistInc)
                {
                    const float v = sineLookup (o.phase) * o.amp;
                    resL += v * o.gainL;
                    resR += v * o.gainR;
                }
                o.phase += o.inc;
                o.phase -= std::floor (o.phase);
            }
            resL *= level;
            resR *= level;
        }

        // Equal-power mix: the two layers are not phase-locked.
        const float dryGain = std::cos (mix * juce::MathConstants<float>::halfPi);
        const float resGain = std::sin (mix * juce::MathConstants<float>::halfPi);
        const float l = (dry * dryGain + resL * resGain) * gain;
        const float r = (dry * dryGain + resR * resGain) * gain;
        left[startSample + s] += right != nullptr ? l : 0.5f * (l + r);
        if (right != nullptr) right[startSample + s] += r;

        position += rate;
        if (tail->looping && position >= tail->loopEnd)
            position -= tail->loopEnd - tail->loopStart;

        if (! adsr.isActive())
        {
            tail = nullptr;
            clearCurrentNote();
            return;
        }
    }
}

} // namespace sillage
