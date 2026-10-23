#include "FrontendMetrics.h"
#include <array>
#include <cstdio>
#include <cstring>

int main()
{
    unsigned bad = 0;
    const auto strip = FrontendRules::stripFrame({160, 16}, {320, 36});
    if (!strip || strip->cx != 32 || strip->cy != 36 ||
        FrontendRules::stripFrame({160, 16}, {319, 36}))
        ++bad;
    const RECT anchor{7, 239, 633, 399}, hd{114, 537, 1804, 897};
    const auto map = FrontendRules::calibrate(anchor, hd);
    if (!map)
        ++bad;
    else
    {
        const auto row = FrontendRules::bitmapCell(*map, {291, 195, 324, 232}, {72, 72});
        std::printf("observed row=%ld,%ld,%ld,%ld\n", row.left, row.top, row.right, row.bottom);
        // Integer native layout rounds independent anchors; allow its one-pixel
        // quantization while requiring the observed host row and image extent.
        if (std::abs(row.left - 889) > 1 || row.top != 443 || row.right - row.left != 72 ||
            row.bottom - row.top != 72)
            ++bad;
        const auto menu = map->rectangle({291, 132, 633, 152});
        std::printf(
            "observed menu=%ld,%ld,%ld,%ld\n", menu.left, menu.top, menu.right, menu.bottom);
        if (menu.left != 880 || menu.right != 1804 || menu.top != 296 || menu.bottom != 341)
            ++bad;
    }
    const auto classic = FrontendRules::calibrate({0, 0, 640, 480}, {0, 0, 640, 480});
    // Observed compressed Physics window: frame is scaled but descriptor rows
    // retain native 640x480 coordinates. Calibrate against the real frame.
    const auto physics = FrontendRules::calibrate({11, 2, 629, 372}, {125, 4, 1793, 836});
    if (!physics)
        ++bad;
    else
    {
        const auto label = physics->rectangle({20, 22, 495, 42});
        const auto input = physics->rectangle({495, 23, 595, 42});
        if (label.left != 149 || label.top != 48 || label.bottom != 93 || input.left != 1431 ||
            input.right != 1701)
            ++bad;
    }
    const RECT expected{291, 195, 327, 231};
    if (!classic)
        ++bad;
    else
    {
        const auto actual = FrontendRules::bitmapCell(*classic, {291, 195, 324, 232}, {36, 36});
        if (!EqualRect(&expected, &actual))
            ++bad;
    }
    if (FrontendRules::pixels(18, 54, 36) != 27 || FrontendRules::pixels(7, 72, 36) != 14 ||
        FrontendRules::calibrate({0, 0, 0, 480}, {0, 0, 1920, 1080}) ||
        FrontendRules::calibrate({0, 0, 640, 480}, {0, 0, 32768, 1080}))
        ++bad;

    // Real 8bpp bottom-up GDI fixture verifies row orientation, byte indices,
    // destination stride padding, palette preservation and unsupported fallback.
    struct Info
    {
        BITMAPINFOHEADER header;
        std::array<RGBQUAD, 256> colors;
    } info{};

    info.header.biSize = sizeof(BITMAPINFOHEADER);
    info.header.biWidth = 2;
    info.header.biHeight = 2;
    info.header.biPlanes = 1;
    info.header.biBitCount = 8;
    info.header.biClrUsed = 256;
    for (unsigned i = 0; i < 256; ++i)
        info.colors[i] = {
            static_cast<BYTE>(i), static_cast<BYTE>(255 - i), static_cast<BYTE>(i / 2), 0};
    void* data = nullptr;
    auto image = CreateDIBSection(
        nullptr, reinterpret_cast<BITMAPINFO*>(&info), DIB_RGB_COLORS, &data, nullptr, 0);
    if (!image || !data)
        ++bad;
    else
    {
        auto pixels = static_cast<BYTE*>(data);
        pixels[0] = 3;
        pixels[1] = 4;
        pixels[4] = 1;
        pixels[5] = 2;
        if (!FrontendMetrics::fitIndexed(image, {6, 4}))
        {
            std::printf("indexed resize failed\n");
            ++bad;
        }
        else
        {
            DIBSECTION result{};
            GetObject(image, sizeof(result), &result);
            std::printf("indexed result=%ldx%ld bpp=%d stride=%ld headerheight=%ld\n",
                result.dsBm.bmWidth, result.dsBm.bmHeight, result.dsBm.bmBitsPixel,
                result.dsBm.bmWidthBytes, result.dsBmih.biHeight);
            const BYTE expectedRows[][6] = {
                {3, 3, 3, 4, 4, 4}, {3, 3, 3, 4, 4, 4}, {1, 1, 1, 2, 2, 2}, {1, 1, 1, 2, 2, 2}};
            if (result.dsBm.bmWidth != 6 || result.dsBm.bmHeight != 4 ||
                result.dsBm.bmBitsPixel != 8 || result.dsBmih.biHeight != 4)
                ++bad;
            for (int y = 0; y < 4; ++y)
                if (std::memcmp(
                        static_cast<BYTE*>(result.dsBm.bmBits) + y * result.dsBm.bmWidthBytes,
                        expectedRows[y], 6))
                {
                    std::printf("row %d differs\n", y);
                    ++bad;
                }
            std::array<RGBQUAD, 256> palette{};
            auto dc = CreateCompatibleDC(nullptr);
            auto old = SelectObject(dc, image);
            if (GetDIBColorTable(dc, 0, 256, palette.data()) != 256 ||
                std::memcmp(palette.data(), info.colors.data(), sizeof(palette)))
            {
                std::printf("palette differs\n");
                ++bad;
            }
            SelectObject(dc, old);
            DeleteDC(dc);
            auto original = image;
            if (FrontendMetrics::fitIndexed(image, {0, 4}) || image != original)
                ++bad;
            if (!FrontendMetrics::fitIndexed(image, {2, 2}))
                ++bad;
            else
            {
                GetObject(image, sizeof(result), &result);
                const auto p = static_cast<BYTE*>(result.dsBm.bmBits);
                if (p[0] != 3 || p[1] != 4 || p[result.dsBm.bmWidthBytes] != 1 ||
                    p[result.dsBm.bmWidthBytes + 1] != 2)
                    ++bad;
            }
        }
        DeleteObject(image);
    }
    auto rgb = CreateBitmap(2, 2, 1, 32, nullptr);
    auto unchanged = rgb;
    if (!rgb || FrontendMetrics::fitIndexed(rgb, {4, 4}) || rgb != unchanged)
        ++bad;
    if (rgb)
        DeleteObject(rgb);
    std::printf(
        "independent layout/image scales and indexed bitmap adaptation: %u failures\n", bad);
    return bad ? 1 : 0;
}
