/*
    sillage~ : keeps only the resonance of a sound, in Max.

    Reads a sound from a buffer~, finds the end of the attack, analyses the
    tail, lets you choose its partials and plays the result polyphonically,
    without attack and without clicks. Same DSP core as the Sillage plugin.

    Messages
        set <buffer>        use this buffer~ as the source (reloads when the buffer~ changes)
        analyze             re-read the buffer~ and analyse again
        note <pitch> <vel>  play (vel 0 = release); "list pitch vel" works too
        bend <semitones>    pitch bend for all notes
        flush / stop        release every note
        all, none, invert, low, mid, high, even, odd    select groups of partials
        select <i> <j> ...  select exactly these partials (1 = lowest)
        toggle <i>          switch one partial on or off
        export <buffer>     write the selected partials into a buffer~ (channel 1: Hz,
                            channel 2: amplitude, sum = 1), then output "npart N"
        dump                output everything again

    Outlets: left signal, right signal, info (status, fundamental, tailstart,
             partials, selection, npart).
*/

// windows.h (pulled in by the Max headers) must not define min and max macros:
// they would break std::min and std::max.
#ifndef NOMINMAX
 #define NOMINMAX
#endif

#include "ext.h"
#include "ext_obex.h"
#include "ext_buffer.h"
#include "z_dsp.h"

#include "core/Engine.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

struct t_sillage
{
    t_pxobject ob;

    sillage::Engine* engine;
    t_buffer_ref* sourceRef;
    t_symbol* sourceName;

    void* infoOutlet;
    void* outputQelem;
    void* reloadClock;
    void* gcClock;

    float* scratchLeft;
    float* scratchRight;
    long scratchSize;

    // Analysis
    t_atom_long partials;
    double tailstart, prominence, fmin, fmax;
    // Rendering
    double residual, bandwidth;
    t_atom_long loop, sustain;
    // Real time
    double mix, contrast, width, attack, release, gain;
    t_atom_long autoroot;
    double root;
};

static t_class* sillage_class = nullptr;

static t_symbol* sym (const char* s) { return gensym (s); }

//==============================================================================
static void push_analysis_settings (t_sillage* x)
{
    sillage::AnalysisSettings s;
    s.maxPartials  = (int) x->partials;
    s.skipMs       = x->tailstart;
    s.prominenceDb = x->prominence;
    s.fMin         = x->fmin;
    s.fMax         = std::max (x->fmin + 10.0, x->fmax);
    x->engine->setAnalysisSettings (s);
}

static void push_render_settings (t_sillage* x)
{
    sillage::RenderSettings s;
    s.residual    = x->residual;
    s.bandwidthHz = x->bandwidth;
    s.loop        = x->loop != 0;
    s.flatten     = x->sustain != 0;
    x->engine->setRenderSettings (s);
}

static void push_realtime_settings (t_sillage* x)
{
    auto* e = x->engine;
    e->mix        = (float) x->mix;
    e->contrast   = (float) x->contrast;
    e->width      = (float) x->width;
    e->attack     = (float) x->attack;
    e->release    = (float) x->release;
    e->gainDb     = (float) x->gain;
    e->autoRoot   = x->autoroot != 0;
    e->manualRoot = (float) x->root;
}

//== Source buffer =============================================================
static bool load_source (t_sillage* x, bool keepSelection)
{
    if (x->sourceName == nullptr || x->sourceName == sym (""))
    {
        object_error ((t_object*) x, "no source: send set <buffer~ name>");
        return false;
    }

    if (x->sourceRef == nullptr) x->sourceRef = buffer_ref_new ((t_object*) x, x->sourceName);
    else                         buffer_ref_set (x->sourceRef, x->sourceName);

    t_buffer_obj* buffer = buffer_ref_getobject (x->sourceRef);
    if (buffer == nullptr)
    {
        object_error ((t_object*) x, "no buffer~ named %s", x->sourceName->s_name);
        return false;
    }

    const long frames   = (long) buffer_getframecount (buffer);
    const long channels = std::max<long> (1, (long) buffer_getchannelcount (buffer));
    const double rate   = (double) buffer_getsamplerate (buffer);

    float* samples = buffer_locksamples (buffer);
    if (samples == nullptr)
        return false;

    auto source = std::make_shared<sillage::SourceAudio>();
    source->sampleRate = rate > 0.0 ? rate : sys_getsr();
    source->name = x->sourceName->s_name;
    source->mono.assign ((size_t) frames, 0.0f);
    for (long i = 0; i < frames; ++i)
    {
        float sum = 0.0f;
        for (long c = 0; c < channels; ++c)
            sum += samples[i * channels + c];
        source->mono[(size_t) i] = sum / (float) channels;
    }
    buffer_unlocksamples (buffer);

    if (frames == 0)
    {
        object_warn ((t_object*) x, "buffer~ %s is empty", x->sourceName->s_name);
        return false;
    }

    x->engine->setSource (source, keepSelection);
    return true;
}

