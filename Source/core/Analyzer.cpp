#include "SillageCore.h"
#include "Fft.h"
#include <algorithm>
#include <complex>
#include <string>
#include <cmath>

namespace sillage
{

namespace
{
    constexpr double twoPi = 6.283185307179586476925286766559;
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

AnalysisPtr analyseTail (const SourceAudio& source, const AnalysisSettings& s)
{
    auto result = std::make_shared<AnalysisResult>();
    const auto sr    = source.sampleRate;
    const auto total = (int) source.mono.size();
    const auto* x    = source.mono.data();
    result->sampleRate = sr;

    if (total <= 0)
    {
        result->message = "No sound loaded";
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
        result->message = "Tail too short: lower Tail start";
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
        window[(size_t) i] = (float) (0.5 - 0.5 * std::cos (twoPi * i / N));
        winSum += window[(size_t) i];
    }

    const Fft fft (order);
    std::vector<std::complex<double>> work ((size_t) N);
    std::vector<double> power ((size_t) half + 1, 0.0);

    for (int f = 0; f < frames; ++f)
    {
        const float* in = x + start + f * fhop;
        for (int i = 0; i < N; ++i)
            work[(size_t) i] = { (double) in[i] * window[(size_t) i], 0.0 };
        fft.forward (work);
        for (int k = 0; k <= half; ++k)
            power[(size_t) k] += std::norm (work[(size_t) k]);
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
            d = std::clamp (d, -0.5, 0.5);
            candidates.push_back ({ k + d, (k + d) * sr / N, v - 0.25 * (a - c) * d });
        }
    }

    // 5. Strongest first, skipping peaks too close to an already chosen one.
    std::sort (candidates.begin(), candidates.end(),
               [] (const Candidate& a, const Candidate& b) { return a.peakDb > b.peakDb; });

    const int wanted = std::clamp (s.maxPartials, 1, maxPartials);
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
        result->message = "No partials found: lower Prominence";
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
    result->message = std::to_string (result->partials.size()) + " partials found";
    return result;
}

} // namespace sillage

namespace sillage
{
double frequencyToMidi (double hz)
{
    return hz > 0.0 ? 69.0 + 12.0 * std::log2 (hz / 440.0) : 0.0;
}

std::vector<int> harmonicNumbers (const AnalysisResult& analysis)
{
    const auto& p = analysis.partials;
    std::vector<int> h (p.size(), 0);
    const double f0 = analysis.fundamental;
    if (p.empty() || f0 <= 0.0)
    {
        for (size_t i = 0; i < h.size(); ++i) h[i] = (int) i + 1;
        return h;
    }

    // Partials below the fundamental (noise, subharmonics) count as 1.
    size_t i = 0;
    for (; i < p.size() && p[i].freq < f0 * 0.75; ++i)
        h[i] = 1;
    if (i == p.size())
        return h;

    h[i] = std::max (1, (int) std::lround (p[i].freq / f0));
    for (++i; i < p.size(); ++i)
    {
        // Local spacing: frequency / harmonic number of the previous partial.
        const double spacing = p[i - 1].freq / h[i - 1];
        const int step = std::max (1, (int) std::lround ((p[i].freq - p[i - 1].freq) / spacing));
        h[i] = h[i - 1] + step;
    }
    return h;
}

uint64_t selectionPreset (const AnalysisResult& analysis, uint64_t current, const std::string& name)
{
    const int n = (int) analysis.partials.size();
    const uint64_t all = allPartialsMask (n);
    auto range = [] (int from, int to)
    {
        uint64_t m = 0;
        for (int i = from; i < to && i < 64; ++i) m |= uint64_t (1) << i;
        return m;
    };
    auto harmonics = [&] (bool even)
    {
        const auto h = harmonicNumbers (analysis);
        uint64_t m = 0;
        for (int i = 0; i < n && i < 64; ++i)
            if ((h[(size_t) i] % 2 == 0) == even) m |= uint64_t (1) << i;
        return m;
    };

    if (name == "all")    return all;
    if (name == "none")   return 0;
    if (name == "invert") return ~current & all;
    if (name == "low")    return range (0, (n + 2) / 3);
    if (name == "mid")    return range ((n + 2) / 3, (2 * n + 2) / 3);
    if (name == "high")   return range ((2 * n + 2) / 3, n);
    if (name == "even")   return harmonics (true);
    if (name == "odd")    return harmonics (false);
    return current;
}
} // namespace sillage
