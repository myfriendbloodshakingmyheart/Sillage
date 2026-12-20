#include "TailRenderer.h"
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <cmath>

namespace sillage
{

namespace
{
    constexpr double pi = juce::MathConstants<double>::pi;

    constexpr int    filterFftOrder = 13;    // 8192 points, ~5.4 Hz per bin at 44.1 kHz
    constexpr double fadeInMs       = 10.0;
    constexpr double fadeOutMs      = 30.0;
    constexpr double maxBoostDb     = 30.0;  // limit of the decay compensation
    constexpr double cutBelowDb     = -50.0; // flatten: drop what is buried in the noise

    // RMS envelope, one value per hop, window centred on each hop.
    std::vector<float> rmsEnvelope (const std::vector<float>& x, int hop, int window)
    {
        const int n = (int) x.size();
        std::vector<float> env ((size_t) (n / hop + 1));
        for (size_t h = 0; h < env.size(); ++h)
        {
            const int centre = (int) h * hop;
            const int from = std::max (0, centre - window / 2), to = std::min (n, centre + window / 2);
            double e = 0.0;
            for (int i = from; i < to; ++i) e += (double) x[(size_t) i] * x[(size_t) i];
            env[h] = to > from ? (float) std::sqrt (e / (to - from)) : 0.0f;
        }
        return env;
    }

    float envelopeAt (const std::vector<float>& env, int hop, double pos)
    {
        const double idx = pos / hop;
        const auto i0 = (size_t) std::max (0.0, std::floor (idx));
        if (i0 + 1 >= env.size()) return env.empty() ? 1.0f : env.back();
        const auto t = (float) (idx - (double) i0);
        return env[i0] * (1.0f - t) + env[i0 + 1] * t;
    }