static void reload_tick (t_sillage* x) { load_source (x, false); }

static void sillage_set (t_sillage* x, t_symbol* name)
{
    x->sourceName = name;
    load_source (x, false);
}

static void sillage_analyze (t_sillage* x) { load_source (x, false); }

static void deferred_initial_load (t_sillage* x, t_symbol*, short, t_atom*)
{
    if (x->sourceName != nullptr)
        load_source (x, false);
}

static t_max_err sillage_notify (t_sillage* x, t_symbol* s, t_symbol* msg, void* sender, void* data)
{
    // A new file was loaded into the source buffer~: analyse it again (debounced).
    if (x->sourceRef != nullptr && s == x->sourceName && msg == sym ("buffer_modified"))
        clock_fdelay (x->reloadClock, 150.0);
    if (x->sourceRef != nullptr)
        return buffer_ref_notify (x->sourceRef, s, msg, sender, data);
    return MAX_ERR_NONE;
}

//== Info output (main thread) =================================================
static void sillage_output (t_sillage* x)
{
    auto* e = x->engine;
    e->collectGarbage();
    const auto analysis = e->getAnalysis();
    const uint64_t selection = e->getSelection();

    if (analysis != nullptr && analysis->ok)
    {
        const long n = (long) analysis->partials.size();
        std::vector<t_atom> atoms ((size_t) std::max<long> (2, 2 * n));

        atom_setfloat (&atoms[0], analysis->tailStart * 1000.0 / analysis->sampleRate);
        outlet_anything (x->infoOutlet, sym ("tailstart"), 1, atoms.data());

        atom_setfloat (&atoms[0], analysis->fundamental);
        atom_setfloat (&atoms[1], sillage::frequencyToMidi (analysis->fundamental));
        outlet_anything (x->infoOutlet, sym ("fundamental"), 2, atoms.data());

        for (long i = 0; i < n; ++i)
        {
            atom_setfloat (&atoms[(size_t) (2 * i)], analysis->partials[(size_t) i].freq);
            atom_setfloat (&atoms[(size_t) (2 * i + 1)], analysis->partials[(size_t) i].db);
        }
        outlet_anything (x->infoOutlet, sym ("partials"), (short) (2 * n), atoms.data());

        for (long i = 0; i < n; ++i)
            atom_setlong (&atoms[(size_t) i], (t_atom_long) ((selection >> i) & 1u));
        outlet_anything (x->infoOutlet, sym ("selection"), (short) n, atoms.data());
    }

    t_atom status;
    atom_setsym (&status, sym (e->getStatus().c_str()));
    outlet_anything (x->infoOutlet, sym ("status"), 1, &status);
}

static void sillage_dump (t_sillage* x) { sillage_output (x); }

static void gc_tick (t_sillage* x)
{
    x->engine->collectGarbage();
    clock_fdelay (x->gcClock, 2000.0);
}

//== Notes =====================================================================
static void play (t_sillage* x, long argc, t_atom* argv)
{
    if (argc < 1) return;
    const int pitch = (int) atom_getlong (argv);
    const double velocity = argc > 1 ? atom_getfloat (argv + 1) : 100.0;
    if (velocity > 0.0) x->engine->noteOn (pitch, (float) std::min (1.0, velocity / 127.0));
    else                x->engine->noteOff (pitch);
}

