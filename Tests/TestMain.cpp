// Tests of the DSP core, without the plugin or the interface.
// Plain C++, no framework. Build with -DSILLAGE_BUILD_TESTS=ON and run SillageTests.

#include "../Source/core/SillageCore.h"
#include "../Source/core/Engine.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>
#include <thread>

using namespace sillage;

static int failures = 0;

static void check (bool condition, const char* what, double value)
{
    std::printf ("[%s] %s (%.6g)\n", condition ? " ok " : "FAIL", what, value);
    if (! condition) ++failures;
}

// A decaying sound with 5 partials, preceded by a noisy attack.
constexpr double twoPi = 6.283185307179586476925286766559;

static std::shared_ptr<SourceAudio> makeTestSound (double sr = 44100.0, double seconds = 4.0)
{
    auto src = std::make_shared<SourceAudio>();
    src->sampleRate = sr;
    const int n = (int) (sr * seconds);
    src->mono.resize ((size_t) n);
    std::mt19937 rng (1234);
    std::uniform_real_distribution<float> noise (-1.0f, 1.0f);
    const double partials[5][2] = { { 220, 1.0 }, { 440, 0.5 }, { 663, 0.3 }, { 1100, 0.2 }, { 2750, 0.1 } };
    auto* x = src->mono.data();
    for (int i = 0; i < n; ++i)
    {
        const double t = i / sr;
        double s = 0.0;
        for (auto& p : partials) s += p[1] * std::sin (twoPi * p[0] * t);
        s *= std::exp (-0.5 * t);
        if (t < 0.05) s += noise (rng) * 3.0 * (1.0 - t / 0.05);
        s += noise (rng) * 0.002;
        x[i] = (float) s;
    }
    return src;
}

// Energy of a signal at one frequency (single DFT bin, Hann window).
static double levelAt (const float* x, int n, double sr, double freq)
{
    double re = 0.0, im = 0.0;
    for (int i = 0; i < n; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (twoPi * i / n);
        const double ph = twoPi * freq * i / sr;
        re += x[i] * w * std::cos (ph);
        im -= x[i] * w * std::sin (ph);
    }
    return 20.0 * std::log10 (std::sqrt (re * re + im * im) + 1e-12);
}

// Largest jump between consecutive samples, relative to the peak level.
static double worstJump (const std::vector<float>& x, double& peak)
{
    peak = 0.0;
    double jump = 0.0;
    for (size_t i = 0; i < x.size(); ++i)
    {
        peak = std::max (peak, (double) std::abs (x[i]));
        if (i > 0) jump = std::max (jump, (double) std::abs (x[i] - x[i - 1]));
    }
    return peak > 0.0 ? jump / peak : 0.0;
}