    float referenceLevel (const std::vector<float>& env, int hop, int from, int to)
    {
        double sum = 0.0;
        int count = 0;
        for (int h = from / hop; h <= to / hop && h < (int) env.size(); ++h) { sum += env[(size_t) h]; ++count; }
        return count > 0 ? (float) (sum / count) : 0.0f;
    }
}

void applySpectralMask (std::vector<float>& signal, const std::vector<float>& mask, int fftOrder)
{
    const int N = 1 << fftOrder, hop = N / 4, len = (int) signal.size();
    if (len == 0) return;

    std::vector<float> window ((size_t) N);
    for (int i = 0; i < N; ++i)
        window[(size_t) i] = (float) (0.5 - 0.5 * std::cos (2.0 * pi * i / N));

    // Zero padding on both sides so every sample is covered by 4 frames.
    std::vector<float> padded ((size_t) (len + 2 * N), 0.0f);
    std::copy (signal.begin(), signal.end(), padded.begin() + N);
    std::vector<float> out (padded.size(), 0.0f);

    juce::dsp::FFT fft (fftOrder);
    std::vector<float> work ((size_t) (2 * N));

    for (int start = 0; start + N <= (int) padded.size(); start += hop)
    {
        std::fill (work.begin(), work.end(), 0.0f);
        for (int i = 0; i < N; ++i)
            work[(size_t) i] = padded[(size_t) (start + i)] * window[(size_t) i];

        fft.performRealOnlyForwardTransform (work.data());

        for (int k = 0; k <= N / 2; ++k)
        {
            const float g = mask[(size_t) k];
            work[(size_t) (2 * k)] *= g;
            work[(size_t) (2 * k + 1)] *= g;
            if (k > 0 && k < N / 2)
            {
                work[(size_t) (2 * (N - k))] *= g;
                work[(size_t) (2 * (N - k) + 1)] *= g;
            }
        }

        fft.performRealOnlyInverseTransform (work.data());

        for (int i = 0; i < N; ++i)
            out[(size_t) (start + i)] += work[(size_t) i] * window[(size_t) i];
    }

    // Sum of squared Hann windows at 75 % overlap = 1.5.
    const float norm = 1.0f / 1.5f;
    for (int i = 0; i < len; ++i)
        signal[(size_t) i] = out[(size_t) (i + N)] * norm;
}

RenderedTail::Ptr renderTail (const SourceAudio& source, const AnalysisResult& analysis,
                              uint64_t selectionMask, const RenderSettings& rs)
{
    RenderedTail::Ptr tail = new RenderedTail();
    const double sr = source.sampleRate;
    tail->sampleRate = sr;
    tail->envHop = std::max (1, (int) std::round (sr * 0.01));

    const int total = source.mono.getNumSamples();
    const int start = juce::jlimit (0, total, analysis.tailStart);
    const int len   = std::min (total - start, (int) (rs.maxTailSeconds * sr));
    if (! analysis.ok || len < 64)
        return tail;

    for (size_t i = 0; i < analysis.partials.size() && i < 64; ++i)
        if ((selectionMask >> i) & 1u)
            tail->selected.push_back (analysis.partials[i]);

    std::vector<float> x (source.mono.getReadPointer (0) + start,
                          source.mono.getReadPointer (0) + start + len);

    // 1. Spectral filtering: a Gaussian band around each selected partial,
    //    over a floor equal to the residual level.
    if (rs.residual < 0.999)
    {
        const int N = 1 << filterFftOrder;
        std::vector<float> mask ((size_t) N / 2 + 1);
        const double sigma = std::max (1.0, rs.bandwidthHz) / 2.355; // bandwidth = FWHM
        for (int k = 0; k <= N / 2; ++k)
        {
            const double f = k * sr / N;
            double g = rs.residual;
            for (const auto& p : tail->selected)
            {
                const double d = (f - p.freq) / sigma;
                if (std::abs (d) < 6.0)
                    g = std::max (g, std::exp (-0.5 * d * d));
            }
            mask[(size_t) k] = (float) g;
        }
        applySpectralMask (x, mask, filterFftOrder);
    }

    const int hop = tail->envHop;
    const int fadeIn = std::min ((int) (sr * fadeInMs / 1000.0), (int) x.size() / 4);

    // 2. Decay compensation (drone): divide by the smoothed envelope.
    if (rs.flatten)
    {
        auto env = rmsEnvelope (x, hop, hop * 5);
        const float ref = referenceLevel (env, hop, fadeIn, fadeIn + (int) (0.2 * sr));
        if (ref > 0.0f)
        {
            // Stop where the tail sinks into the noise.
            const float cut = ref * (float) std::pow (10.0, cutBelowDb / 20.0);
            int lastGood = (int) env.size() - 1;
            while (lastGood > 0 && env[(size_t) lastGood] < cut) --lastGood;
            x.resize ((size_t) std::min ((int) x.size(), (lastGood + 1) * hop));

            const float maxGain = (float) std::pow (10.0, maxBoostDb / 20.0);
            for (size_t i = 0; i < x.size(); ++i)
            {
                const float e = envelopeAt (env, hop, (double) i);
                x[i] *= e > 0.0f ? std::min (maxGain, ref / e) : 1.0f;
            }
        }
    }

    const int n = (int) x.size();

    // 3. Fade-in on the zero crossing found by the analysis: no click at note-on.
    for (int i = 0; i < fadeIn; ++i)
        x[(size_t) i] *= (float) (0.5 - 0.5 * std::cos (pi * i / fadeIn));

    // 4. Loop with a baked crossfade, or fade-out at the end.
    const int xfade = std::min ((int) (0.5 * sr), n / 6);
    int loopStart = 0, loopEnd = n;
    if (rs.flatten)
    {
        loopStart = std::max (fadeIn + xfade, (int) (0.1 * n));
    }
    else
    {
        // Natural decay until the loop, then a steady loop of at most 6 s taken
        // early enough in the tail to stay well above the noise.
        loopStart = std::max (fadeIn + xfade, std::min ((int) (0.35 * n), (int) (1.5 * sr)));
        loopEnd   = std::min (n, loopStart + (int) (6.0 * sr));
    }

    if (rs.loop && xfade > (int) (0.01 * sr) && loopEnd - loopStart > 2 * xfade)
    {
        // Without "Tenue", the loop region still decays: its end would be quieter
        // than its start and the level would jump up at every turn. Remove the
        // decay inside the loop (linear fit of the level in dB), so both ends match.
        if (! rs.flatten)
        {
            const int from = loopStart - xfade;
            const auto env = rmsEnvelope (x, hop, hop * 5);
            double sx = 0.0, sy = 0.0, sxx = 0.0, sxy = 0.0;
            int count = 0;
            for (int h = from / hop; h * hop < loopEnd && h < (int) env.size(); ++h)
            {
                if (env[(size_t) h] <= 0.0f) continue;
                const double t = (h * hop - from) / sr;
                const double y = 20.0 * std::log10 ((double) env[(size_t) h]);
                sx += t; sy += y; sxx += t * t; sxy += t * y;
                ++count;
            }
            const double den = count * sxx - sx * sx;
            if (count > 2 && den > 1e-12)
            {
                const double slope = std::min (0.0, (count * sxy - sx * sy) / den); // dB per second
                for (int i = from; i < loopEnd; ++i)
                {
                    const double boost = std::min (maxBoostDb, -slope * (i - from) / sr);
                    x[(size_t) i] *= (float) std::pow (10.0, boost / 20.0);
                }
            }
        }

        // Correlation of the two crossfaded segments decides the fade law:
        // equal gain for correlated material, equal power for uncorrelated.
        double ab = 0.0, aa = 0.0, bb = 0.0;
        for (int i = 0; i < xfade; ++i)
        {
            const double a = x[(size_t) (loopEnd - xfade + i)], b = x[(size_t) (loopStart - xfade + i)];
            ab += a * b; aa += a * a; bb += b * b;
        }
        const double r = (aa > 0.0 && bb > 0.0) ? juce::jlimit (0.0, 1.0, ab / std::sqrt (aa * bb)) : 0.0;

        // Playback jumps from loopEnd back to loopStart, so the last xfade samples
        // before loopEnd fade into the xfade samples that precede loopStart.
        for (int i = 0; i < xfade; ++i)
        {
            const double t = (i + 0.5) / xfade;
            const double gIn  = (1.0 - r) * std::sin (t * pi * 0.5) + r * t;
            const double gOut = (1.0 - r) * std::cos (t * pi * 0.5) + r * (1.0 - t);
            auto& a = x[(size_t) (loopEnd - xfade + i)];
            a = (float) (a * gOut + x[(size_t) (loopStart - xfade + i)] * gIn);
        }
        x.resize ((size_t) loopEnd); // nothing after the loop is ever played
        tail->looping   = true;
        tail->loopStart = loopStart;
        tail->loopEnd   = loopEnd;
    }
    else
    {
        const int fadeOut = std::min ((int) (sr * fadeOutMs / 1000.0), n / 4);
        for (int i = 0; i < fadeOut; ++i)
            x[(size_t) (n - 1 - i)] *= (float) (0.5 - 0.5 * std::cos (pi * i / fadeOut));
    }

    // 5. Envelope for the resynthesis, normalised to the level over the span
    //    where the partial amplitudes were measured.
    {
        auto env = rmsEnvelope (x, hop, hop * 2);
        std::vector<float> original (source.mono.getReadPointer (0) + start,
                                     source.mono.getReadPointer (0) + start + len);
        const auto origEnv = rmsEnvelope (original, hop, hop * 2);
        const float measured = referenceLevel (origEnv, hop, 0, std::min (len, analysis.analysisSpan));

        // Measured level of the selected partials alone, so the ratio stays right
        // after filtering: sum of the sine powers.
        double partialPower = 0.0, allPower = 0.0;
        for (const auto& p : tail->selected)  partialPower += 0.5 * p.amp * p.amp;
        for (const auto& p : analysis.partials) allPower   += 0.5 * p.amp * p.amp;
        const double share = (allPower > 0.0 && partialPower > 0.0) ? std::sqrt (partialPower / allPower) : 1.0;

        const float ref = measured * (float) (rs.residual < 0.999 ? share : 1.0);
        tail->envelope.resize (env.size());
        for (size_t h = 0; h < env.size(); ++h)
            tail->envelope[h] = ref > 0.0f ? env[h] / ref : 0.0f;
    }

    tail->audio.setSize (1, (int) x.size());
    std::copy (x.begin(), x.end(), tail->audio.getWritePointer (0));
    return tail;
}

} // namespace sillage
