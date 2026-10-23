#pragma once
#include "FrontendRules.h"

namespace FrontendMetrics
{
    std::optional<FrontendRules::Layout> layout(HWND parent, unsigned resource, unsigned anchor);
    POINT imageOffset(HWND window, SIZE original, POINT offset);
    std::optional<SIZE> stripFrame(HBITMAP image, unsigned resource);
    // Caller owns the bitmap. On failure the original is preserved.
    bool fitIndexed(HBITMAP& image, SIZE target);
}
