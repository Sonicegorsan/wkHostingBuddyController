#pragma once
#include <windows.h>

namespace HostSchemeLayout
{
    bool rectangle(unsigned resource, unsigned id, RECT& rect);
    bool rectangle(HWND parent, unsigned resource, unsigned id, RECT& rect);
    bool apply(HWND parent, RECT& picker);
    void restore(bool leaving = false);
}
