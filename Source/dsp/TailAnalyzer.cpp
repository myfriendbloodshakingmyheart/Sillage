#include "TailAnalyzer.h"
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <cmath>

namespace sillage
{

namespace
{
    constexpr int maxFftOrder   = 14;   // 16384 points, ~2.7 Hz at 44.1 kHz
    constexpr int minFftOrder   = 10;   // 1024 points
    constexpr int maxFrames     = 8;
    constexpr double minSpacing = 3.0;  // bins between two partials
    constexpr int floorBlock    = 64;   // bins per noise-floor block

    float median (std::vector<float> v)
    {
        if (v.empty()) return -200.0f;
        const auto mid = v.size() / 2;
        std::nth_element (v.begin(), v.begin() + (long) mid, v.end());
        auto m = v[mid];
        if (v.size() % 2 == 0)
        {
            auto lower = *std::max_element (v.begin(), v.begin() + (long) mid);
            m = 0.5f * (m + lower);
        }
        return m;
    }

    // Moves a position forward to the next rising zero crossing (within maxSearch samples).
    int nextZeroCrossing (const float* x, int pos, int total, int maxSearch)
    {
        for (int i = std::max (1, pos); i < std::min (total, pos + maxSearch); ++i)
            if (x[i - 1] <= 0.0f && x[i] > 0.0f)
                return i;
        return pos;
    }
}

AnalysisResult::Ptr analyseTail (const SourceAudio& source, const AnalysisSettings& s)
{
    AnalysisResult::Ptr result = new AnalysisResult();
    const auto sr    = source.sampleRate;
    const auto total = source.mono.getNumSamples();
    const auto* x    = source.mono.getReadPointer (0);
    result->sampleRate = sr;

    if (total <= 0)
    {
        result->message = juce::String::fromUTF8 ("Aucun son charg\xc3\xa9");
        return result;
    }

    // 1. End of the attack: loudest 5 ms block within the first 10 seconds.
    const int searchLen = std::min (total, (int) (sr * 10.0));
    const int hop = std::max (1, (int) std::round (sr * 0.005));
    int peakPos = 0;
    double peakVal = -1.0;
    for (int p = 0; p + hop <= searchLen; p += hop)
    {
        double e = 0.0;
        for (int q = 0; q < hop; ++q)
            e += (double) x[p + q] * x[p + q];
        if (e > peakVal) { peakVal = e; peakPos = p; }
    }

    int start = peakPos + (int) std::round (s.skipMs * sr / 1000.0);
    start = nextZeroCrossing (x, start, total, (int) (sr * 0.01));
    result->tailStart = std::min (start, total);

    const int avail = total - start;
    if (avail < (1 << minFftOrder))
    {
        result->message = juce::String::fromUTF8 ("Queue trop courte : r\xc3\xa9" "duis \xc2\xab Ignorer l'attaque \xc2\xbb");
        return result;
    }

    // 2. FFT size and frame count adapted to the length of the tail.
    int order = maxFftOrder;
    while ((1 << order) > avail && order > minFftOrder)
        --order;
    const int N      = 1 << order;
    const int half   = N / 2;
    const int fhop   = N / 2;
    const int frames = std::min (maxFrames, (avail - N) / fhop + 1);
    result->analysisSpan = (frames - 1) * fhop + N;

    std::vector<float> window ((size_t) N);
    double winSum = 0.0;
    for (int i = 0; i < N; ++i)
    {
        window[(size_t) i] = (float) (0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * i / N));
        winSum += window[(size_t) i];
    }

    juce::dsp::FFT fft (order);
    std::vector<float> work ((size_t) (2 * N));
    std::vector<double> power ((size_t) half + 1, 0.0);

    for (int f = 0; f < frames; ++f)
    {
        const float* in = x + start + f * fhop;
        std::fill (work.begin(), work.end(), 0.0f);
        for (int i = 0; i < N; ++i)
            work[(size_t) i] = in[i] * window[(size_t) i];
        fft.performFrequencyOnlyForwardTransform (work.data(), true);
        for (int k = 0; k <= half; ++k)
            power[(size_t) k] += (double) work[(size_t) k] * work[(size_t) k];
    }

