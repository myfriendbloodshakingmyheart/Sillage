#include "SpectrumView.h"
#include "SillageLookAndFeel.h"
#include <cmath>

namespace sillage::ui
{

void SpectrumView::setData (AnalysisResult::Ptr newAnalysis, uint64_t newSelection)
{
    if (newAnalysis != analysis)
    {
        analysis = newAnalysis;
        hovered = -1;
        if (analysis != nullptr && ! analysis->spectrumDb.empty())
        {
            fHigh = std::min (20000.0, analysis->sampleRate * 0.5);
            float maxDb = -200.0f;
            for (auto v : analysis->spectrumDb) maxDb = std::max (maxDb, v);
            dbTop = std::ceil ((maxDb + 6.0f) / 10.0f) * 10.0;
        }
    }
    selection = newSelection;
    repaint();
}

juce::Rectangle<float> SpectrumView::plotArea() const
{
    return getLocalBounds().toFloat().reduced (10.0f, 8.0f).withTrimmedBottom (14.0f);
}

float SpectrumView::xForFreq (double f) const
{
    const auto r = plotArea();
    const double t = std::log (std::max (f, fLow) / fLow) / std::log (fHigh / fLow);
    return r.getX() + (float) t * r.getWidth();
}

float SpectrumView::yForDb (double db) const
{
    const auto r = plotArea();
    const double t = juce::jlimit (0.0, 1.0, (dbTop - db) / dbRange);
    return r.getY() + (float) t * r.getHeight();
}

int SpectrumView::partialNear (float x) const
{
    if (analysis == nullptr) return -1;
    int best = -1;
    float bestDist = 9.0f;
    for (size_t i = 0; i < analysis->partials.size(); ++i)
    {
        const float d = std::abs (xForFreq (analysis->partials[i].freq) - x);
        if (d < bestDist) { bestDist = d; best = (int) i; }
    }
    return best;
}

void SpectrumView::setPartial (int index, bool on)
{
    if (index < 0 || index >= 64) return;
    const uint64_t bit = uint64_t (1) << index;
    const uint64_t updated = on ? (selection | bit) : (selection & ~bit);
    if (updated == selection) return;
    selection = updated;
    repaint();
    if (onSelectionChange) onSelectionChange (selection);
}

void SpectrumView::mouseDown (const juce::MouseEvent& e)
{
    const int i = partialNear ((float) e.x);
    lastDragX = (float) e.x;
    if (i < 0) return;
    paintValue = ! ((selection >> i) & 1u);
    setPartial (i, paintValue);
}

void SpectrumView::mouseDrag (const juce::MouseEvent& e)
{
    if (analysis == nullptr) return;
    const float a = std::min (lastDragX, (float) e.x), b = std::max (lastDragX, (float) e.x);
    for (size_t i = 0; i < analysis->partials.size(); ++i)
    {
        const float x = xForFreq (analysis->partials[i].freq);
        if (x >= a - 3.0f && x <= b + 3.0f)
            setPartial ((int) i, paintValue);
    }
    lastDragX = (float) e.x;
    hovered = partialNear ((float) e.x);
}

void SpectrumView::mouseMove (const juce::MouseEvent& e)
{
    const int i = partialNear ((float) e.x);
    if (i != hovered) { hovered = i; repaint(); }
    setMouseCursor (i >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
}

void SpectrumView::mouseExit (const juce::MouseEvent&)
{
    hovered = -1;
    repaint();
}

void SpectrumView::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.setColour (colours::panel);
    g.fillRoundedRectangle (bounds, 6.0f);

    const auto area = plotArea();
    const juce::Font small (juce::FontOptions (11.0f));
    g.setFont (small);

    // Frequency grid
    for (double f : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
    {
        if (f >= fHigh) break;
        const float x = xForFreq (f);
        g.setColour (colours::outline.withAlpha (0.6f));
        g.drawVerticalLine ((int) x, area.getY(), area.getBottom());
        g.setColour (colours::dim);
        const auto label = f >= 1000.0 ? juce::String (f / 1000.0, 0) + "k" : juce::String ((int) f);
        g.drawText (label, (int) x - 20, (int) area.getBottom() + 2, 40, 12, juce::Justification::centred);
    }

    if (analysis == nullptr || ! analysis->ok)
    {
        g.setColour (colours::dim);
        g.setFont (juce::Font (juce::FontOptions (14.0f)));
        g.drawText (juce::String::fromUTF8 ("Les partiels de la queue appara\xc3\xae" "tront ici"),
                    getLocalBounds(), juce::Justification::centred);
        return;
    }

    // Spectrum curve: maximum per pixel column
    auto curve = [&] (const std::vector<float>& data)
    {
        juce::Path p;
        bool started = false;
        const int left = (int) area.getX(), right = (int) area.getRight();
        for (int px = left; px <= right; ++px)
        {
            const double f0 = fLow * std::pow (fHigh / fLow, (px - area.getX()) / area.getWidth());
            const double f1 = fLow * std::pow (fHigh / fLow, (px + 1 - area.getX()) / area.getWidth());
            const int k0 = std::max (1, (int) (f0 / analysis->binHz));
            const int k1 = std::min ((int) data.size() - 1, std::max (k0, (int) (f1 / analysis->binHz)));
            if (k0 >= (int) data.size()) break;
            float v = -300.0f;
            for (int k = k0; k <= k1; ++k) v = std::max (v, data[(size_t) k]);
            const float y = yForDb (v);
            if (! started) { p.startNewSubPath ((float) px, y); started = true; }
            else p.lineTo ((float) px, y);
        }
        return p;
    };

    auto spectrum = curve (analysis->spectrumDb);
    juce::Path fill (spectrum);
    fill.lineTo (area.getRight(), area.getBottom());
    fill.lineTo (area.getX(), area.getBottom());
    fill.closeSubPath();
    g.setColour (colours::cool.withAlpha (0.12f));
    g.fillPath (fill);
    g.setColour (colours::cool.withAlpha (0.8f));
    g.strokePath (spectrum, juce::PathStrokeType (1.2f));

    g.setColour (colours::dim.withAlpha (0.5f));
    juce::Path floorLine;
    const float dashes[] = { 3.0f, 4.0f };
    juce::PathStrokeType (1.0f).createDashedStroke (floorLine, curve (analysis->floorDb), dashes, 2);
    g.fillPath (floorLine);

    // Partials
    for (size_t i = 0; i < analysis->partials.size(); ++i)
    {
        const auto& p = analysis->partials[i];
        const bool on = (selection >> i) & 1u;
        const float x = xForFreq (p.freq), y = yForDb (p.db);
        const auto colour = on ? colours::accent : colours::dim.withAlpha (0.55f);
        g.setColour (colour.withAlpha (on ? 0.45f : 0.3f));
        g.drawLine (x, y, x, area.getBottom(), (int) i == hovered ? 2.5f : 1.5f);
        g.setColour (colour);
        const float r = (int) i == hovered ? 5.5f : 4.0f;
        if (on) g.fillEllipse (x - r, y - r, 2 * r, 2 * r);
        else    g.drawEllipse (x - r, y - r, 2 * r, 2 * r, 1.5f);
    }

    // Info about the hovered partial
    if (hovered >= 0 && hovered < (int) analysis->partials.size())
    {
        const auto& p = analysis->partials[(size_t) hovered];
        const double midi = 69.0 + 12.0 * std::log2 (p.freq / 440.0);
        const int nearest = (int) std::round (midi);
        const int cents = (int) std::round ((midi - nearest) * 100.0);
        juce::String info;
        info << "#" << (hovered + 1) << "   " << juce::String (p.freq, 1) << " Hz   "
             << juce::MidiMessage::getMidiNoteName (nearest, true, true, 3)
             << (cents >= 0 ? " +" : " ") << cents << " ct   " << juce::String (p.db, 1) << " dB";
        g.setColour (colours::text);
        g.setFont (juce::Font (juce::FontOptions (12.5f)));
        g.drawText (info, area.reduced (6.0f).toNearestInt(), juce::Justification::topRight);
    }
}

} // namespace sillage::ui
