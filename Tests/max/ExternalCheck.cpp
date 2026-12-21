// Drives sillage~ through the Max API stand-in, the way a patch would:
// buffer~ source, attributes, analysis messages, selection, notes, audio, export.

#include "ext.h"
#include "ext_obex.h"
#include "z_dsp.h"
#include "MaxMock.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>
#include <thread>

extern "C" void ext_main (void*);

static int failures = 0;
static void check (bool ok, const char* what, double value)
{
    std::printf ("[%s] %s (%.6g)\n", ok ? " ok " : "FAIL", what, value);
    if (! ok) ++failures;
}

static t_atom sym (const char* s) { t_atom a; atom_setsym (&a, gensym (s)); return a; }
static t_atom num (double v)      { t_atom a; atom_setfloat (&a, v); return a; }
static t_atom lng (long v)        { t_atom a; atom_setlong (&a, v); return a; }

template <typename Fn> static Fn methodOf (const char* name) { return (Fn) mock::lastClass->methods.at (name); }

static void send (void* x, const char* selector, std::vector<t_atom> args = {})
{
    using Gimme = void (*) (void*, t_symbol*, long, t_atom*);
    methodOf<Gimme> (selector) (x, gensym (selector), (long) args.size(), args.data());
}

static std::vector<mock::Message> waitFor (const char* selector, int timeoutMs = 10000)
{
    std::vector<mock::Message> all;
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds (timeoutMs);
    while (std::chrono::steady_clock::now() < end)
    {
        mock::pump();
        for (auto& m : mock::takeMessages()) all.push_back (m);
        for (auto& m : all)
            if (m.selector == selector && ! (m.selector == "status" && std::string (atom_getsym (&m.args[0])->s_name).find ("...") != std::string::npos))
                return all;
        std::this_thread::sleep_for (std::chrono::milliseconds (5));
    }
    return all;
}

static const mock::Message* find (const std::vector<mock::Message>& ms, const char* selector)
{
    const mock::Message* last = nullptr;
    for (auto& m : ms) if (m.selector == selector) last = &m;
    return last;
}

