#pragma once
#include <windows.h>
#include <cmath>
#include <optional>

// Layout coordinates and bitmap pixels use different units.
namespace FrontendRules
{
    struct Layout
    {
        RECT source{}, observed{};

        int x(int value) const
        {
            return observed.left +
                   static_cast<int>(
                       std::floor((value - source.left) * double(observed.right - observed.left) /
                                  (source.right - source.left)));
        }

        int y(int value) const
        {
            return observed.top +
                   static_cast<int>(
                       std::floor((value - source.top) * double(observed.bottom - observed.top) /
                                  (source.bottom - source.top)));
        }

        RECT rectangle(const RECT& r) const
        {
            return {x(r.left), y(r.top), x(r.right), y(r.bottom)};
        }
    };

    inline std::optional<Layout> calibrate(const RECT& source, const RECT& observed)
    {
        const long sw = source.right - source.left, sh = source.bottom - source.top;
        const long ow = observed.right - observed.left, oh = observed.bottom - observed.top;
        if (sw <= 0 || sh <= 0 || ow <= 0 || oh <= 0 || ow > 16384 || oh > 16384)
            return {};
        const double sx = double(ow) / sw, sy = double(oh) / sh;
        if (sx < 0.25 || sy < 0.25 || sx > 8 || sy > 8)
            return {};
        return Layout{source, observed};
    }

    inline int pixels(int value, int observed, int original)
    {
        return original > 0 ? static_cast<int>(std::lround(double(value) * observed / original))
                            : value;
    }

    // Optical alignment measured against the native numeric renderer at 2x.
    // Preserve classic offsets; interpolate the correction with bitmap size.
    inline POINT numericOffset(SIZE observed, POINT original, POINT correction)
    {
        return {pixels(original.x, observed.cx, 36) +
                    pixels(correction.x, observed.cx > 36 ? observed.cx - 36 : 0, 36),
            pixels(original.y, observed.cy, 36) +
                pixels(correction.y, observed.cy > 36 ? observed.cy - 36 : 0, 36)};
    }

    inline bool bitmapExtent(SIZE size)
    {
        return size.cx > 0 && size.cy > 0 && size.cx <= 2048 && size.cy <= 2048;
    }

    inline std::optional<SIZE> stripFrame(SIZE original, SIZE loaded)
    {
        if (original.cx <= 0 || original.cy <= 0 || original.cx % original.cy || loaded.cx <= 0 ||
            loaded.cy <= 0)
            return {};
        const int frames = original.cx / original.cy;
        if (frames < 2 || loaded.cx % frames)
            return {};
        const SIZE cell{loaded.cx / frames, loaded.cy};
        return bitmapExtent(cell) ? std::optional<SIZE>(cell) : std::nullopt;
    }

    // Center a native fixed-size bitmap inside its layout cell. Classic layout
    // retains the native template positions.
    inline RECT bitmapCell(const Layout& map, const RECT& cell, SIZE image)
    {
        auto r = map.rectangle(cell);
        if (map.source.right - map.source.left != map.observed.right - map.observed.left)
            r.left += (r.right - r.left - image.cx) / 2;
        if (map.source.bottom - map.source.top != map.observed.bottom - map.observed.top)
            r.top += (r.bottom - r.top - image.cy) / 2;
        r.right = r.left + image.cx;
        r.bottom = r.top + image.cy;
        return r;
    }
}