static void sillage_note (t_sillage* x, t_symbol*, long argc, t_atom* argv) { play (x, argc, argv); }
static void sillage_list (t_sillage* x, t_symbol*, long argc, t_atom* argv) { play (x, argc, argv); }
static void sillage_flush (t_sillage* x) { x->engine->allNotesOff(); }
static void sillage_bend (t_sillage* x, double semitones) { x->engine->pitchBend (semitones); }

//== Selection =================================================================
static void sillage_preset (t_sillage* x, t_symbol* s, long, t_atom*)
{
    const auto analysis = x->engine->getAnalysis();
    if (analysis == nullptr || ! analysis->ok) return;
    x->engine->setSelection (sillage::selectionPreset (*analysis, x->engine->getSelection(), s->s_name));
}

static void sillage_select (t_sillage* x, t_symbol*, long argc, t_atom* argv)
{
    uint64_t mask = 0;
    for (long i = 0; i < argc; ++i)
    {
        const long index = (long) atom_getlong (argv + i);
        if (index >= 1 && index <= sillage::maxPartials)
            mask |= uint64_t (1) << (index - 1);
    }
    x->engine->setSelection (mask);
}

static void sillage_toggle (t_sillage* x, t_atom_long index)
{
    if (index < 1 || index > sillage::maxPartials) return;
    x->engine->setSelection (x->engine->getSelection() ^ (uint64_t (1) << (index - 1)));
}

//== Export to a buffer~ for gen~ ==============================================
static void sillage_export (t_sillage* x, t_symbol* name)
{
    const auto analysis = x->engine->getAnalysis();
    if (analysis == nullptr || ! analysis->ok)
    {
        object_error ((t_object*) x, "nothing to export yet");
        return;
    }

    t_buffer_ref* ref = buffer_ref_new ((t_object*) x, name);
    t_buffer_obj* buffer = buffer_ref_getobject (ref);
    if (buffer == nullptr)
    {
        object_error ((t_object*) x, "no buffer~ named %s", name->s_name);
        object_free (ref);
        return;
    }

    const long frames = (long) buffer_getframecount (buffer);
    const long channels = (long) buffer_getchannelcount (buffer);
    if (channels < 2 || frames < 1)
    {
        object_error ((t_object*) x, "buffer~ %s needs 2 channels (e.g. buffer~ %s @samps 64 2)", name->s_name, name->s_name);
        object_free (ref);
        return;
    }

    // Selected partials, amplitudes with the contrast applied and a sum of 1 (no clipping).
    const uint64_t selection = x->engine->getSelection();
    std::vector<sillage::Partial> chosen;
    for (size_t i = 0; i < analysis->partials.size(); ++i)
        if ((selection >> i) & 1u) chosen.push_back (analysis->partials[i]);

    double maxAmp = 0.0, sum = 0.0;
    for (const auto& p : chosen) maxAmp = std::max (maxAmp, p.amp);
    std::vector<double> amps;
    for (const auto& p : chosen)
    {
        amps.push_back (maxAmp > 0.0 ? std::pow (p.amp / maxAmp, x->contrast) : 0.0);
        sum += amps.back();
    }

    float* samples = buffer_locksamples (buffer);
    if (samples == nullptr)
    {
        object_free (ref);
        return;
    }
    std::fill (samples, samples + frames * channels, 0.0f);
    const long count = std::min<long> ((long) chosen.size(), frames);
    for (long i = 0; i < count; ++i)
    {
        samples[i * channels + 0] = (float) chosen[(size_t) i].freq;
        samples[i * channels + 1] = (float) (sum > 0.0 ? amps[(size_t) i] / sum : 0.0);
    }
    buffer_unlocksamples (buffer);
    buffer_setdirty (buffer);
    object_free (ref);

    t_atom a;
    atom_setlong (&a, count);
    outlet_anything (x->infoOutlet, sym ("npart"), 1, &a);
}

//== Attributes ================================================================
static t_symbol* attr_name (t_object* attr) { return (t_symbol*) object_method (attr, sym ("getname")); }