int main()
{
    ext_main (nullptr);
    check (mock::lastClass != nullptr && mock::lastClass->name == "sillage~", "classe sillage~ enregistree", 0);

    // A slightly inharmonic string on A2 (110 Hz) with a noisy attack, in a stereo buffer~.
    const double sr = 48000.0;
    auto& src = mock::buffers["src"];
    src.frames = (long) (sr * 6.0); src.channels = 2; src.sampleRate = sr;
    src.data.assign ((size_t) (src.frames * 2), 0.0f);
    std::mt19937 rng (3);
    std::uniform_real_distribution<float> noise (-1.0f, 1.0f);
    for (long i = 0; i < src.frames; ++i)
    {
        const double t = i / sr;
        double s = 0.0;
        for (int h = 1; h <= 14; ++h)
            s += std::sin (2.0 * M_PI * 110.0 * h * std::sqrt (1.0 + 0.0004 * h * h) * t) / h * std::exp (-t * (0.3 + 0.08 * h));
        if (t < 0.03) s += noise (rng) * 2.0 * (1.0 - t / 0.03);
        src.data[(size_t) (2 * i)] = src.data[(size_t) (2 * i + 1)] = (float) (0.4 * s);
    }

    // [sillage~ src @partials 16 @mix 0.3]
    std::vector<t_atom> args { sym ("src"), sym ("@partials"), lng (16), sym ("@mix"), num (0.3) };
    using NewFn = void* (*) (t_symbol*, long, t_atom*);
    void* x = ((NewFn) mock::lastClass->mnew) (gensym ("sillage~"), (long) args.size(), args.data());
    check (x != nullptr, "objet cree", 0);

    auto msgs = waitFor ("selection");
    const auto* fundamental = find (msgs, "fundamental");
    const auto* partials = find (msgs, "partials");
    const auto* selection = find (msgs, "selection");
    check (fundamental != nullptr && std::abs (atom_getfloat (&fundamental->args[0]) - 110.0 * std::sqrt (1.0004)) < 0.5,
           "fondamentale detectee", fundamental ? atom_getfloat (&fundamental->args[0]) : -1);
    check (fundamental != nullptr && std::abs (atom_getfloat (&fundamental->args[1]) - 45.0) < 0.1,
           "note MIDI de la fondamentale (A2 = 45)", fundamental ? atom_getfloat (&fundamental->args[1]) : -1);
    check (partials != nullptr && partials->args.size() == 28, "14 partiels en sortie (paires Hz dB)", partials ? (double) partials->args.size() : -1);
    long selected = 0;
    if (selection) for (auto& a : selection->args) selected += atom_getlong (&a);
    check (selected == 14, "tous les partiels selectionnes", (double) selected);

    // "odd" preset
    send (x, "odd");
    msgs = waitFor ("selection");
    selection = find (msgs, "selection");
    std::string pattern;
    if (selection) for (auto& a : selection->args) pattern += atom_getlong (&a) ? '1' : '0';
    check (pattern == "10101010101010", "preset odd (harmoniques impairs)", 0);
    std::printf ("       selection : %s\n", pattern.c_str());

    // select / toggle
    send (x, "select", { lng (1), lng (3) });
    msgs = waitFor ("selection");
    methodOf<void (*) (void*, t_atom_long)> ("toggle") (x, 2);
    msgs = waitFor ("selection");
    selection = find (msgs, "selection");
    pattern.clear();
    if (selection) for (auto& a : selection->args) pattern += atom_getlong (&a) ? '1' : '0';
    check (pattern == "11100000000000", "select 1 3 puis toggle 2", 0);

    // Back to odd harmonics, filtered sound only
    send (x, "odd");
    t_atom zero = num (0.0);
    mock::setAttribute (x, "mix", 1, &zero);
    waitFor ("selection");

    // DSP: 48 kHz, vector size 64
    methodOf<void (*) (void*, t_object*, short*, double, long, long)> ("dsp64") (x, nullptr, nullptr, sr, 64, 0);
    check (mock::perform != nullptr, "routine audio enregistree (dsp_add64)", 0);

    std::vector<double> left, right;
    double outL[64], outR[64];
    double* outs[2] = { outL, outR };
    auto run = [&] (double seconds)
    {
        for (int b = 0; b < (int) (seconds * sr / 64); ++b)
        {
            mock::perform (mock::performObject, nullptr, nullptr, 1, outs, 2, 64, 0, nullptr);
            left.insert (left.end(), outL, outL + 64);
            right.insert (right.end(), outR, outR + 64);
        }
    };

    send (x, "note", { lng (45), lng (100) });
    run (1.5);
    send (x, "note", { lng (45), lng (0) });
    run (3.0);

    double peak = 0.0, jump = 0.0;
    bool finite = true;
    for (size_t i = 0; i < left.size(); ++i)
    {
        finite = finite && std::isfinite (left[i]) && std::isfinite (right[i]);
        peak = std::max (peak, std::abs (left[i]));
        if (i > 0) jump = std::max (jump, std::abs (left[i] - left[i - 1]));
    }
    double lastSecond = 0.0;
    for (size_t i = left.size() - (size_t) sr; i < left.size(); ++i) lastSecond = std::max (lastSecond, std::abs (left[i]));
    check (finite, "audio sans NaN", peak);
    check (peak > 0.02 && peak < 2.0, "niveau de la note", peak);
    check (jump / peak < 0.2, "aucun clic", jump / peak);
    check (lastSecond < 1e-6, "silence apres le relachement", lastSecond);

    // Even harmonics must be gone (A2 played at its original pitch)
    auto levelAt = [&] (double f)
    {
        const size_t from = (size_t) (0.3 * sr), n = (size_t) (0.6 * sr);
        double re = 0, im = 0;
        for (size_t i = 0; i < n; ++i)
        {
            const double w = 0.5 - 0.5 * std::cos (2 * M_PI * i / n), ph = 2 * M_PI * f * i / sr;
            re += left[from + i] * w * std::cos (ph); im -= left[from + i] * w * std::sin (ph);
        }
        return 20 * std::log10 (std::sqrt (re * re + im * im) + 1e-12);
    };
    const double h1 = levelAt (110.0 * std::sqrt (1.0004)), h2 = levelAt (220.0 * std::sqrt (1.0016));
    check (h1 - h2 > 60.0, "harmonique 2 supprime (ecart dB)", h1 - h2);

    // Export to a 64 x 2 buffer~ for gen~
    auto& parts = mock::buffers["parts"];
    parts.frames = 64; parts.channels = 2; parts.data.assign (128, -1.0f);
    methodOf<void (*) (void*, t_symbol*)> ("export") (x, gensym ("parts"));
    msgs = mock::takeMessages();
    const auto* npart = find (msgs, "npart");
    double sum = 0.0;
    for (int i = 0; i < 64; ++i) sum += parts.data[(size_t) (2 * i + 1)];
    check (npart != nullptr && atom_getlong (&npart->args[0]) == 7, "export : npart 7", npart ? (double) atom_getlong (&npart->args[0]) : -1);
    check (std::abs (parts.data[0] - 110.0 * std::sqrt (1.0004)) < 0.5 && std::abs (parts.data[2] - 330.0 * std::sqrt (1.0036)) < 0.5,
           "export : frequences des harmoniques 1 et 3", parts.data[2]);
    check (std::abs (sum - 1.0) < 1e-4 && parts.data[14] == 0.0f && parts.dirty, "export : amplitudes (somme 1), reste a zero", sum);

    // Re-analysis through an attribute
    t_atom three = lng (3);
    mock::setAttribute (x, "partials", 1, &three);
    msgs = waitFor ("selection");
    partials = find (msgs, "partials");
    check (partials != nullptr && partials->args.size() == 6, "attribut partials 3 : nouvelle analyse", partials ? (double) partials->args.size() : -1);

    // Missing buffer
    methodOf<void (*) (void*, t_symbol*)> ("set") (x, gensym ("nothing"));

    // Free while a note is playing
    send (x, "note", { lng (50), lng (90) });
    run (0.2);
    ((void (*) (void*)) mock::lastClass->mfree) (x);
    free (x);
    check (true, "objet libere proprement", 0);

    std::printf (failures == 0 ? "\nTous les tests de sillage~ passent.\n" : "\n%d test(s) en echec.\n", failures);
    return failures == 0 ? 0 : 1;
}
