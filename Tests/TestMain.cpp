// Tests of the DSP core, without the plugin or the interface.
// Build with -DSILLAGE_BUILD_TESTS=ON and run SillageTests.

#include "../Source/dsp/TailAnalyzer.h"
#include "../Source/dsp/TailRenderer.h"
#include "../Source/dsp/SillageVoice.h"
#include <cmath>
#include <cstdio>
#include <random>

using namespace sillage;

static int failures = 0;

static void check (bool condition, const char* what, double value)
{
    std::printf ("[%s] %s (%.6g)\n", condition ? " ok " : "FAIL", what, value);
    if (! condition) ++failures;
}

// A decaying sound with 5 partials, preceded by a noisy attack.
static SourceAudio::Ptr makeTestSound (double sr = 44100.0, double seconds = 4.0)
{
    SourceAudio::Ptr src = new SourceAudio();
    src->sampleRate = sr;
    const int n = (int) (sr * seconds);
    src->mono.setSize (1, n);
    std::mt19937 rng (1234);
    std::uniform_real_distribution<float> noise (-1.0f, 1.0f);
    const double partials[5][2] = { { 220, 1.0 }, { 440, 0.5 }, { 663, 0.3 }, { 1100, 0.2 }, { 2750, 0.1 } };
    auto* x = src->mono.getWritePointer (0);
    for (int i = 0; i < n; ++i)
    {
        const double t = i / sr;
        double s = 0.0;
        for (auto& p : partials) s += p[1] * std::sin (juce::MathConstants<double>::twoPi * p[0] * t);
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
        const double w = 0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * i / n);
        const double ph = juce::MathConstants<double>::twoPi * freq * i / sr;
        re += x[i] * w * std::cos (ph);
        im -= x[i] * w * std::sin (ph);
    }
    return 20.0 * std::log10 (std::sqrt (re * re + im * im) + 1e-12);
}

struct TestContext : VoiceContext
{
    RenderedTail::Ptr tail;
    std::atomic<float> mixV { 0.0f }, contrastV { 1.0f }, widthV { 0.6f }, attackV { 0.01f }, releaseV { 0.2f }, gainV { 0.0f };

    TestContext()
    {
        mix = &mixV; contrast = &contrastV; width = &widthV;
        attack = &attackV; release = &releaseV; gainDb = &gainV;
    }
    RenderedTail::Ptr getCurrentTail() override { return tail; }
    double getRootNote() override { return 57.0; } // A3 = 220 Hz
};

// Largest jump between consecutive samples, relative to the peak level.
static double worstJump (const juce::AudioBuffer<float>& b, int ch, double& peak)
{
    const float* x = b.getReadPointer (ch);
    peak = 0.0;
    double jump = 0.0;
    for (int i = 0; i < b.getNumSamples(); ++i)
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
        const float* x = onlyFirst->audio.getReadPointer (0);
        const int n = std::min (onlyFirst->audio.getNumSamples(), (int) sr);
        const double l220 = levelAt (x, n, sr, 220.0), l440 = levelAt (x, n, sr, 440.0);
        check (l220 - l440 > 40.0, "partiel 2 retire (ecart en dB)", l220 - l440);
        check (std::abs (x[0]) < 1e-4, "debut a zero (fondu d'entree)", std::abs (x[0]));
        check (std::abs (x[onlyFirst->audio.getNumSamples() - 1]) < 1e-4, "fin a zero (fondu de sortie)",
               std::abs (x[onlyFirst->audio.getNumSamples() - 1]));
    }

    // 4. Seamless loop: the jump across the loop point is no larger than inside the signal.
    rs.loop = true;
    for (int flatten = 0; flatten < 2; ++flatten)
    {
        rs.flatten = flatten == 1;
        auto looped = renderTail (*src, *an, allPartialsMask ((int) an->partials.size()), rs);
        check (looped->looping, rs.flatten ? "boucle creee (tenue)" : "boucle creee", (double) looped->loopStart);
        const float* x = looped->audio.getReadPointer (0);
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

    // 5. Voices: note on, hold, note off, with both layers, at two pitches.
    rs.flatten = false;
    TestContext ctx;
    ctx.tail = renderTail (*src, *an, allPartialsMask ((int) an->partials.size()), rs);
    for (float mixValue : { 0.0f, 0.5f, 1.0f })
    {
        ctx.mixV = mixValue;
        juce::Synthesiser synth;
        synth.addSound (new SillageSound());
        for (int v = 0; v < 4; ++v) synth.addVoice (new SillageVoice (ctx));
        synth.setCurrentPlaybackSampleRate (48000.0); // different from the source rate on purpose

        juce::AudioBuffer<float> out (2, 48000 * 4);
        out.clear();
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::noteOn (1, 57, 0.8f), 100);
        midi.addEvent (juce::MidiMessage::noteOn (1, 64, 0.8f), 24000);
        midi.addEvent (juce::MidiMessage::noteOff (1, 57), 48000 * 2);
        midi.addEvent (juce::MidiMessage::noteOff (1, 64), 48000 * 2 + 3000);

        for (int pos = 0; pos < out.getNumSamples(); pos += 512)
        {
            juce::MidiBuffer block;
            for (const auto m : midi)
                if (m.samplePosition >= pos && m.samplePosition < pos + 512)
                    block.addEvent (m.getMessage(), m.samplePosition - pos);
            juce::AudioBuffer<float> view (out.getArrayOfWritePointers(), 2, pos, std::min (512, out.getNumSamples() - pos));
            synth.renderNextBlock (view, block, 0, view.getNumSamples());
        }

        double peak = 0.0;
        const double jump = worstJump (out, 0, peak);
        bool finite = true;
        for (int i = 0; i < out.getNumSamples(); ++i)
            finite = finite && std::isfinite (out.getSample (0, i)) && std::isfinite (out.getSample (1, i));
        const double tailLevel = out.getMagnitude (0, 48000 * 3, 48000);

        char label[96];
        std::snprintf (label, sizeof label, "voix mix=%.1f : pas de NaN", mixValue);
        check (finite, label, peak);
        std::snprintf (label, sizeof label, "voix mix=%.1f : niveau raisonnable", mixValue);
        check (peak > 0.05 && peak < 2.0, label, peak);
        std::snprintf (label, sizeof label, "voix mix=%.1f : aucun saut (clic)", mixValue);
        check (jump < 0.2, label, jump);
        std::snprintf (label, sizeof label, "voix mix=%.1f : silence apres le relachement", mixValue);
        check (tailLevel < 1e-6, label, tailLevel);
    }

    std::printf (failures == 0 ? "\nTous les tests passent.\n" : "\n%d test(s) en echec.\n", failures);
    return failures == 0 ? 0 : 1;
}