static t_max_err set_analysis_attr (t_sillage* x, t_object* attr, long argc, t_atom* argv)
{
    if (argc < 1 || argv == nullptr) return MAX_ERR_NONE;
    const t_symbol* n = attr_name (attr);
    if      (n == sym ("partials"))   x->partials   = std::clamp<t_atom_long> (atom_getlong (argv), 1, sillage::maxPartials);
    else if (n == sym ("tailstart"))  x->tailstart  = std::clamp (atom_getfloat (argv), 0.0, 2000.0);
    else if (n == sym ("prominence")) x->prominence = std::clamp (atom_getfloat (argv), 0.0, 40.0);
    else if (n == sym ("fmin"))       x->fmin       = std::clamp (atom_getfloat (argv), 10.0, 2000.0);
    else if (n == sym ("fmax"))       x->fmax       = std::clamp (atom_getfloat (argv), 500.0, 20000.0);
    push_analysis_settings (x);
    return MAX_ERR_NONE;
}

static t_max_err set_render_attr (t_sillage* x, t_object* attr, long argc, t_atom* argv)
{
    if (argc < 1 || argv == nullptr) return MAX_ERR_NONE;
    const t_symbol* n = attr_name (attr);
    if      (n == sym ("residual"))  x->residual  = std::clamp (atom_getfloat (argv), 0.0, 1.0);
    else if (n == sym ("bandwidth")) x->bandwidth = std::clamp (atom_getfloat (argv), 3.0, 200.0);
    else if (n == sym ("loop"))      x->loop      = atom_getlong (argv) != 0;
    else if (n == sym ("sustain"))   x->sustain   = atom_getlong (argv) != 0;
    push_render_settings (x);
    return MAX_ERR_NONE;
}

static t_max_err set_realtime_attr (t_sillage* x, t_object* attr, long argc, t_atom* argv)
{
    if (argc < 1 || argv == nullptr) return MAX_ERR_NONE;
    const t_symbol* n = attr_name (attr);
    if      (n == sym ("mix"))      x->mix      = std::clamp (atom_getfloat (argv), 0.0, 1.0);
    else if (n == sym ("contrast")) x->contrast = std::clamp (atom_getfloat (argv), 0.0, 1.0);
    else if (n == sym ("width"))    x->width    = std::clamp (atom_getfloat (argv), 0.0, 1.0);
    else if (n == sym ("attack"))   x->attack   = std::clamp (atom_getfloat (argv), 0.005, 10.0);
    else if (n == sym ("release"))  x->release  = std::clamp (atom_getfloat (argv), 0.01, 20.0);
    else if (n == sym ("gain"))     x->gain     = std::clamp (atom_getfloat (argv), -48.0, 12.0);
    else if (n == sym ("autoroot")) x->autoroot = atom_getlong (argv) != 0;
    else if (n == sym ("root"))     x->root     = std::clamp (atom_getfloat (argv), 0.0, 127.0);
    push_realtime_settings (x);
    return MAX_ERR_NONE;
}

//== DSP =======================================================================
static void sillage_perform64 (t_sillage* x, t_object*, double**, long, double** outs, long numouts,
                               long frames, long, void*)
{
    if (frames > x->scratchSize || numouts < 2)
    {
        for (long c = 0; c < numouts; ++c) std::fill (outs[c], outs[c] + frames, 0.0);
        return;
    }
    x->engine->process (x->scratchLeft, x->scratchRight, (int) frames);
    for (long i = 0; i < frames; ++i)
    {
        outs[0][i] = x->scratchLeft[i];
        outs[1][i] = x->scratchRight[i];
    }
}

static void sillage_dsp64 (t_sillage* x, t_object* dsp64, short*, double samplerate, long maxvectorsize, long)
{
    if (maxvectorsize > x->scratchSize)
    {
        delete[] x->scratchLeft;
        delete[] x->scratchRight;
        x->scratchSize = maxvectorsize;
        x->scratchLeft = new float[(size_t) maxvectorsize];
        x->scratchRight = new float[(size_t) maxvectorsize];
    }
    x->engine->prepare (samplerate);
    object_method (dsp64, sym ("dsp_add64"), x, sillage_perform64, 0, nullptr);
}

