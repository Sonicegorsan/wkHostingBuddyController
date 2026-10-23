#pragma once
#include <cstdint>
#include <cstring>

namespace MapPreview
{
    // Native 43E190: EAX=subtype, ECX=canvas, seed/cavern on stack, RET 8.
    inline void generate(
        unsigned char* canvas, unsigned subtype, unsigned seed, unsigned cavern, void* target)
    {
        __asm__ volatile("mov %[fn], %%edx; push %[cavern]; push %[seed]; call *%%edx"
            : "+a"(subtype), "+c"(canvas)
            : [cavern] "r"(cavern), [seed] "r"(seed), [fn] "m"(target)
            : "edx", "memory", "cc");
    }

    inline void initialize(unsigned char* state, unsigned seed, void* target)
    {
        __asm__ volatile("push %2; call *%1"
            : "+D"(state)
            : "r"(target), "r"(seed)
            : "eax", "ecx", "edx", "memory", "cc");
    }

    inline uint32_t read(const unsigned char* object, unsigned offset)
    {
        uint32_t value;
        std::memcpy(&value, object + offset, sizeof(value));
        return value;
    }

    template <class Seed> bool prepareClick(unsigned char* object, Seed initialize)
    {
        // Native init can load a complete cached DIB without setting 10C. In that
        // state 47FD30 reloads the same cache on the first explicit generation.
        if (read(object, 0x10c) || read(object, 0x128) != 120 || read(object, 0x12c) != 44 ||
            !read(object, 0x144) || !read(object, 0x148))
            return false;
        // Match 4805A0's seed/history initialization, including constrained seed
        // ranges. Merely setting 10C would break Shift+click back to the loaded map.
        initialize(object + 0x118, read(object, 0x138));
        const uint32_t ready = 1;
        std::memcpy(object + 0x10c, &ready, sizeof(ready));
        return true;
    }

    inline uint32_t pixels(const unsigned char* object)
    {
        if (read(object, 0x128) != 120 || read(object, 0x12c) != 44 || !read(object, 0x148))
            return 0;
        const auto data =
            reinterpret_cast<const unsigned char*>(static_cast<uintptr_t>(read(object, 0x148)));
        uint32_t hash = 2166136261u;
        for (unsigned i = 0; i < 120 * 44; ++i)
            hash = (hash ^ data[i]) * 16777619u;
        return hash;
    }
}
