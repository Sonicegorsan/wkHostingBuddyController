#include "MapForecast.h"
#include <windows.h>
#include <cstdio>
extern "C"
{
    void *hbcMapOriginalGenerateFile = nullptr, *hbcMapOriginalReadFile = nullptr;
    void* hbcMapOriginalGeneratePng = nullptr;
    void hbcMapGenerateFileHook();
    void hbcMapReadFileHook();
    void hbcMapGeneratePngHook();
    const char *hbcAbiInput = "data\\land.dat", *hbcAbiObserved = nullptr;
    unsigned hbcAbiArgs[15]{}, hbcAbiRegisters[7]{}, hbcAbiFlags = 0, hbcAbiReturn = 0,
                                                     hbcAbiLength = 0;
    bool active = false;
    DWORD owner = 0;
    const char* scratch = "Data\\hbc-private-test.tmp";

    __attribute__((force_align_arg_pointer)) const char* hbcMapForecastPath(const char* path)
    {
        const char* result =
            active && GetCurrentThreadId() == owner && MapForecast::landscapePath(path) ? scratch
                                                                                        : path;
        // Deliberately clobber volatile registers/flags as an ordinary C++ helper may.
        __asm__ volatile("xor %%ecx,%%ecx; xor %%edx,%%edx; clc" ::: "ecx", "edx", "cc");
        return result;
    }

    __attribute__((naked)) void generate()
    {
        __asm__ volatile(
            "pushfl; pop _hbcAbiFlags; mov %eax,_hbcAbiRegisters; mov %ecx,_hbcAbiRegisters+4;"
            "mov %edx,_hbcAbiRegisters+8; mov %ebx,_hbcAbiRegisters+12; mov %esi,_hbcAbiRegisters+16;"
            "mov %edi,_hbcAbiRegisters+20; mov %ebp,_hbcAbiRegisters+24;"
            "pushal; lea 36(%esp),%esi; mov $_hbcAbiArgs,%edi; mov $12,%ecx; cld; rep movsl; popal;"
            "mov 8(%esp),%eax; mov %eax,_hbcAbiObserved; mov $17,%eax; ret $48;");
    }

    __attribute__((naked)) void forecastReadStub()
    {
        __asm__ volatile(
            "pushfl; pop _hbcAbiFlags; mov %eax,_hbcAbiObserved; mov %ecx,_hbcAbiRegisters+4;"
            "mov %edx,_hbcAbiRegisters+8; mov %ebx,_hbcAbiRegisters+12; mov %esi,_hbcAbiRegisters+16;"
            "mov %edi,_hbcAbiRegisters+20; mov %ebp,_hbcAbiRegisters+24;"
            "mov 4(%esp),%eax; movl $42,(%eax); mov $17,%eax; ret $4;");
    }

    __attribute__((naked)) void generatePng()
    {
        __asm__ volatile(
            "pushfl; pop _hbcAbiFlags; mov %eax,_hbcAbiRegisters; mov %ecx,_hbcAbiRegisters+4;"
            "mov %edx,_hbcAbiRegisters+8; mov %ebx,_hbcAbiRegisters+12; mov %esi,_hbcAbiRegisters+16;"
            "mov %edi,_hbcAbiRegisters+20; mov %ebp,_hbcAbiRegisters+24;"
            "pushal; lea 36(%esp),%esi; mov $_hbcAbiArgs,%edi; mov $15,%ecx; cld; rep movsl; popal;"
            "mov 8(%esp),%eax; mov %eax,_hbcAbiObserved; mov $17,%eax; ret $60;");
    }
}

void invokeGenerate()
{
    __asm__ volatile(
        "pushal; mov $101,%%eax; mov $102,%%ecx; mov $103,%%edx; mov $104,%%ebx;"
        "mov $105,%%esi; mov $106,%%edi; mov $107,%%ebp;"
        "push $12; push $11; push $10; push $9; push $8; push $7; push $6; push $5; push $4; push $3;"
        "push _hbcAbiInput; push $1; stc; call _hbcMapGenerateFileHook; mov %%eax,_hbcAbiReturn; popal;" ::
            : "memory", "cc");
}

void invokeRead()
{
    __asm__ volatile(
        "pushal; mov $102,%%ecx; mov $103,%%edx; mov $104,%%ebx; mov $105,%%esi;"
        "mov $106,%%edi; mov $107,%%ebp; push $_hbcAbiLength; mov _hbcAbiInput,%%eax; stc;"
        "call _hbcMapReadFileHook; mov %%eax,_hbcAbiReturn; popal;" ::
            : "memory", "cc");
}

