#pragma once
#include <array>
#include <algorithm>
#include <optional>

namespace Selection
{
    // Native table contains an ascending run and its first value repeated at end.
    using Presets = std::array<int, 9>;

    inline std::optional<int> step(int current, const int* presets, size_t count, int minimum,
        int maximum, int direction, bool fine, bool wrap)
    {
        if (current < minimum || current > maximum || direction == 0)
            return std::nullopt;
        if (fine)
        {
            const int next = current + (direction > 0 ? 1 : -1);
            if (next > maximum)
                return wrap ? minimum : maximum;
            if (next < minimum)
                return wrap ? maximum : minimum;
            return next;
        }
        if (!presets || count < 3 || presets[0] < minimum || presets[count - 1] != presets[0])
            return std::nullopt;
        for (size_t i = 1; i < count - 1; i++)
            if (presets[i] <= presets[i - 1] || presets[i] > maximum)
                return std::nullopt;
        if (direction > 0)
        {
            const auto next = std::upper_bound(presets, presets + count - 1, current);
            return next == presets + count - 1 ? (wrap ? presets[0] : current) : *next;
        }
        const auto next = std::lower_bound(presets, presets + count - 1, current);
        return next == presets ? (wrap ? presets[count - 2] : current) : *std::prev(next);
    }

    inline std::optional<int> step(
        int current, const Presets& presets, int direction, bool fine, bool wrap)
    {
        return step(current, presets.data(), presets.size(), -1, 127, direction, fine, wrap);
    }
}
