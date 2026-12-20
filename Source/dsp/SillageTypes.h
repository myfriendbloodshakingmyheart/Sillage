#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <cstdint>
#include <vector>

namespace sillage
{

constexpr int maxPartials = 64;

inline uint64_t allPartialsMask (int count)
{
    if (count <= 0)  return 0;
    if (count >= 64) return ~uint64_t (0);
    return (uint64_t (1) << count) - 1;
}

struct Partial
{
    double freq = 0.0; // Hz
    double amp  = 0.0; // linear sine amplitude, averaged over the analysis span
    double db   = 0.0; // spectral peak level
};

// Mono audio loaded by the user, shared between threads.
struct SourceAudio : juce::ReferenceCountedObject
{
    using Ptr = juce::ReferenceCountedObjectPtr<SourceAudio>;

    juce::AudioBuffer<float> mono;
    double sampleRate = 44100.0;
    juce::String name, path;
};

struct AnalysisSettings
{
    int    maxPartials  = 32;
    double skipMs       = 150.0;
    double fMin         = 30.0;
    double fMax         = 10000.0;
    double prominenceDb = 12.0;
};

struct AnalysisResult : juce::ReferenceCountedObject
{
    using Ptr = juce::ReferenceCountedObjectPtr<AnalysisResult>;

    bool ok = false;
    juce::String message;

    double sampleRate  = 44100.0;
    int tailStart      = 0;   // first tail sample in the source (on a zero crossing)
    int analysisSpan   = 0;   // samples covered by the averaged FFT frames
    double fundamental = 0.0; // Hz, estimate used for the root note and odd/even selection

    std::vector<Partial> partials; // sorted from low to high

    // Averaged spectrum of the tail, for display.
    std::vector<float> spectrumDb, floorDb;
    double binHz = 1.0;
};

struct RenderSettings
{
    double bandwidthHz    = 20.0; // width of the band kept around each selected partial
    double residual       = 0.0;  // 0 = only the selected partials, 1 = untouched tail
    bool   loop           = true;
    bool   flatten        = false; // compensate the natural decay (drone)
    double maxTailSeconds = 30.0;
};

// What the voices play: the processed tail plus the data for the resynthesis.
struct RenderedTail : juce::ReferenceCountedObject
{
    using Ptr = juce::ReferenceCountedObjectPtr<RenderedTail>;

    double sampleRate = 44100.0;
    juce::AudioBuffer<float> audio; // mono

    bool looping  = false;
    int loopStart = 0, loopEnd = 0;

    // Level of the rendered tail relative to the level the partial amplitudes
    // were measured at, one value every envHop samples. Drives the resynthesis
    // so that both layers evolve together.
    std::vector<float> envelope;
    int envHop = 441;

    std::vector<Partial> selected;
};

} // namespace sillage