int main()
{
    const double sr = 44100.0;
    auto src = makeTestSound (sr);

    // 1. Analysis
    AnalysisSettings as;
    as.maxPartials = 8;
    auto an = analyseTail (*src, as);
    check (an->ok, "analyse ok", (double) an->partials.size());
    check (an->partials.size() == 5, "5 partiels trouves", (double) an->partials.size());
    const double expected[5] = { 220, 440, 663, 1100, 2750 };
    double worst = 0.0;
    for (size_t i = 0; i < std::min<size_t> (5, an->partials.size()); ++i)
        worst = std::max (worst, std::abs (an->partials[i].freq - expected[i]));
    check (worst < 0.5, "frequences a moins de 0,5 Hz", worst);
    check (std::abs (an->fundamental - 220.0) < 0.5, "fondamentale 220 Hz", an->fundamental);
    check (std::abs (an->partials[0].amp / std::exp (-0.5 * an->tailStart / sr) - 1.0) < 0.5,
           "amplitude du 1er partiel coherente", an->partials[0].amp);

    // 1b. Harmonic numbers of a stretched (inharmonic) string: 14 partials, B = 0.0004.
    {
        AnalysisResult stretched;
        stretched.fundamental = 110.0 * std::sqrt (1.0004);
        for (int h = 1; h <= 14; ++h)
            stretched.partials.push_back ({ 110.0 * h * std::sqrt (1.0 + 0.0004 * h * h), 1.0, 0.0 });
        const auto numbers = harmonicNumbers (stretched);
        bool right = true;
        for (int h = 1; h <= 14; ++h) right = right && numbers[(size_t) h - 1] == h;
        check (right, "numeros d'harmoniques d'une corde inharmonique", (double) numbers.back());
        check (selectionPreset (stretched, 0, "odd") == 0x1555u, "preset odd sur corde inharmonique",
               (double) selectionPreset (stretched, 0, "odd"));

        // A missing harmonic (the 3rd) keeps the numbering right after it.
        stretched.partials.erase (stretched.partials.begin() + 2);
        const auto gap = harmonicNumbers (stretched);
        check (gap[2] == 4 && gap.back() == 14, "harmonique manquant : numerotation conservee", (double) gap[2]);
    }

    // 2. STFT with a mask of ones must give the input back.
    {
        std::vector<float> noise (20000);
        std::mt19937 rng (7);
        std::uniform_real_distribution<float> d (-1.0f, 1.0f);
        for (auto& v : noise) v = d (rng);
        auto copy = noise;
        applySpectralMask (copy, std::vector<float> ((1 << 12) / 2 + 1, 1.0f), 12);
        double err = 0.0;
        for (size_t i = 0; i < noise.size(); ++i) err = std::max (err, (double) std::abs (copy[i] - noise[i]));
        check (err < 1e-4, "STFT transparente (masque = 1)", err);
    }

    // 3. Keep only the fundamental: the other partials must vanish.
    RenderSettings rs;
    rs.loop = false;
    auto onlyFirst = renderTail (*src, *an, 1u, rs);
    {
        const float* x = onlyFirst->audio.data();
        const int n = std::min ((int) onlyFirst->audio.size(), (int) sr);
        const double l220 = levelAt (x, n, sr, 220.0), l440 = levelAt (x, n, sr, 440.0);
        check (l220 - l440 > 40.0, "partiel 2 retire (ecart en dB)", l220 - l440);
        check (std::abs (x[0]) < 1e-4, "debut a zero (fondu d'entree)", std::abs (x[0]));
        check (std::abs (x[onlyFirst->audio.size() - 1]) < 1e-4, "fin a zero (fondu de sortie)",
               std::abs (x[onlyFirst->audio.size() - 1]));
    }

    // 4. Seamless loop: the jump across the loop point is no larger than inside the signal.
    rs.loop = true;
    for (int flatten = 0; flatten < 2; ++flatten)
    {
        rs.flatten = flatten == 1;
        auto looped = renderTail (*src, *an, allPartialsMask ((int) an->partials.size()), rs);
        check (looped->looping, rs.flatten ? "boucle creee (tenue)" : "boucle creee", (double) looped->loopStart);
        const float* x = looped->audio.data();
        double maxStep = 0.0;
        for (int i = looped->loopStart; i < looped->loopEnd; ++i)
            maxStep = std::max (maxStep, (double) std::abs (x[i] - x[i - 1]));
        const double wrapStep = std::abs (x[looped->loopStart] - x[looped->loopEnd - 1]);
        check (wrapStep <= maxStep * 1.05, rs.flatten ? "raccord de boucle sans saut (tenue)" : "raccord de boucle sans saut",
               wrapStep / maxStep);

        // Same level at both ends of the loop: no level jump at each turn.
        const int win = (int) (0.25 * sr);
        auto rms = [&] (int from)
        {
            double e = 0.0;
            for (int i = from; i < from + win; ++i) e += (double) x[i] * x[i];
            return std::sqrt (e / win);
        };
        const double startDb = 20.0 * std::log10 (rms (looped->loopStart));
        const double endDb   = 20.0 * std::log10 (rms (looped->loopEnd - (int) (0.5 * sr) - win));
        check (std::abs (startDb - endDb) < 1.5, rs.flatten ? "niveau stable dans la boucle (tenue, dB)" : "niveau stable dans la boucle (dB)",
               startDb - endDb);
    }

    // 5. Engine: notes on, hold, notes off, both layers, at another sample rate than the source.
    for (float mixValue : { 0.0f, 0.5f, 1.0f })
    {
        Engine engine;
        engine.prepare (48000.0);
        engine.autoRoot = true;
        engine.mix = mixValue;
        engine.attack = 0.01f;
        engine.release = 0.2f;
        engine.setSource (src);
        for (int i = 0; i < 500 && (engine.isBusy() || engine.getTail() == nullptr); ++i)
            std::this_thread::sleep_for (std::chrono::milliseconds (10));

        const int total = 48000 * 4, block = 512;
        std::vector<float> left ((size_t) total), right ((size_t) total);
        for (int pos = 0; pos < total; pos += block)
        {
            if (pos == 0)            engine.noteOn (57, 0.8f);
            if (pos == 24064)        engine.noteOn (64, 0.8f);
            if (pos == 512 * 187)    engine.noteOff (57);
            if (pos == 512 * 193)    engine.noteOff (64);
            engine.process (left.data() + pos, right.data() + pos, std::min (block, total - pos));
        }
        engine.collectGarbage();

        double peak = 0.0;
        const double jump = worstJump (left, peak);
        bool finite = true;
        for (int i = 0; i < total; ++i)
            finite = finite && std::isfinite (left[(size_t) i]) && std::isfinite (right[(size_t) i]);
        float tailLevel = 0.0f;
        for (int i = 48000 * 3; i < total; ++i) tailLevel = std::max (tailLevel, std::abs (left[(size_t) i]));

        char label[96];
        std::snprintf (label, sizeof label, "moteur mix=%.1f : pas de NaN", mixValue);
        check (finite, label, peak);
        std::snprintf (label, sizeof label, "moteur mix=%.1f : niveau raisonnable", mixValue);
        check (peak > 0.05 && peak < 2.0, label, peak);
        std::snprintf (label, sizeof label, "moteur mix=%.1f : aucun saut (clic)", mixValue);
        check (jump < 0.2, label, jump);
        std::snprintf (label, sizeof label, "moteur mix=%.1f : silence apres le relachement", mixValue);
        check (tailLevel < 1e-6, label, tailLevel);
    }

    // 6. Engine: selection change while a note plays, then re-analysis with other settings.
    {
        Engine engine;
        engine.prepare (44100.0);
        engine.setSource (src);
        for (int i = 0; i < 500 && (engine.isBusy() || engine.getTail() == nullptr); ++i)
            std::this_thread::sleep_for (std::chrono::milliseconds (10));
        std::vector<float> l (512), r (512);
        engine.noteOn (57, 1.0f);
        for (int b = 0; b < 50; ++b) engine.process (l.data(), r.data(), 512);
        engine.setSelection (1u);
        for (int i = 0; i < 500 && engine.isBusy(); ++i)
        {
            engine.process (l.data(), r.data(), 512);
            std::this_thread::sleep_for (std::chrono::milliseconds (2));
        }
        check (engine.getTail() != nullptr && engine.getTail()->selected.size() == 1, "moteur : nouvelle selection rendue",
               engine.getTail() != nullptr ? (double) engine.getTail()->selected.size() : -1.0);
        AnalysisSettings fewer;
        fewer.maxPartials = 3;
        engine.setAnalysisSettings (fewer);
        for (int i = 0; i < 500 && engine.isBusy(); ++i)
            std::this_thread::sleep_for (std::chrono::milliseconds (10));
        check (engine.getAnalysis()->partials.size() == 3 && engine.getSelection() == 7u, "moteur : reanalyse a 3 partiels",
               (double) engine.getAnalysis()->partials.size());
        engine.allNotesOff();
        for (int b = 0; b < 400; ++b) engine.process (l.data(), r.data(), 512);
        engine.collectGarbage();
    }

    std::printf (failures == 0 ? "\nTous les tests passent.\n" : "\n%d test(s) en echec.\n", failures);
    return failures == 0 ? 0 : 1;
}
