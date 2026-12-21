#include "Voice.h"
#include <algorithm>
#include <cmath>

namespace sillage
{

namespace
{
    constexpr double twoPi  = 6.283185307179586476925286766559;
    constexpr double halfPi = 1.5707963267948966192313216916398;
    constexpr int tableSize = 4096;

    const float* sineTable()
    {
        static const auto table = []
        {
            std::array<float, tableSize + 1> t {};
            for (int i = 0; i <= tableSize; ++i)
                t[(size_t) i] = (float) std::sin (twoPi * i / tableSize);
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

    inline float dbToGain (float db) { return std::pow (10.0f, db / 20.0f); }
}

Voice::Voice()
{
    sineTable(); // build the table outside the audio thread
}

void Voice::prepare (double newSampleRate)
{
    sampleRate = newSampleRate > 0.0 ? newSampleRate : 44100.0;
    smoothing = (float) (1.0 - std::exp (-1.0 / (0.02 * sampleRate))); // ~20 ms
    kill();
}

void Voice::start (TailPtr newTail, int midiNote, double rootNote, float velocity, const VoiceParams& p)
{
    tail = std::move (newTail);
    if (tail == nullptr || tail->audio.size() < 4)
    {
        kill();
        return;
    }

    note = midiNote;
    pitchRatio = std::pow (2.0, (midiNote - rootNote) / 12.0);
    position = 0.0;
    velocityGain = 0.25f + 0.75f * velocity * velocity;
    mixCurrent = std::clamp (p.mix, 0.0f, 1.0f);
    gainCurrent = dbToGain (p.gainDb);

    // Resynthesis oscillators
    double maxAmp = 0.0;
    for (const auto& partial : tail->selected) maxAmp = std::max (maxAmp, partial.amp);

    numOscs = 0;
    for (size_t i = 0; i < tail->selected.size() && numOscs < maxPartials; ++i)
    {
        const auto& partial = tail->selected[i];
        auto& o = oscs[(size_t) numOscs];
        o.baseInc = partial.freq / sampleRate;
        o.phase   = std::fmod ((double) i * 0.6180339887, 1.0); // spread phases: no peak at the start
        o.amp     = maxAmp > 0.0 ? (float) (maxAmp * std::pow (partial.amp / maxAmp, (double) p.contrast)) : 0.0f;
        const double pan = 0.5 + 0.5 * p.width * std::sin ((double) i * 2.39996); // golden angle
        o.gainL = (float) (std::cos (pan * halfPi) * std::sqrt (2.0));
        o.gainR = (float) (std::sin (pan * halfPi) * std::sqrt (2.0));
        ++numOscs;
    }
    updateRates();

    envelope = 0.0f;
    attackStep = 1.0f / (float) (std::max (0.005f, p.attack) * sampleRate);
    stage = Stage::attack;
}

void Voice::release (const VoiceParams& p)
{
    if (stage == Stage::idle || stage == Stage::release)
        return;
    releaseStep = std::max (1e-7f, envelope / (float) (std::max (0.01f, p.release) * sampleRate));
    stage = Stage::release;
}

void Voice::kill()
{
    stage = Stage::idle;
    envelope = 0.0f;
    note = -1;
    tail = nullptr;
}

void Voice::setBend (double semitones)
{
    bendRatio = std::pow (2.0, semitones / 12.0);
    updateRates();
}

void Voice::updateRates()
{
    const double ratio = pitchRatio * bendRatio;
    if (tail != nullptr)
        rate = ratio * tail->sampleRate / sampleRate;
    for (int i = 0; i < numOscs; ++i)
        oscs[(size_t) i].inc = oscs[(size_t) i].baseInc * ratio;
}

float Voice::readSample (double pos) const
{
    const float* data = tail->audio.data();
    const int n = (int) tail->audio.size();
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

void Voice::render (float* left, float* right, int numSamples, const VoiceParams& p)
{
    if (stage == Stage::idle || tail == nullptr)
        return;

    const int n = (int) tail->audio.size();
    const float mixTarget  = std::clamp (p.mix, 0.0f, 1.0f);
    const float gainTarget = dbToGain (p.gainDb);
    constexpr double nyquistInc = 0.45; // skip partials transposed above 0.45 * sample rate

    for (int s = 0; s < numSamples; ++s)
    {
        if (! tail->looping && position >= n - 1)
        {
            kill();
            return;
        }

        // Envelope
        switch (stage)
        {
            case Stage::attack:
                envelope += attackStep;
                if (envelope >= 1.0f) { envelope = 1.0f; stage = Stage::sustain; }
                break;
            case Stage::release:
                envelope -= releaseStep;
                if (envelope <= 0.0f) { kill(); return; }
                break;
            case Stage::sustain:
            case Stage::idle:
                break;
        }

        mixCurrent  += (mixTarget - mixCurrent) * smoothing;
        gainCurrent += (gainTarget - gainCurrent) * smoothing;
        const float gain = gainCurrent * velocityGain * envelope;

        float dry = 0.0f, resL = 0.0f, resR = 0.0f;
        if (mixCurrent < 0.999f)
            dry = readSample (position);

        if (mixCurrent > 0.001f && numOscs > 0)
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
        const float dryGain = (float) std::cos (mixCurrent * halfPi);
        const float resGain = (float) std::sin (mixCurrent * halfPi);
        const float l = (dry * dryGain + resL * resGain) * gain;
        const float r = (dry * dryGain + resR * resGain) * gain;
        if (right != nullptr) { left[s] += l; right[s] += r; }
        else                  { left[s] += 0.5f * (l + r); }

        position += rate;
        if (tail->looping && position >= tail->loopEnd)
            position -= tail->loopEnd - tail->loopStart;
    }
}

} // namespace sillage
