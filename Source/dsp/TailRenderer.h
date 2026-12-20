#pragma once

#include "SillageTypes.h"

namespace sillage
{

// Builds what the voices will play: the tail of the source, filtered so that
// only the selected partials remain, faded in on a zero crossing, optionally
// flattened (drone) and given a seamless crossfaded loop.
RenderedTail::Ptr renderTail (const SourceAudio& source,
                              const AnalysisResult& analysis,
                              uint64_t selectionMask,
                              const RenderSettings& settings);

// STFT filter (Hann analysis and synthesis windows, 75 % overlap).
// mask holds one gain per bin, from 0 to fftSize / 2. Exposed for the tests.
void applySpectralMask (std::vector<float>& signal, const std::vector<float>& mask, int fftOrder);

} // namespace sillage
