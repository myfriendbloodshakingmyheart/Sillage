#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "../dsp/SillageTypes.h"
#include <functional>

namespace sillage::ui
{

// Spectrum of the tail with one clickable marker per partial.
// Click toggles a partial; dragging paints the same state over the others.
class SpectrumView : public juce::Component
{
public:
    void setData (AnalysisResult::Ptr analysis, uint64_t selection);
    std::function<void (uint64_t)> onSelectionChange;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;

private:
    juce::Rectangle<float> plotArea() const;
    float xForFreq (double f) const;
    float yForDb (double db) const;
    int partialNear (float x) const;
    void setPartial (int index, bool on);

    AnalysisResult::Ptr analysis;
    uint64_t selection = 0;
    double fLow = 20.0, fHigh = 20000.0, dbTop = 0.0, dbRange = 90.0;
    int hovered = -1;
    bool paintValue = true;
    float lastDragX = 0.0f;
};

} // namespace sillage::ui
