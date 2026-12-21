// Minimal stand-in for the parts of the Max API used by sillage~, so that the
// external can be driven by a test program without Max (development tool).

#include "ext.h"
#include "ext_obex.h"
#include "ext_buffer.h"
#include "z_dsp.h"
#include "MaxMock.h"

#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <string>

namespace mock
{
    std::map<std::string, Buffer> buffers;
    std::vector<Message> messages;
    std::mutex messageLock;
    Class* lastClass = nullptr;
    PerformFn perform = nullptr;
    void* performObject = nullptr;

    struct Attr    { std::string name; long offset; method setter = nullptr; };
    struct Qelem   { void* obj; method fn; std::atomic<bool> set { false }; };
    struct Clock   { void* obj; method fn; bool armed = false; std::chrono::steady_clock::time_point due; };
    struct Ref     { void* owner; t_symbol* name; };
    struct Deferred { void* obj; method fn; };
    struct Outlet  { int index; };

    std::map<std::string, Attr*> attrs;
    std::vector<Qelem*> qelems;
    std::vector<Clock*> clocks;
    std::vector<Deferred> deferred;
    std::mutex qelemLock;
    int outletCount = 0;

    void pump()
    {
        for (int round = 0; round < 3; ++round)
        {
            auto pending = std::move (deferred);
            deferred.clear();
            for (auto& d : pending)
                ((void (*) (void*, t_symbol*, short, t_atom*)) d.fn) (d.obj, nullptr, 0, nullptr);

            std::vector<Qelem*> ready;
            {
                const std::lock_guard<std::mutex> lock (qelemLock);
                for (auto* q : qelems)
                    if (q->set.exchange (false)) ready.push_back (q);
            }
            for (auto* q : ready)
                ((void (*) (void*)) q->fn) (q->obj);

            const auto now = std::chrono::steady_clock::now();
            for (auto* c : std::vector<Clock*> (clocks))
                if (c->armed && c->due <= now)
                {
                    c->armed = false;
                    ((void (*) (void*)) c->fn) (c->obj);
                }
        }
    }

    std::vector<Message> takeMessages()
    {
        const std::lock_guard<std::mutex> lock (messageLock);
        auto out = std::move (messages);
        messages.clear();
        return out;
    }
}

using namespace mock;

//== Symbols and atoms =========================================================
t_symbol* gensym (const char* s)
{
    static std::map<std::string, t_symbol*> table;
    static std::mutex lock;
    const std::lock_guard<std::mutex> l (lock);
    auto& entry = table[s];
    if (entry == nullptr)
    {
        entry = new t_symbol();
        entry->s_name = strdup (s);
    }
    return entry;
}
t_symbol* gensym_tr (const char* s) { return gensym (s); }
char* str_tr (const char* s) { return (char*) s; }

t_atom_float atom_getfloat (const t_atom* a)
{
    return a->a_type == A_FLOAT ? a->a_w.w_float : a->a_type == A_LONG ? (t_atom_float) a->a_w.w_long : 0.0;
}
t_atom_long atom_getlong (const t_atom* a)
{
    return a->a_type == A_LONG ? a->a_w.w_long : a->a_type == A_FLOAT ? (t_atom_long) a->a_w.w_float : 0;
}
t_symbol* atom_getsym (const t_atom* a) { return a->a_type == A_SYM ? a->a_w.w_sym : gensym (""); }
long atom_gettype (const t_atom* a) { return a->a_type; }
t_max_err atom_setfloat (t_atom* a, double b)      { a->a_type = A_FLOAT; a->a_w.w_float = b; return 0; }
t_max_err atom_setlong (t_atom* a, t_atom_long b)  { a->a_type = A_LONG; a->a_w.w_long = b; return 0; }
t_max_err atom_setsym (t_atom* a, t_symbol* b)     { a->a_type = A_SYM; a->a_w.w_sym = b; return 0; }

//== Classes, objects, attributes ==============================================
t_class* class_new (const char* name, const method mnew, const method mfree, long size, const method, short, ...)
{
    lastClass = new Class { name, mnew, mfree, size, {} };
    return (t_class*) lastClass;
}

t_max_err class_addmethod (t_class* c, const method m, const char* name, ...)
{
    ((Class*) c)->methods[name] = m;
    return 0;
}

t_object* attr_offset_new (const char* name, const t_symbol*, long, const method, const method mset, long offset)
{
    auto* a = new Attr { name, offset, mset };
    attrs[name] = a;
    return (t_object*) a;
}
t_max_err class_addattr (t_class*, t_object*) { return 0; }
void* class_attr_get (t_class*, t_symbol* name) { return attrs.count (name->s_name) ? attrs[name->s_name] : nullptr; }
t_max_err class_attr_addattr_format (t_class*, const char*, const char*, const t_symbol*, long, const char*, ...) { return 0; }
t_max_err class_attr_addattr_parse (t_class*, const char*, const char*, t_symbol*, long, const char*) { return 0; }
void class_dspinit (t_class*) {}
t_max_err class_register (t_symbol*, t_class*) { return 0; }

void* object_alloc (t_class* c) { return calloc (1, (size_t) ((Class*) c)->size); }