void invokePng()
{
    __asm__ volatile("pushal; mov $101,%%eax; mov $102,%%ecx; mov $103,%%edx; mov $104,%%ebx;"
                     "mov $105,%%esi; mov $106,%%edi; mov $107,%%ebp;"
                     "push $15; push $14; push $13; push $12; push $11; push $10; push $9; push $8;"
                     "push $7; push $6; push $5; push $4; push $3; push _hbcAbiInput; push $1; stc;"
                     "call _hbcMapGeneratePngHook; mov %%eax,_hbcAbiReturn; popal;" ::
                         : "memory", "cc");
}

DWORD WINAPI foreign(void*)
{
    invokeGenerate();
    return hbcAbiObserved == hbcAbiInput ? 0 : 1;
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
    owner = GetCurrentThreadId();
    hbcMapOriginalGenerateFile = reinterpret_cast<void*>(generate);
    hbcMapOriginalReadFile = reinterpret_cast<void*>(forecastReadStub);
    hbcMapOriginalGeneratePng = reinterpret_cast<void*>(generatePng);
    for (bool prediction : {false, true})
    {
        active = prediction;
        invokeGenerate();
        check(hbcAbiObserved == (prediction ? scratch : hbcAbiInput),
            "writer redirects only during a private forecast");
        check(hbcAbiReturn == 17 && (hbcAbiFlags & 1),
            "writer return, flags and RET30 stack contract survive helper");
        for (unsigned i = 0; i < 7; ++i)
            check(hbcAbiRegisters[i] == 101 + i, "writer input registers preserved");
        for (unsigned i = 0; i < 12; ++i)
            if (i != 1)
                check(hbcAbiArgs[i] == i + 1, "all non-path generator arguments preserved");
        invokePng();
        check(hbcAbiObserved == (prediction ? scratch : hbcAbiInput),
            "PNG writer uses a private file only during a forecast");
        check(hbcAbiReturn == 17 && (hbcAbiFlags & 1),
            "PNG writer preserves return, flags and RET3C stack contract");
        for (unsigned i = 0; i < 7; ++i)
            check(hbcAbiRegisters[i] == 101 + i, "PNG writer input registers preserved");
        for (unsigned i = 0; i < 15; ++i)
            if (i != 1)
                check(hbcAbiArgs[i] == i + 1, "all fourteen non-path PNG arguments preserved");
        invokeRead();
        check(hbcAbiObserved == (prediction ? scratch : hbcAbiInput),
            "size probe and reader receive the same redirected path");
        check(hbcAbiReturn == 17 && hbcAbiLength == 42 && (hbcAbiFlags & 1),
            "reader return, output argument, flags and RET4 preserved");
        for (unsigned i = 1; i < 7; ++i)
            check(hbcAbiRegisters[i] == 101 + i, "reader non-path registers preserved");
    }
    active = true;
    hbcAbiInput = "data\\current.thm";
    invokeRead();
    check(hbcAbiObserved == hbcAbiInput, "received map path is never redirected");
    hbcAbiInput = "data\\land.dat";
    HANDLE worker = CreateThread(nullptr, 0, foreign, nullptr, 0, nullptr);
    if (worker)
    {
        WaitForSingleObject(worker, 5000);
        DWORD result = 1;
        GetExitCodeThread(worker, &result);
        CloseHandle(worker);
        check(result == 0, "foreign UI/worker threads cannot redirect game files");
    }
    else
        ++bad;
    MapPolicy::State state;
    state.kind = 2;
    check(MapForecast::generated(state), "known generated map can be previewed");
    state.kind = 3;
    check(!MapForecast::generated(state),
        "PNG cannot be silently converted into a generated forecast");
    state.kind = 2;
    state.texture = 300;
    check(!MapForecast::generated(state), "unknown asset index cannot reach the native generator");
    state.texture = 0;
    auto changed = state;
    changed.objectSeed = 1;
    check(!MapForecast::same(state, changed), "placement seed invalidates cached forecast");
    changed = state;
    changed.texture = 1;
    check(!MapForecast::same(state, changed), "landscape texture invalidates cached forecast");
    return bad ? 1 : 0;
}
