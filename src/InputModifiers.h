#pragma once
#include <windows.h>

namespace InputModifiers
{
    // Native numeric mouse handlers 4DF400/4DF560/4DF680 test flags &4 (MK_SHIFT).
    inline bool fine(UINT flags)
    {
        return (flags & MK_SHIFT) != 0;
    }
}
