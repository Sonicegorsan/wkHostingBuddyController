#include "../src/RosterButton.cpp"
#include <cstdio>

namespace Fixture
{
    unsigned bad = 0, conversions = 0, alive = 0, releases = 0, refreshes = 0, borders = 0;
    unsigned failAt = 0, lastBody = 0;
    std::array<BYTE, 0x590> object{};
    std::array<BYTE*, 4> slots{};
    std::array<void*, 15> rendererMethods{};
    std::array<void*, 7> surfaceMethods{};
    std::array<void*, 1> imageMethods{};

    struct Surface
    {
        void** methods = surfaceMethods.data();
        bool released = false;
    };

    struct Image
    {
        void** methods = imageMethods.data();
        Surface* surface = new Surface;
    };

    void check(bool condition, unsigned line)
    {
        if (!condition)
        {
            std::printf("failed line %u\n", line);
            ++bad;
        }
    }

#define check(condition) check((condition), __LINE__)

    void __fastcall release(Surface* surface, DWORD* result)
    {
        check(!surface->released);
        surface->released = true;
        *result = 0;
        ++releases;
    }

    void* __thiscall destroyImage(Image* image, char deleting)
    {
        check(deleting == 1 && image->surface->released);
        delete image->surface;
        delete image;
        --alive;
        return nullptr;
    }

    BYTE* __stdcall convert(HBITMAP bitmap)
    {
        DIBSECTION info{};
        check(GetObject(bitmap, sizeof(info), &info) == sizeof(info));
        check(info.dsBm.bmBitsPixel == 8 && info.dsBmih.biHeight == icon.cy);
        check(info.dsBm.bmWidth == icon.cx && info.dsBm.bmHeight == icon.cy);
        lastBody = static_cast<BYTE*>(info.dsBm.bmBits)[(icon.cy - 2) * 8 + 1];
        ++conversions;
        if (failAt == conversions)
            return nullptr;
        check(DeleteObject(bitmap) != 0);
        ++alive;
        return reinterpret_cast<BYTE*>(new Image);
    }

    void __thiscall refresh(BYTE* renderer)
    {
        check(renderer == object.data() + 0x54);
        ++refreshes;
    }

    void __thiscall nativeReload(BYTE*)
    {
        check(false);
    }

    void __attribute__((regparm(1), stdcall)) border(BYTE* image, BYTE* control)
    {
        check(image == slots[0] && control == object.data());
        ++borders;
    }

    void* __thiscall destroyButton(BYTE* control, char deleting)
    {
        check(control == object.data() && deleting == 1);
        for (unsigned i = 0; i < slots.size(); ++i)
        {
            if (f<DWORD>(control, 0x568 + 4 * i))
                releaseImage(slots[i]);
            slots[i] = nullptr;
        }
        return nullptr;
    }
}

namespace Hooks
{
    BYTE* address(DWORD rva)
    {
        if (rva == 0xcf820)
            return reinterpret_cast<BYTE*>(&Fixture::convert);
        if (rva == 0xcf680)
            return reinterpret_cast<BYTE*>(&Fixture::border);
        if (rva == 0xce670)
            return reinterpret_cast<BYTE*>(&Fixture::destroyButton);
        if (rva == 0xcf9e0)
            return reinterpret_cast<BYTE*>(&Fixture::nativeReload);
        Fixture::check(false);
        return nullptr;
    }
}

namespace FrontendMetrics
{
    std::optional<SIZE> stripFrame(HBITMAP, unsigned)
    {
        return {};
    }
}

