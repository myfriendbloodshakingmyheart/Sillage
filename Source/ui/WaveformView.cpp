#include "WaveformView.h"
#include "SillageLookAndFeel.h"

namespace sillage::ui
{

void WaveformView::setData (SourceAudio::Ptr newSource, AnalysisResult::Ptr newAnalysis, RenderedTail::Ptr newTail)
{
    if (newSource != source)
        peaks.clear();
    source = newSource;
    analysis = newAnalysis;
    tail = newTail;
    repaint();
}

void WaveformView::computePeaks()
{
    peaks.clear();
    const int w = getWidth();
    if (source == nullptr || w <= 0) return;

    const int n = source->mono.getNumSamples();
    const float* x = source->mono.getReadPointer (0);
    peaks.resize ((size_t) w);
    for (int px = 0; px < w; ++px)
    {
        const int from = (int) ((juce::int64) px * n / w), to = std::max (from + 1, (int) ((juce::int64) (px + 1) * n / w));
        float lo = 0.0f, hi = 0.0f;
        for (int i = from; i < std::min (to, n); ++i) { lo = std::min (lo, x[i]); hi = std::max (hi, x[i]); }
        peaks[(size_t) px] = { lo, hi };
    }
    float maxAbs = 1e-6f;
    for (auto& p : peaks) maxAbs = std::max ({ maxAbs, -p.first, p.second });
    for (auto& p : peaks) { p.first /= maxAbs; p.second /= maxAbs; }
}

void WaveformView::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.setColour (colours::panel.withAlpha (0.85f));
    g.fillRoundedRectangle (bounds, 8.0f);
    g.setColour (colours::cyan.withAlpha (0.35f));
    g.drawRoundedRectangle (bounds.reduced (0.5f), 8.0f, 1.0f);

    if (source == nullptr)
    {
        g.setColour (colours::cyan);
        g.setFont (juce::Font (juce::FontOptions (15.0f, juce::Font::bold)));
        g.drawText ("DROP AN AUDIO FILE HERE", getLocalBounds(), juce::Justification::centred);
        return;
    }

    if (peaks.size() != (size_t) getWidth())
        computePeaks();

    const int n = source->mono.getNumSamples();
    const float mid = bounds.getCentreY(), halfH = bounds.getHeight() * 0.42f;
    const int tailPx = analysis != nullptr ? (int) ((juce::int64) analysis->tailStart * getWidth() / std::max (1, n)) : 0;

    const float width = (float) std::max (1, (int) peaks.size());
    for (int px = 0; px < (int) peaks.size(); ++px)
    {
        const auto [lo, hi] = peaks[(size_t) px];
        // Cyan to magenta along the sound, the attack greyed out
        const auto colour = colours::cyan.interpolatedWith (colours::magenta, (float) px / width);
        g.setColour (px < tailPx ? colours::dim.withAlpha (0.3f) : colour);
        g.drawVerticalLine (px, mid - hi * halfH, mid - lo * halfH + 1.0f);
    }

    if (analysis != nullptr && analysis->ok)
    {
        juce::Path marker;
        marker.startNewSubPath ((float) tailPx, bounds.getY() + 4.0f);
        marker.lineTo ((float) tailPx, bounds.getBottom() - 4.0f);
        colours::strokeGlow (g, marker, colours::yellow, 1.5f);
        g.setColour (colours::yellow);
        g.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
        g.drawText ("TAIL", tailPx + 5, 4, 60, 14, juce::Justification::left);

        // Loop region, in source coordinates. Only meaningful at the source rate.
        if (tail != nullptr && tail->looping)
        {
            auto toPx = [&] (int tailSample)
            {
                return (float) ((juce::int64) (analysis->tailStart + tailSample) * getWidth() / std::max (1, n));
            };
            const float a = toPx (tail->loopStart), b = toPx (tail->loopEnd);
            const juce::Rectangle<float> loopArea (a, bounds.getY() + 1.0f, b - a, bounds.getHeight() - 2.0f);
            g.setGradientFill (juce::ColourGradient (colours::magenta.withAlpha (0.28f), loopArea.getTopLeft(),
                                                     colours::magenta.withAlpha (0.05f), loopArea.getBottomLeft(), false));
            g.fillRect (loopArea);
            g.setColour (colours::magenta);
            g.drawText ("LOOP", (int) a + 5, getHeight() - 18, 60, 14, juce::Justification::left);
        }
    }
}

} // namespace sillage::ui
