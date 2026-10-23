#pragma once
#include "Selection.h"

namespace MapEditorPolicy
{
    inline bool redistribute(unsigned kind, bool mono, unsigned palette, unsigned actualPlacements)
    {
        return (kind == 2 && !mono) || (kind == 3 && palette <= 97 && actualPlacements != 0);
    }

    // Native 4DF080/4DF400/4DF560 cycle through 6AA4F4, including zero.
    // Step in the native 0..300 range, then normalize to what this PNG can place.
    // Clamping the range before stepping would incorrectly wrap a capped count to zero.
    inline std::optional<int> placementStep(
        int actual, int capacity, int direction, bool fine, bool wrap)
    {
        if (capacity < 0 || capacity > 255 || actual > capacity)
            return {};
        constexpr int presets[]{0, 18, 32, 48, 255, 300, 0};
        const auto next =
            Selection::step(actual, presets, std::size(presets), 0, 300, direction, fine, wrap);
        if (!next || std::min(*next, capacity) == actual)
            return {};
        return std::min(*next, capacity);
    }
}
