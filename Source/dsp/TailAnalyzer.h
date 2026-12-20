#pragma once

#include "SillageTypes.h"

namespace sillage
{

// C++ port of st_partials.js:
// finds the end of the attack, averages the spectrum of the tail
// and keeps the partials that emerge from the noise floor.
AnalysisResult::Ptr analyseTail (const SourceAudio& source, const AnalysisSettings& settings);

} // namespace sillage
