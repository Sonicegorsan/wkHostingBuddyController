#pragma once
#include <windows.h>

namespace AgainButton
{
    constexpr unsigned id = 0x7b03;
    constexpr unsigned startId = 0x7b06;
    bool create(BYTE* parent);
    void destroy();
    bool owns(HWND window);
    bool ownsStart(HWND window);
    bool hasStart();
    void place(bool visible, bool enabled);
    void placeStart(bool visible, bool armed, bool enabled);
    bool confirmNewMatch();
}