void* object_method_imp (void* x, void* s, void* p1, void* p2, void*, void*, void*, void*, void*, void*)
{
    const std::string selector = ((t_symbol*) s)->s_name;
    for (auto& [name, a] : attrs)
        if (a == x)
        {
            if (selector == "getname") return gensym (a->name.c_str());
            if (selector == "setmethod" && std::string (((t_symbol*) p1)->s_name) == "set") a->setter = (method) p2;
            return nullptr;
        }
    if (selector == "dsp_add64")
    {
        performObject = p1;
        perform = (PerformFn) p2;
    }
    return nullptr;
}

long attr_args_offset (short ac, t_atom* av)
{
    for (short i = 0; i < ac; ++i)
        if (av[i].a_type == A_SYM && av[i].a_w.w_sym->s_name[0] == '@') return i;
    return ac;
}

void attr_args_process (void* x, short ac, t_atom* av)
{
    for (short i = (short) attr_args_offset (ac, av); i < ac;)
    {
        const std::string name = av[i].a_w.w_sym->s_name + 1;
        short j = (short) (i + 1);
        while (j < ac && ! (av[j].a_type == A_SYM && av[j].a_w.w_sym->s_name[0] == '@')) ++j;
        setAttribute (x, name, j - i - 1, av + i + 1);
        i = j;
    }
}

namespace mock
{
    void setAttribute (void* x, const std::string& name, long argc, t_atom* argv)
    {
        auto* a = attrs.count (name) ? attrs[name] : nullptr;
        if (a != nullptr && a->setter != nullptr)
            ((t_max_err (*) (void*, void*, long, t_atom*)) a->setter) (x, a, argc, argv);
        else
            std::printf ("mock: unknown attribute %s\n", name.c_str());
    }
}

t_max_err object_free (void* x)
{
    for (auto it = clocks.begin(); it != clocks.end(); ++it)
        if (*it == x) { delete *it; clocks.erase (it); return 0; }
    delete (Ref*) x; // buffer references are the only other objects freed by sillage~
    return 0;
}

void object_error (t_object*, const char* s, ...)
{
    va_list args; va_start (args, s);
    std::printf ("sillage~ error: "); std::vprintf (s, args); std::printf ("\n");
    va_end (args);
}
void object_warn (t_object*, const char* s, ...)
{
    va_list args; va_start (args, s);
    std::printf ("sillage~ warning: "); std::vprintf (s, args); std::printf ("\n");
    va_end (args);
}

//== Outlets, DSP setup, scheduler =============================================
void* outlet_new (void*, const char*) { return new Outlet { outletCount++ }; }

void* outlet_anything (t_outlet* o, t_symbol* s, short ac, t_atom* av)
{
    Message m { ((Outlet*) o)->index, s->s_name, {} };
    for (short i = 0; i < ac; ++i) m.args.push_back (av[i]);
    const std::lock_guard<std::mutex> lock (messageLock);
    messages.push_back (m);
    return nullptr;
}

void z_dsp_setup (t_pxobject*, long) {}
void z_dsp_free (t_pxobject*) {}
float sys_getsr() { return 48000.0f; }

void* qelem_new (void* obj, method fn)
{
    auto* q = new Qelem { obj, fn };
    const std::lock_guard<std::mutex> lock (qelemLock);
    qelems.push_back (q);
    return q;
}
void qelem_set (t_qelem* q) { ((Qelem*) q)->set = true; }
void qelem_free (t_qelem* q)
{
    const std::lock_guard<std::mutex> lock (qelemLock);
    qelems.erase (std::remove (qelems.begin(), qelems.end(), (Qelem*) q), qelems.end());
    delete (Qelem*) q;
}

t_clock* clock_new (void* obj, method fn)
{
    auto* c = new Clock { obj, fn };
    clocks.push_back (c);
    return c;
}
void clock_fdelay (t_clock* c, double ms)
{
    auto* clock = (Clock*) c;
    clock->armed = true;
    clock->due = std::chrono::steady_clock::now() + std::chrono::microseconds ((long long) (ms * 1000.0));
}

void* defer_low (void* ob, method fn, t_symbol*, short, t_atom*)
{
    deferred.push_back ({ ob, fn });
    return nullptr;
}

//== buffer~ ===================================================================
t_buffer_ref* buffer_ref_new (t_object* self, t_symbol* name) { return (t_buffer_ref*) new Ref { self, name }; }
void buffer_ref_set (t_buffer_ref* x, t_symbol* name) { ((Ref*) x)->name = name; }
t_max_err buffer_ref_notify (t_buffer_ref*, t_symbol*, t_symbol*, void*, void*) { return 0; }

t_buffer_obj* buffer_ref_getobject (t_buffer_ref* x)
{
    auto it = buffers.find (((Ref*) x)->name->s_name);
    return it != buffers.end() ? (t_buffer_obj*) &it->second : nullptr;
}
t_atom_long buffer_getchannelcount (t_buffer_obj* b) { return ((Buffer*) b)->channels; }
t_atom_long buffer_getframecount (t_buffer_obj* b)   { return ((Buffer*) b)->frames; }
t_atom_float buffer_getsamplerate (t_buffer_obj* b)  { return ((Buffer*) b)->sampleRate; }
float* buffer_locksamples (t_buffer_obj* b)          { return ((Buffer*) b)->data.data(); }
void buffer_unlocksamples (t_buffer_obj*) {}
t_max_err buffer_setdirty (t_buffer_obj* b)          { ((Buffer*) b)->dirty = true; return 0; }
