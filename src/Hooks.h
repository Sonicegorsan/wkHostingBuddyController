#pragma once
#include <windows.h>

namespace Hooks
{
    void prepare(DWORD rva, void* replacement, void** original);
    void enable();
    bool disable();
    void abort();
    BYTE* address(DWORD rva);
}
