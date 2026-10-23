#pragma once
#include "Hooks.h"

namespace UiFeedback
{
    inline void play(void* sample)
    {
        if (!sample)
            return;
        DWORD result = 0;
        auto output = &result;
        auto target = Hooks::address(0x1996e0);
        // Audited usercall: result storage EDI, sample/flags stack, RET 8.
        // Callee preserves EBP/EBX/ESI/EDI, including its DirectSound branch.
        __asm__ volatile("push $0; push %2; call *%1"
            : "+D"(output)
            : "r"(target), "r"(sample)
            : "eax", "ecx", "edx", "memory", "cc");
    }

    inline void click(bool right)
    {
        // Same samples as native cycle handlers 4D0730/4D0960.
        auto table = *reinterpret_cast<void***>(Hooks::address(0x2ac748));
        if (table)
            play(table[right ? 0x17 : 0x26]);
    }

    inline void sample(unsigned index)
    {
        auto table = *reinterpret_cast<void***>(Hooks::address(0x2ac748));
        if (table)
            play(table[index]);
    }

    inline void randomMap()
    {
        // 4481B0 plays table byte offset 11C before generating the next landscape.
        auto table = *reinterpret_cast<void***>(Hooks::address(0x2ac748));
        if (table)
            play(table[0x47]);
    }

    inline void mapGenerated()
    {
        // 449770 plays E0h (sample 38) after generating the thumbnail preview.
        auto table = *reinterpret_cast<void***>(Hooks::address(0x2ac748));
        if (table)
            play(table[0x38]);
    }
}