//== Lifecycle =================================================================
static void sillage_assist (t_sillage*, void*, long m, long a, char* s)
{
    if (m == ASSIST_INLET)
        std::strncpy (s, "set <buffer>, note <pitch> <vel>, all/none/low/mid/high/even/odd, select, export...", 256);
    else if (a == 0) std::strncpy (s, "(signal) Left", 256);
    else if (a == 1) std::strncpy (s, "(signal) Right", 256);
    else             std::strncpy (s, "Info: status, fundamental, tailstart, partials, selection, npart", 256);
}

static void* sillage_new (t_symbol*, long argc, t_atom* argv)
{
    auto* x = (t_sillage*) object_alloc (sillage_class);
    if (x == nullptr)
        return nullptr;

    dsp_setup ((t_pxobject*) x, 1);
    x->ob.z_misc |= Z_NO_INPLACE;
    x->infoOutlet = outlet_new ((t_object*) x, nullptr);
    outlet_new ((t_object*) x, "signal");
    outlet_new ((t_object*) x, "signal");

    x->partials = 32;   x->tailstart = 150.0; x->prominence = 12.0; x->fmin = 30.0; x->fmax = 10000.0;
    x->residual = 0.0;  x->bandwidth = 20.0;  x->loop = 1;          x->sustain = 0;
    x->mix = 0.0;       x->contrast = 1.0;    x->width = 0.6;       x->attack = 0.05;
    x->release = 1.5;   x->gain = 0.0;        x->autoroot = 1;      x->root = 60.0;
    x->sourceRef = nullptr;
    x->sourceName = nullptr;
    x->scratchLeft = x->scratchRight = nullptr;
    x->scratchSize = 0;

    x->engine = new sillage::Engine();
    x->engine->prepare (sys_getsr());
    x->outputQelem = qelem_new (x, (method) sillage_output);
    x->reloadClock = clock_new (x, (method) reload_tick);
    x->gcClock = clock_new (x, (method) gc_tick);
    void* qelem = x->outputQelem;
    x->engine->onChange = [qelem] { qelem_set (qelem); };

    const long offset = attr_args_offset ((short) argc, argv);
    if (offset > 0 && atom_gettype (argv) == A_SYM)
        x->sourceName = atom_getsym (argv);
    attr_args_process (x, (short) argc, argv);

    push_analysis_settings (x);
    push_render_settings (x);
    push_realtime_settings (x);

    // The buffer~ may be created after this object when a patch opens.
    if (x->sourceName != nullptr)
        defer_low (x, (method) deferred_initial_load, nullptr, 0, nullptr);
    clock_fdelay (x->gcClock, 2000.0);
    return x;
}

static void sillage_free (t_sillage* x)
{
    dsp_free ((t_pxobject*) x);
    delete x->engine; // joins the analysis thread
    x->engine = nullptr;
    qelem_free (x->outputQelem);
    object_free (x->reloadClock);
    object_free (x->gcClock);
    if (x->sourceRef != nullptr)
        object_free (x->sourceRef);
    delete[] x->scratchLeft;
    delete[] x->scratchRight;
}

