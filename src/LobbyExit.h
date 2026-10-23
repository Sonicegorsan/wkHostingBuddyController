#pragma once
#include <windows.h>

namespace LobbyExit
{
    inline bool begin(void* object, void* bound, HWND window, DWORD thread, bool teardown,
        bool& leaving, bool supported)
    {
        if (!bound || object != bound || teardown || leaving || !supported ||
            GetCurrentThreadId() != thread || !IsWindow(window) ||
            *reinterpret_cast<HWND*>(static_cast<BYTE*>(bound) + 0x20) != window)
            return false;
        leaving = true;
        ShowWindow(window, SW_HIDE);
        return true;
    }
}
