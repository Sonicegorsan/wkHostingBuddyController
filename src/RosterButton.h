#pragma once
#include <windows.h>

namespace RosterButton
{
    constexpr unsigned id = 0x7b02;
    bool create(BYTE* lobby);
    void destroy();
    bool owns(HWND window);
    bool exists();
    SIZE extent();
    void place(const RECT& cell, bool visible, bool lit, bool enabled);
}
