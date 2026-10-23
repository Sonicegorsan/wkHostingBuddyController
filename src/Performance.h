#pragma once
#include "Config.h"
#include <windows.h>

// Log UI operations that exceed 8 ms.
class PerformanceSpan
{
    const char* name;
    LARGE_INTEGER start{};
    bool running = false;

  public:
    explicit PerformanceSpan(const char* label) : name(label)
    {
        running = QueryPerformanceCounter(&start) != 0;
    }

    ~PerformanceSpan()
    {
        LARGE_INTEGER end{}, frequency{};
        if (!running || !QueryPerformanceCounter(&end) || !QueryPerformanceFrequency(&frequency) ||
            frequency.QuadPart <= 0)
            return;
        const double ms = 1000.0 * (end.QuadPart - start.QuadPart) / frequency.QuadPart;
        if (ms >= 8.0)
            Config::log("slow UI operation=%s elapsed_ms=%.3f", name, ms);
    }
};
