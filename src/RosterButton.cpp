#include "RosterButton.h"
#include "Hooks.h"
#include "Config.h"
#include "FrontendMetrics.h"
#include <array>
#include <cstring>

namespace
{
    BYTE* button = nullptr;
    HWND window = nullptr;
    int shown = -1;
    SIZE icon{16, 16};
    std::array<HBITMAP, 8> assets{};
    std::array<BYTE*, 15> rendererMethods{};

    template <class T> T& f(BYTE* p, unsigned o)
    {
        return *reinterpret_cast<T*>(p + o);
    }

    HBITMAP bitmap(HDC source, int frame, COLORREF border)
    {
        const int width = icon.cx, height = icon.cy, stride = (width + 3) & ~3;
        DIBSECTION strip{};
        auto original = GetCurrentObject(source, OBJ_BITMAP);
        std::array<RGBQUAD, 256> palette{};
        if (GetObject(original, sizeof(strip), &strip) != sizeof(strip) ||
            strip.dsBm.bmBitsPixel != 8 || !strip.dsBm.bmBits || strip.dsBm.bmHeight != height ||
            strip.dsBm.bmWidth < (frame + 1) * width ||
            GetDIBColorTable(source, 0, 256, palette.data()) != 256)
            return nullptr;
        auto nearest = [&](COLORREF color) {
            unsigned found = 0;
            long score = 0x7fffffff;
            for (unsigned i = 0; i < 256; ++i)
            {
                const long r = palette[i].rgbRed - GetRValue(color),
                           g = palette[i].rgbGreen - GetGValue(color),
                           b = palette[i].rgbBlue - GetBValue(color);
                const long distance = r * r + g * g + b * b;
                if (distance < score)
                {
                    score = distance;
                    found = i;
                }
            }
            return static_cast<BYTE>(found);
        };
        const auto* data = static_cast<const BYTE*>(strip.dsBm.bmBits);
        auto pixel = [&](int x, int y) {
            const int row = strip.dsBmih.biHeight > 0 ? height - 1 - y : y;
            return data[row * strip.dsBm.bmWidthBytes + frame * width + x];
        };

        // Native 4CF820 copies palette indices directly into an 8bpp surface.
        struct Info
        {
            BITMAPINFOHEADER header;
            std::array<RGBQUAD, 256> colors;
        } info{};

        info.header.biSize = sizeof(BITMAPINFOHEADER);
        info.header.biWidth = width;
        info.header.biHeight = height;
        info.header.biPlanes = 1;
        info.header.biBitCount = 8;
        info.header.biCompression = BI_RGB;
        info.header.biClrUsed = 256;
        info.header.biSizeImage = stride * height;
        info.colors = palette;
        void* bits = nullptr;
        auto image = CreateDIBSection(
            nullptr, reinterpret_cast<BITMAPINFO*>(&info), DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!image)
            return nullptr;
        auto* pixels = static_cast<BYTE*>(bits);
        memset(pixels, nearest(RGB(0, 0, 0)), stride * height);
        auto row = [&](int y) { return pixels + (height - 1 - y) * stride; };
        const auto key = pixel(0, 0);
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
            {
                const auto value = pixel(x, y);
                if (value != key)
                    row(y)[x] = value;
            }
        const auto edge = nearest(border);
        for (int x = 0; x < width; ++x)
        {
            row(0)[x] = edge;
            row(height - 1)[x] = edge;
        }
        for (int y = 0; y < height; ++y)
        {
            row(y)[0] = edge;
            row(y)[width - 1] = edge;
        }
        return image;
    }

    bool makeAssets()
    {
        auto source = static_cast<HBITMAP>(LoadImageA(GetModuleHandle(nullptr),
            MAKEINTRESOURCEA(0x141), IMAGE_BITMAP, 0, 0, LR_CREATEDIBSECTION));
        BITMAP size{};
        const auto cell = FrontendMetrics::stripFrame(source, 0x141);
        if (!cell || !GetObject(source, sizeof(size), &size) || cell->cx > 128 || cell->cy > 128 ||
            size.bmBitsPixel != 8)
        {
            if (source)
                DeleteObject(source);
            return false;
        }
        icon = *cell;
        auto dc = CreateCompatibleDC(nullptr);
        if (!dc)
        {
            DeleteObject(source);
            return false;
        }
        auto old = SelectObject(dc, source);
        const COLORREF colors[] = {
            RGB(128, 128, 128), RGB(255, 255, 0), RGB(192, 160, 0), RGB(80, 80, 80)};
        bool ok = true;
        for (unsigned i = 0; i < assets.size(); ++i)
        {
            assets[i] = bitmap(dc, i / 4, colors[i % 4]);
            ok = ok && assets[i];
        }
        SelectObject(dc, old);
        DeleteDC(dc);
        DeleteObject(source);
        return ok;
    }

