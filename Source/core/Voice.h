#pragma once

#include "SillageCore.h"
#include <array>

namespace sillage
{

struct VoiceParams
{
    float mix      = 0.0f;  // 0 = filtered sample, 1 = resynthesis
    float contrast = 1.0f;  // resynthesis: 0 = equal amplitudes, 1 = natural
    float width    = 0.6f;  // resynthesis stereo spread
    float attack   = 0.05f; // seconds
    float release  = 1.5f;  // seconds
    float gainDb   = 0.0f;
};

// One note: interpolated playback of the rendered tail plus additive
// resynthesis of the selected partials, with an attack/release envelope.
// Real-time safe: no allocation, no lock.
class Voice
{
public:
    Voice();

    void prepare (double sampleRate);
    void start (TailPtr tail, int midiNote, double rootNote, float velocity, const VoiceParams& params);
    void release (const VoiceParams& params);
    void kill();
    void setBend (double semitones);

    bool isActive() const    { return stage != Stage::idle; }
    bool isReleasing() const { return stage == Stage::release; }
    int getNote() const      { return note; }

    // Adds into the buffers. right may be null: then both channels are summed into left.
    void render (float* left, float* right, int numSamples, const VoiceParams& params);

    uint64_t startOrder = 0; // for voice stealing

private:
    float readSample (double pos) const;
    void updateRates();

    enum class Stage { idle, attack, sustain, release };

    TailPtr tail;
    double sampleRate = 44100.0;
    Stage stage = Stage::idle;
    float envelope = 0.0f, attackStep = 1.0f, releaseStep = 1.0f;
    int note = -1;

    double position = 0.0, pitchRatio = 1.0, bendRatio = 1.0, rate = 1.0;
    float velocityGain = 1.0f;
    float mixCurrent = 0.0f, gainCurrent = 1.0f, smoothing = 0.001f;

    struct Osc { double phase = 0.0, baseInc = 0.0, inc = 0.0; float amp = 0.0f, gainL = 0.0f, gainR = 0.0f; };
    std::array<Osc, maxPartials> oscs;
    int numOscs = 0;
};

} // namespace sillage
