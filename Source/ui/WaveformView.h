#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "../core/SillageCore.h"

namespace sillage::ui
{

// Whole source with the attack dimmed, the tail highlighted and the loop marked.
class WaveformView : public juce::Component
{
public:
    void setData (SourcePtr source, AnalysisPtr analysis, TailPtr tail);
    void paint (juce::Graphics&) override;
    void resized() override { peaks.clear(); }

private:
    void computePeaks();

    SourcePtr source;
    AnalysisPtr analysis;
    TailPtr tail;
    std::vector<std::pair<float, float>> peaks;
};

} // namespace sillage::ui