//== Class =====================================================================
extern "C" C74_EXPORT void ext_main (void*)
{
    t_class* c = class_new ("sillage~", (method) sillage_new, (method) sillage_free,
                            (long) sizeof (t_sillage), 0L, A_GIMME, 0);

    class_addmethod (c, (method) sillage_dsp64, "dsp64", A_CANT, 0);
    class_addmethod (c, (method) sillage_assist, "assist", A_CANT, 0);
    class_addmethod (c, (method) sillage_notify, "notify", A_CANT, 0);

    class_addmethod (c, (method) sillage_set, "set", A_SYM, 0);
    class_addmethod (c, (method) sillage_analyze, "analyze", 0);
    class_addmethod (c, (method) sillage_note, "note", A_GIMME, 0);
    class_addmethod (c, (method) sillage_list, "list", A_GIMME, 0);
    class_addmethod (c, (method) sillage_flush, "flush", 0);
    class_addmethod (c, (method) sillage_flush, "stop", 0);
    class_addmethod (c, (method) sillage_bend, "bend", A_FLOAT, 0);
    for (const char* preset : { "all", "none", "invert", "low", "mid", "high", "even", "odd" })
        class_addmethod (c, (method) sillage_preset, preset, A_GIMME, 0);
    class_addmethod (c, (method) sillage_select, "select", A_GIMME, 0);
    class_addmethod (c, (method) sillage_toggle, "toggle", A_LONG, 0);
    class_addmethod (c, (method) sillage_export, "export", A_SYM, 0);
    class_addmethod (c, (method) sillage_dump, "dump", 0);

    // Analysis
    CLASS_ATTR_LONG (c, "partials", 0, t_sillage, partials);
    CLASS_ATTR_ACCESSORS (c, "partials", nullptr, set_analysis_attr);
    CLASS_ATTR_LABEL (c, "partials", 0, "Partials");
    CLASS_ATTR_CATEGORY (c, "partials", 0, "Analysis");
    CLASS_ATTR_ORDER (c, "partials", 0, "1");

    CLASS_ATTR_DOUBLE (c, "tailstart", 0, t_sillage, tailstart);
    CLASS_ATTR_ACCESSORS (c, "tailstart", nullptr, set_analysis_attr);
    CLASS_ATTR_LABEL (c, "tailstart", 0, "Tail start (ms)");
    CLASS_ATTR_CATEGORY (c, "tailstart", 0, "Analysis");
    CLASS_ATTR_ORDER (c, "tailstart", 0, "2");

    CLASS_ATTR_DOUBLE (c, "prominence", 0, t_sillage, prominence);
    CLASS_ATTR_ACCESSORS (c, "prominence", nullptr, set_analysis_attr);
    CLASS_ATTR_LABEL (c, "prominence", 0, "Prominence (dB)");
    CLASS_ATTR_CATEGORY (c, "prominence", 0, "Analysis");
    CLASS_ATTR_ORDER (c, "prominence", 0, "3");

    CLASS_ATTR_DOUBLE (c, "fmin", 0, t_sillage, fmin);
    CLASS_ATTR_ACCESSORS (c, "fmin", nullptr, set_analysis_attr);
    CLASS_ATTR_LABEL (c, "fmin", 0, "Min freq (Hz)");
    CLASS_ATTR_CATEGORY (c, "fmin", 0, "Analysis");
    CLASS_ATTR_ORDER (c, "fmin", 0, "4");

    CLASS_ATTR_DOUBLE (c, "fmax", 0, t_sillage, fmax);
    CLASS_ATTR_ACCESSORS (c, "fmax", nullptr, set_analysis_attr);
    CLASS_ATTR_LABEL (c, "fmax", 0, "Max freq (Hz)");
    CLASS_ATTR_CATEGORY (c, "fmax", 0, "Analysis");
    CLASS_ATTR_ORDER (c, "fmax", 0, "5");

    // Sound
    CLASS_ATTR_DOUBLE (c, "mix", 0, t_sillage, mix);
    CLASS_ATTR_ACCESSORS (c, "mix", nullptr, set_realtime_attr);
    CLASS_ATTR_LABEL (c, "mix", 0, "Filter / Synth");
    CLASS_ATTR_CATEGORY (c, "mix", 0, "Sound");
    CLASS_ATTR_ORDER (c, "mix", 0, "1");

    CLASS_ATTR_DOUBLE (c, "residual", 0, t_sillage, residual);
    CLASS_ATTR_ACCESSORS (c, "residual", nullptr, set_render_attr);
    CLASS_ATTR_LABEL (c, "residual", 0, "Residual");
    CLASS_ATTR_CATEGORY (c, "residual", 0, "Sound");
    CLASS_ATTR_ORDER (c, "residual", 0, "2");

    CLASS_ATTR_DOUBLE (c, "bandwidth", 0, t_sillage, bandwidth);
    CLASS_ATTR_ACCESSORS (c, "bandwidth", nullptr, set_render_attr);
    CLASS_ATTR_LABEL (c, "bandwidth", 0, "Bandwidth (Hz)");
    CLASS_ATTR_CATEGORY (c, "bandwidth", 0, "Sound");
    CLASS_ATTR_ORDER (c, "bandwidth", 0, "3");

    CLASS_ATTR_DOUBLE (c, "contrast", 0, t_sillage, contrast);
    CLASS_ATTR_ACCESSORS (c, "contrast", nullptr, set_realtime_attr);
    CLASS_ATTR_LABEL (c, "contrast", 0, "Contrast");
    CLASS_ATTR_CATEGORY (c, "contrast", 0, "Sound");
    CLASS_ATTR_ORDER (c, "contrast", 0, "4");

    CLASS_ATTR_DOUBLE (c, "width", 0, t_sillage, width);
    CLASS_ATTR_ACCESSORS (c, "width", nullptr, set_realtime_attr);
    CLASS_ATTR_LABEL (c, "width", 0, "Width");
    CLASS_ATTR_CATEGORY (c, "width", 0, "Sound");
    CLASS_ATTR_ORDER (c, "width", 0, "5");

    CLASS_ATTR_LONG (c, "loop", 0, t_sillage, loop);
    CLASS_ATTR_ACCESSORS (c, "loop", nullptr, set_render_attr);
    CLASS_ATTR_STYLE_LABEL (c, "loop", 0, "onoff", "Loop");
    CLASS_ATTR_CATEGORY (c, "loop", 0, "Sound");
    CLASS_ATTR_ORDER (c, "loop", 0, "6");

    CLASS_ATTR_LONG (c, "sustain", 0, t_sillage, sustain);
    CLASS_ATTR_ACCESSORS (c, "sustain", nullptr, set_render_attr);
    CLASS_ATTR_STYLE_LABEL (c, "sustain", 0, "onoff", "Sustain");
    CLASS_ATTR_CATEGORY (c, "sustain", 0, "Sound");
    CLASS_ATTR_ORDER (c, "sustain", 0, "7");

    // Play
    CLASS_ATTR_DOUBLE (c, "attack", 0, t_sillage, attack);
    CLASS_ATTR_ACCESSORS (c, "attack", nullptr, set_realtime_attr);
    CLASS_ATTR_LABEL (c, "attack", 0, "Attack (s)");
    CLASS_ATTR_CATEGORY (c, "attack", 0, "Play");
    CLASS_ATTR_ORDER (c, "attack", 0, "1");

    CLASS_ATTR_DOUBLE (c, "release", 0, t_sillage, release);
    CLASS_ATTR_ACCESSORS (c, "release", nullptr, set_realtime_attr);
    CLASS_ATTR_LABEL (c, "release", 0, "Release (s)");
    CLASS_ATTR_CATEGORY (c, "release", 0, "Play");
    CLASS_ATTR_ORDER (c, "release", 0, "2");

    CLASS_ATTR_DOUBLE (c, "gain", 0, t_sillage, gain);
    CLASS_ATTR_ACCESSORS (c, "gain", nullptr, set_realtime_attr);
    CLASS_ATTR_LABEL (c, "gain", 0, "Volume (dB)");
    CLASS_ATTR_CATEGORY (c, "gain", 0, "Play");
    CLASS_ATTR_ORDER (c, "gain", 0, "3");

    CLASS_ATTR_LONG (c, "autoroot", 0, t_sillage, autoroot);
    CLASS_ATTR_ACCESSORS (c, "autoroot", nullptr, set_realtime_attr);
    CLASS_ATTR_STYLE_LABEL (c, "autoroot", 0, "onoff", "Auto root");
    CLASS_ATTR_CATEGORY (c, "autoroot", 0, "Play");
    CLASS_ATTR_ORDER (c, "autoroot", 0, "4");

    CLASS_ATTR_DOUBLE (c, "root", 0, t_sillage, root);
    CLASS_ATTR_ACCESSORS (c, "root", nullptr, set_realtime_attr);
    CLASS_ATTR_LABEL (c, "root", 0, "Root note (MIDI)");
    CLASS_ATTR_CATEGORY (c, "root", 0, "Play");
    CLASS_ATTR_ORDER (c, "root", 0, "5");

    class_dspinit (c);
    class_register (CLASS_BOX, c);
    sillage_class = c;
}
