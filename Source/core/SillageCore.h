#pragma once

// Sillage DSP core: plain C++17, no framework.
// Shared by the JUCE plugin and the Max external sillage~.

#include <cstdint>
#include <memory>
#include <string>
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

// Mono audio to analyse.
struct SourceAudio
{
    std::vector<float> mono;
    double sampleRate = 44100.0;
    std::string name, path;
};
using SourcePtr = std::shared_ptr<const SourceAudio>;

struct AnalysisSettings
{
    int    maxPartials  = 32;
    double skipMs       = 150.0;
    double fMin         = 30.0;
    double fMax         = 10000.0;
    double prominenceDb = 12.0;
};

struct AnalysisResult
{
    bool ok = false;
    std::string message;

    double sampleRate  = 44100.0;
    int tailStart      = 0;   // first tail sample in the source (on a zero crossing)
    int analysisSpan   = 0;   // samples covered by the averaged FFT frames
    double fundamental = 0.0; // Hz, estimate used for the root note and odd/even selection

    std::vector<Partial> partials; // sorted from low to high

    // Averaged spectrum of the tail, for display.
    std::vector<float> spectrumDb, floorDb;
    double binHz = 1.0;
};
using AnalysisPtr = std::shared_ptr<const AnalysisResult>;

struct RenderSettings
{
    double bandwidthHz    = 20.0; // width of the band kept around each selected partial
    double residual       = 0.0;  // 0 = only the selected partials, 1 = untouched tail
    bool   loop           = true;
    bool   flatten        = false; // compensate the natural decay (drone)
    double maxTailSeconds = 30.0;
};

// What the voices play: the processed tail plus the data for the resynthesis.
struct RenderedTail
{
    double sampleRate = 44100.0;
    std::vector<float> audio; // mono

    bool looping  = false;
    int loopStart = 0, loopEnd = 0;

    // Level of the rendered tail relative to the level the partial amplitudes
    // were measured at, one value every envHop samples. Drives the resynthesis
    // so that both layers evolve together.
    std::vector<float> envelope;
    int envHop = 441;

    std::vector<Partial> selected;
};
using TailPtr = std::shared_ptr<const RenderedTail>;

// Finds the end of the attack, averages the spectrum of the tail
// and keeps the partials that emerge from the noise floor.
AnalysisPtr analyseTail (const SourceAudio& source, const AnalysisSettings& settings);

// Builds what the voices play: the tail filtered so that only the selected
// partials remain, faded in on a zero crossing, optionally flattened (drone)
// and given a seamless crossfaded loop.
TailPtr renderTail (const SourceAudio& source, const AnalysisResult& analysis,
                    uint64_t selectionMask, const RenderSettings& settings);

// STFT filter (Hann analysis and synthesis windows, 75 % overlap).
// mask holds one gain per bin, from 0 to fftSize / 2.
void applySpectralMask (std::vector<float>& signal, const std::vector<float>& mask, int fftOrder);

// MIDI note (fractional) of a frequency, A4 = 440 Hz = 69.
double frequencyToMidi (double hz);

// Harmonic number of each partial (1 = fundamental). Numbered step by step from
// the gap between neighbours, so that stretched (inharmonic) partials of real
// strings and bells keep the right number high up the spectrum.
std::vector<int> harmonicNumbers (const AnalysisResult& analysis);

// Selection presets: "all", "none", "invert", "low", "mid", "high", "even", "odd".
// Returns the current selection for an unknown name.
uint64_t selectionPreset (const AnalysisResult& analysis, uint64_t current, const std::string& name);

} // namespace sillage
