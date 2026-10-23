#pragma once
#include <windows.h>
#include <array>
#include <algorithm>

namespace PopupClip
{
    struct Fragments
    {
        std::array<RECT, 4> rects{};
        unsigned count = 0;
    };

    inline Fragments subtract(RECT bounds, RECT cover)
    {
        Fragments result;
        const auto add = [&](RECT r) {
            if (r.left < r.right && r.top < r.bottom)
                result.rects[result.count++] = r;
        };
        const RECT intersection{std::max(bounds.left, cover.left), std::max(bounds.top, cover.top),
            std::min(bounds.right, cover.right), std::min(bounds.bottom, cover.bottom)};
        if (intersection.left >= intersection.right || intersection.top >= intersection.bottom)
        {
            add(bounds);
            return result;
        }
        add({bounds.left, bounds.top, bounds.right, intersection.top});
        add({bounds.left, intersection.bottom, bounds.right, bounds.bottom});
        add({bounds.left, intersection.top, intersection.left, intersection.bottom});
        add({intersection.right, intersection.top, bounds.right, intersection.bottom});
        return result;
    }
}