int main()
{
    using Fixture::check;

    // A non-square bottom-up strip exercises frame offsets and row padding.
    struct Info
    {
        BITMAPINFOHEADER header;
        std::array<RGBQUAD, 256> palette;
    } info{};

    info.header.biSize = sizeof(BITMAPINFOHEADER);
    info.header.biWidth = 10;
    info.header.biHeight = 4;
    info.header.biPlanes = 1;
    info.header.biBitCount = 8;
    info.header.biClrUsed = 256;
    info.palette[1] = {128, 128, 128, 0};
    info.palette[2] = {0, 255, 255, 0};
    info.palette[3] = {0, 160, 192, 0};
    info.palette[4] = {80, 80, 80, 0};
    for (unsigned i = 5; i < 256; ++i)
        info.palette[i] = {static_cast<BYTE>(i), 0, 255, 0};
    const COLORREF colors[] = {
        RGB(128, 128, 128), RGB(255, 255, 0), RGB(192, 160, 0), RGB(80, 80, 80)};
    icon = {5, 4};
    window = CreateWindowExA(
        0, "STATIC", "", WS_POPUP, 0, 0, 5, 4, nullptr, nullptr, GetModuleHandle(nullptr), nullptr);
    check(window != nullptr);
    auto dc = CreateCompatibleDC(nullptr);
    {
        void* bits = nullptr;
        auto source = CreateDIBSection(
            nullptr, reinterpret_cast<BITMAPINFO*>(&info), DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!source)
            return 1;
        auto previous = SelectObject(dc, source);
        auto pixels = static_cast<BYTE*>(bits);
        memset(pixels, 9, 12 * 4);
        for (unsigned frame = 0; frame < 2; ++frame)
            for (int y = 1; y < 3; ++y)
                for (int x = 1; x < 4; ++x)
                    pixels[(3 - y) * 12 + frame * 5 + x] =
                        static_cast<BYTE>(20 + 10 * frame + y * 3 + x);
        // Interior transparent pixels become black, independently of the frame.
        pixels[2 * 12 + 2] = 9;
        for (unsigned i = 0; i < 8; ++i)
        {
            auto image = bitmap(dc, i / 4, colors[i % 4]);
            if (!image)
                return 1;
            DIBSECTION result{};
            check(GetObject(image, sizeof(result), &result) == sizeof(result));
            check(result.dsBm.bmWidthBytes == 8 && result.dsBmih.biHeight == 4);
            const auto data = static_cast<const BYTE*>(result.dsBm.bmBits);
            for (int y = 0; y < 4; ++y)
                for (int x = 0; x < 5; ++x)
                {
                    BYTE expected = static_cast<BYTE>(20 + 10 * (i / 4) + y * 3 + x);
                    if (i < 4 && y == 1 && x == 2)
                        expected = 0;
                    if (x == 0 || x == 4 || y == 0 || y == 3)
                        expected = static_cast<BYTE>(i % 4 + 1);
                    check(data[(3 - y) * 8 + x] == expected);
                }
            SelectObject(dc, image);
            std::array<RGBQUAD, 256> palette{};
            check(GetDIBColorTable(dc, 0, 256, palette.data()) == 256);
            check(memcmp(palette.data(), info.palette.data(), sizeof(palette)) == 0);
            SelectObject(dc, source);
            assets[i] = image;
        }
        SelectObject(dc, previous);
        DeleteObject(source);
    }
    check(bitmap(dc, 0, colors[0]) == nullptr);
    Fixture::rendererMethods[9] = reinterpret_cast<void*>(&Fixture::refresh);
    Fixture::rendererMethods[13] = reinterpret_cast<void*>(&Fixture::nativeReload);
    Fixture::surfaceMethods[6] = reinterpret_cast<void*>(&Fixture::release);
    Fixture::imageMethods[0] = reinterpret_cast<void*>(&Fixture::destroyImage);
    button = Fixture::object.data();
    f<BYTE**>(button, 0xc4) = Fixture::slots.data();
    f<BYTE**>(button, 0xc8) = Fixture::slots.data() + 4;
    f<void**>(button, 0x54) = Fixture::rendererMethods.data() + 1;
    check(loadFrames(0) && Fixture::alive == 4);
    check(bindMemoryReload());
    check(f<void**>(button, 0x54) != Fixture::rendererMethods.data() + 1);
    check(Fixture::rendererMethods[13] == reinterpret_cast<void*>(&Fixture::nativeReload));
    const DWORD withAssets = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    for (unsigned step = 0; step < 30; ++step)
    {
        const auto previous = Fixture::slots;
        const unsigned oldRefreshes = Fixture::refreshes;
        // Fail on the first or third conversion to test untouched and partial work.
        Fixture::failAt = Fixture::conversions + (step % 3 == 0 ? 1 : 3);
        check(!loadFrames(step % 2));
        check(Fixture::slots == previous && Fixture::alive == 4);
        check(Fixture::refreshes == oldRefreshes);
        Fixture::failAt = 0;
        check(loadFrames(step % 2) && Fixture::alive == 4);
        check(Fixture::refreshes == oldRefreshes + 1);
        check(GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS) == withAssets);
    }
    // Exercise the actual replacement callback with the confirmed lit state.
    using Reload = void(__thiscall*)(BYTE*);
    auto reload = reinterpret_cast<Reload>(f<BYTE**>(button, 0x54)[12]);
    shown = 1;
    reload(button + 0x54);
    check(shown == 1 && Fixture::lastBody == 34 && Fixture::alive == 4);
    Fixture::failAt = Fixture::conversions + 2;
    reload(button + 0x54);
    check(shown == -1 && Fixture::alive == 4);
    Fixture::failAt = 0;
    shown = 0;
    reload(button + 0x54);
    check(shown == 0 && Fixture::lastBody == 24 && Fixture::alive == 4);
    check(Fixture::refreshes == Fixture::borders);
    const unsigned conversions = Fixture::conversions;
    f<BYTE**>(button, 0xc8) = Fixture::slots.data() + 3;
    check(!loadFrames(0) && Fixture::conversions == conversions);
    RosterButton::destroy();
    RosterButton::destroy();
    check(Fixture::alive == 0 && !button && !window);
    for (auto image : assets)
        check(image == nullptr);
    check(GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS) == withAssets - 8);
    DeleteDC(dc);
    std::printf("memory lamp: %u conversions, %u releases, %u failures\n", Fixture::conversions,
        Fixture::releases, Fixture::bad);
    return Fixture::bad ? 1 : 0;
}
