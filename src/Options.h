#pragma once
#include <windows.h>

namespace Options
{
    void install();
    void refresh();
    void disable();
    bool owns(void* object);
    // True means handled, including blocked input on a previously enabled control.
    bool input(void* object, UINT flags, int direction, int wheelDelta = 0);
}
