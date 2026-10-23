#include "MapPreview.h"
#include <array>
#include <cstdio>
extern "C"
{
    unsigned hbcPreviewSeedCalls = 0;
    unsigned hbcMonoInputs[3]{};

    __attribute__((naked)) void monoNative()
    {
        __asm__ volatile("mov %eax,_hbcMonoInputs; mov 4(%esp),%edx; mov %edx,_hbcMonoInputs+4;"
                         "mov 8(%esp),%edx; mov %edx,_hbcMonoInputs+8; movl $42,(%ecx);"
                         "mov $123,%eax; mov $456,%ecx; mov $789,%edx; ret $8;");
    }

    // Native 447DD0's EDI destination, seed on stack, RET 4 contract. This fixture
    // uses unconstrained seed ranges; the game supplies its own range mapping.
    __attribute__((naked)) void seedNative()
    {
        __asm__ volatile("incl _hbcPreviewSeedCalls; mov 4(%esp),%eax; mov %eax,(%edi);"
                         "movl $0,4(%edi); movl $0,8(%edi); mov $123,%ecx; mov $456,%edx; ret $4;");
    }
}

int main()
{
    unsigned bad = 0;
    auto check = [&](bool yes, const char* name) {
        if (!yes)
        {
            ++bad;
            std::printf("FAILED %s\n", name);
        }
    };
    unsigned canvas = 0;
    MapPreview::generate(reinterpret_cast<unsigned char*>(&canvas), 3, 0x80000001u, 1,
        reinterpret_cast<void*>(monoNative));
    check(canvas == 42 && hbcMonoInputs[0] == 3 && hbcMonoInputs[1] == 0x80000001u &&
              hbcMonoInputs[2] == 1,
        "mono renderer receives canvas in ECX, subtype in EAX and exact seed/cavern stack arguments");
    std::array<unsigned char, 0x150> preview{};
    auto put = [&](unsigned off, uint32_t value) { std::memcpy(preview.data() + off, &value, 4); };
    auto get = [&](unsigned off) { return MapPreview::read(preview.data(), off); };
    const uint32_t loadedSeed = 2571983621u;
    put(0x128, 120);
    put(0x12c, 44);
    put(0x144, 1);
    put(0x148, 1);
    put(0x138, loadedSeed);
    // Reproduce the audited 47FD30 cache branch: without preparation the first
    // generation reloads the cached seed and resets history instead of advancing.
    auto seed = [&](unsigned char* state, unsigned value) {
        MapPreview::initialize(state, value, reinterpret_cast<void*>(seedNative));
    };
    auto click = [&](bool previous) {
        if (!get(0x10c))
        {
            seed(preview.data() + 0x118, loadedSeed);
            put(0x138, loadedSeed);
            put(0x10c, 1);
            return;
        }
        uint64_t rng;
        std::memcpy(&rng, preview.data() + 0x118, 8);
        rng = previous ? 0x5851f42d4c957f2dULL * rng + 0x14057b7ef767814fULL
                       : 0xc097ef87329e28a5ULL * rng - 0x666a4a49deacafebULL;
        std::memcpy(preview.data() + 0x118, &rng, 8);
        put(0x120, get(0x120) + (previous ? -1 : 1));
        put(0x138, static_cast<uint32_t>(rng));
    };
    click(false);
    check(get(0x138) == loadedSeed && get(0x120) == 0,
        "negative control reproduces first-click cache reload");
    put(0x10c, 0);
    put(0x118, 0x963111b0);
    put(0x11c, 0xfbec4367);
    put(0x120, 0);
    check(MapPreview::prepareClick(preview.data(), seed), "already rendered cached DIB prepared");
    check(get(0x118) == loadedSeed && get(0x11c) == 0 && get(0x120) == 0,
        "native seed ABI restores loaded seed and history");
    click(false);
    check(
        get(0x138) != loadedSeed && get(0x120) == 1, "first explicit click generates another seed");
    click(true);
    check(get(0x138) == loadedSeed && get(0x120) == 0,
        "Shift returns to the initially displayed seed");
    const auto calls = hbcPreviewSeedCalls;
    check(!MapPreview::prepareClick(preview.data(), seed) && hbcPreviewSeedCalls == calls,
        "subsequent clicks retain native history");
    for (unsigned field : {0x128u, 0x12cu, 0x144u, 0x148u})
    {
        put(0x10c, 0);
        const auto value = get(field);
        put(field, 0);
        check(!MapPreview::prepareClick(preview.data(), seed) && hbcPreviewSeedCalls == calls,
            "uninitialized bitmap left to native loader");
        put(field, value);
    }
    std::printf("preview cache/history failures=%u\n", bad);
    return bad ? 1 : 0;
}
