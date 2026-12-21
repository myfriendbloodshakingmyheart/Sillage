#pragma once

#include <atomic>
#include <map>
#include <string>
#include <vector>

namespace mock
{
    struct Class
    {
        std::string name;
        method mnew, mfree;
        long size;
        std::map<std::string, method> methods;
    };

    struct Buffer
    {
        long frames = 0, channels = 1;
        double sampleRate = 48000.0;
        std::vector<float> data;
        bool dirty = false;
    };

    struct Message
    {
        int outlet;
        std::string selector;
        std::vector<t_atom> args;
    };

    using PerformFn = void (*) (void*, t_object*, double**, long, double**, long, long, long, void*);

    extern std::map<std::string, Buffer> buffers;
    extern Class* lastClass;
    extern PerformFn perform;
    extern void* performObject;

    void pump();
    std::vector<Message> takeMessages();
    void setAttribute (void* x, const std::string& name, long argc, t_atom* argv);
}