    void releaseImage(BYTE* image)
    {
        if (!image)
            return;
        if (auto surface = f<BYTE*>(image, 4))
        {
            // EDX points to the native surface method's result buffer.
            using Release = void(__fastcall*)(BYTE*, DWORD*);
            DWORD result = 0;
            reinterpret_cast<Release>(f<BYTE**>(surface, 0)[6])(surface, &result);
        }
        using Destroy = void*(__thiscall*)(BYTE*, char);
        reinterpret_cast<Destroy>(f<BYTE**>(image, 0)[0])(image, 1);
    }

    bool loadFrames(unsigned state)
    {
        auto slots = f<BYTE**>(button, 0xc4);
        if (!slots || f<BYTE**>(button, 0xc8) - slots != 4)
            return false;
        std::array<BYTE*, 4> images{};
        using Convert = BYTE*(__stdcall*)(HBITMAP);
        auto convert = reinterpret_cast<Convert>(Hooks::address(0xcf820));
        for (unsigned i = 0; i < images.size(); ++i)
        {
            auto copy = static_cast<HBITMAP>(
                CopyImage(assets[state * 4 + i], IMAGE_BITMAP, 0, 0, LR_CREATEDIBSECTION));
            if (copy)
                images[i] = convert(copy);
            // Native conversion consumes the bitmap only on success.
            if (!images[i])
            {
                if (copy)
                    DeleteObject(copy);
                for (auto image : images)
                    releaseImage(image);
                return false;
            }
        }
        // Commit a complete set, so failed conversion leaves the old lamp intact.
        for (unsigned i = 0; i < images.size(); ++i)
        {
            if (f<DWORD>(button, 0x568 + 4 * i))
                releaseImage(slots[i]);
            slots[i] = images[i];
            f<DWORD>(button, 0x568 + 4 * i) = 1;
        }
        SetWindowPos(
            window, nullptr, 0, 0, icon.cx, icon.cy, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        auto renderer = button + 0x54;
        using Refresh = void(__thiscall*)(BYTE*);
        reinterpret_cast<Refresh>(f<BYTE**>(renderer, 0)[8])(renderer);
        // 4CF680: EAX image, button on stack, RET 4. Refresh native border cache.
        auto image = images[0];
        auto fn = Hooks::address(0xcf680);
        __asm__ volatile("push %[obj]; call *%[fn]"
            : "+a"(image)
            : [obj] "r"(button), [fn] "r"(fn)
            : "ecx", "edx", "memory", "cc");
        f<int>(button, 0xdc) = 0;
        f<int>(button, 0xe0) = 0;
        InvalidateRect(window, nullptr, FALSE);
        return true;
    }

    void __fastcall restoreFrames(BYTE* renderer)
    {
        if (button && renderer == button + 0x54 && shown >= 0 && !loadFrames(shown))
            shown = -1;
    }

    bool bindMemoryReload()
    {
        auto native = f<BYTE**>(button, 0x54);
        if (native[12] != Hooks::address(0xcf9e0))
            return false;
        // Private renderer vtable: keep its RTTI slot and all 14 native methods,
        // replacing only file/resource reload after graphics recreation.
        memcpy(rendererMethods.data(), native - 1, sizeof(rendererMethods));
        rendererMethods[13] = reinterpret_cast<BYTE*>(&restoreFrames);
        f<BYTE**>(button, 0x54) = rendererMethods.data() + 1;
        return true;
    }
}

bool RosterButton::exists()
{
    return button && IsWindow(window);
}

SIZE RosterButton::extent()
{
    return icon;
}

bool RosterButton::owns(HWND hwnd)
{
    return exists() && hwnd == window;
}

bool RosterButton::create(BYTE* lobby)
{
    destroy();
    if (Config::nativeHostButtons())
        return false;
    if (!makeAssets())
    {
        destroy();
        Config::log("host lamp button assets unavailable; retaining native row icon");
        return false;
    }
    using Allocate = BYTE*(__cdecl*)(unsigned);
    button = reinterpret_cast<Allocate>(Hooks::address(0x1c0ae3))(0x590);
    if (!button)
    {
        destroy();
        return false;
    }
    memset(button, 0, 0x590);
    auto object = button;
    auto ctor = Hooks::address(0xce600);
    __asm__ volatile("call *%[fn]"
        : "+S"(object)
        : [fn] "r"(ctor)
        : "eax", "ecx", "edx", "memory", "cc");
    using Create = int(__thiscall*)(
        BYTE*, DWORD, const char*, const char*, DWORD, int, int, int, int, HWND, HMENU, void*);
    // Same native MFC creation/binding used by the scheme selector, but hidden
    // until frames/geometry are complete. Root sibling over the host icon only.
    const bool created =
        reinterpret_cast<Create>(Hooks::address(0x1c5035))(button, 0, nullptr, "", WS_CHILD, 0, 0,
            icon.cx, icon.cy, f<HWND>(lobby, 0x20), reinterpret_cast<HMENU>(id), nullptr) != 0;
    window = f<HWND>(button, 0x20);
    if (!created || !IsWindow(window))
    {
        destroy();
        return false;
    }
    if (!SendMessage(window, 0xbfff, 0, reinterpret_cast<LPARAM>(lobby + 0x74)))
    {
        destroy();
        return false;
    }
    // 4CEE70: EAX opaque=0, object/four resource IDs stack, RET 20. Initializes
    // private four-frame vector with null slots; memory bitmaps then populate it.
    auto init = Hooks::address(0xcee70);
    unsigned opaque = 0;
    __asm__ volatile("push $0; push $0; push $0; push $0; push %[obj]; call *%[fn]"
        : "+a"(opaque)
        : [obj] "r"(button), [fn] "r"(init)
        : "ecx", "edx", "memory", "cc");
    if (!loadFrames(0) || !bindMemoryReload())
    {
        destroy();
        return false;
    }
    f<DWORD>(button, 0xe4) = 0;
    shown = 0;
    Config::log("native host lamp button created HWND=%p object=%p size=%ldx%ld", window, button,
        icon.cx, icon.cy);
    return true;
}

void RosterButton::destroy()
{
    if (window && IsWindow(window))
        DestroyWindow(window);
    window = nullptr;
    if (button)
    {
        using Destroy = void*(__thiscall*)(BYTE*, char);
        reinterpret_cast<Destroy>(Hooks::address(0xce670))(button, 1);
        button = nullptr;
    }
    shown = -1;
    for (auto& image : assets)
    {
        if (image)
            DeleteObject(image);
        image = nullptr;
    }
}

void RosterButton::place(const RECT& cell, bool visible, bool lit, bool enabled)
{
    if (!exists())
        return;
    if (!visible)
    {
        if (GetWindowLongPtr(window, GWL_STYLE) & WS_VISIBLE)
            ShowWindow(window, SW_HIDE);
        return;
    }
    const int wanted = lit ? 1 : 0;
    if (shown != wanted)
    {
        // Every interaction frame shares the CONFIRMED lamp body. Hover/press
        // change border only; they must not pretend that HB has armed the game.
        if (loadFrames(wanted))
            shown = wanted;
    }
    f<DWORD>(button, 0xe4) = 0;
    f<int>(button, 0x584) = enabled ? 1 : 0;
    EnableWindow(window, enabled);
    RECT previous{};
    GetWindowRect(window, &previous);
    MapWindowPoints(nullptr, GetParent(window), reinterpret_cast<POINT*>(&previous), 2);
    if (!EqualRect(&previous, &cell))
        SetWindowPos(window, HWND_TOP, cell.left, cell.top, cell.right - cell.left,
            cell.bottom - cell.top, SWP_NOACTIVATE);
    if (!(GetWindowLongPtr(window, GWL_STYLE) & WS_VISIBLE))
        ShowWindow(window, SW_SHOW);
}