    std::vector<float> db ((size_t) half + 1);
    for (int k = 0; k <= half; ++k)
        db[(size_t) k] = (float) (10.0 * std::log10 (power[(size_t) k] / frames + 1e-20));

    // 3. Noise floor: median per block, linearly interpolated.
    const int nBlocks = (half + 1 + floorBlock - 1) / floorBlock;
    std::vector<float> blockMedian ((size_t) nBlocks);
    for (int b = 0; b < nBlocks; ++b)
    {
        const int from = b * floorBlock, to = std::min (half + 1, (b + 1) * floorBlock);
        blockMedian[(size_t) b] = median (std::vector<float> (db.begin() + from, db.begin() + to));
    }
    auto floorAt = [&] (double bin)
    {
        const double pos = bin / floorBlock - 0.5;
        if (pos <= 0.0)          return (double) blockMedian.front();
        if (pos >= nBlocks - 1)  return (double) blockMedian.back();
        const int i0 = (int) pos;
        const double t = pos - i0;
        return blockMedian[(size_t) i0] * (1.0 - t) + blockMedian[(size_t) i0 + 1] * t;
    };

    // 4. Peaks: local maximum over +-2 bins, emerging enough, refined by parabolic interpolation.
    struct Candidate { double bin, freq, peakDb; };
    std::vector<Candidate> candidates;
    const int kMin = std::max (2, (int) std::ceil (s.fMin * N / sr));
    const int kMax = std::min (half - 2, (int) std::floor (s.fMax * N / sr));

    for (int k = kMin; k <= kMax; ++k)
    {
        const double v = db[(size_t) k];
        if (v > db[(size_t) k - 1] && v >= db[(size_t) k + 1]
            && v > db[(size_t) k - 2] && v >= db[(size_t) k + 2]
            && v - floorAt (k) >= s.prominenceDb)
        {
            const double a = db[(size_t) k - 1], c = db[(size_t) k + 1];
            const double den = a - 2.0 * v + c;
            double d = std::abs (den) > 1e-12 ? 0.5 * (a - c) / den : 0.0;
            d = juce::jlimit (-0.5, 0.5, d);
            candidates.push_back ({ k + d, (k + d) * sr / N, v - 0.25 * (a - c) * d });
        }
    }

    // 5. Strongest first, skipping peaks too close to an already chosen one.
    std::sort (candidates.begin(), candidates.end(),
               [] (const Candidate& a, const Candidate& b) { return a.peakDb > b.peakDb; });

    const int wanted = juce::jlimit (1, maxPartials, s.maxPartials);
    std::vector<Candidate> chosen;
    for (const auto& c : candidates)
    {
        if ((int) chosen.size() >= wanted) break;
        bool farEnough = true;
        for (const auto& o : chosen)
            if (std::abs (o.bin - c.bin) < minSpacing) { farEnough = false; break; }
        if (farEnough) chosen.push_back (c);
    }

    if (chosen.empty())
    {
        result->message = juce::String::fromUTF8 ("Aucun partiel trouv\xc3\xa9 : baisse l'\xc3\xa9mergence");
        return result;
    }

    std::sort (chosen.begin(), chosen.end(),
               [] (const Candidate& a, const Candidate& b) { return a.freq < b.freq; });

    double maxAmp = 0.0;
    for (const auto& c : chosen)
    {
        Partial p;
        p.freq = c.freq;
        p.db   = c.peakDb;
        p.amp  = std::pow (10.0, c.peakDb / 20.0) * 2.0 / winSum;
        maxAmp = std::max (maxAmp, p.amp);
        result->partials.push_back (p);
    }

    // Fundamental: lowest partial that is reasonably strong.
    for (const auto& p : result->partials)
        if (p.amp >= 0.2 * maxAmp) { result->fundamental = p.freq; break; }

    result->spectrumDb = std::move (db);
    result->floorDb.resize ((size_t) half + 1);
    for (int k = 0; k <= half; ++k)
        result->floorDb[(size_t) k] = (float) floorAt (k);
    result->binHz = sr / N;

    result->ok = true;
    result->message = juce::String ((int) result->partials.size()) + " partiels";
    return result;
}

} // namespace sillage
