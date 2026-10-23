#include "FrontendMetrics.h"
#include "HostSchemeLayout.h"
#include <array>
#include <cstring>

std::optional<FrontendRules::Layout> FrontendMetrics::layout(
    HWND parent, unsigned resource, unsigned anchor)
{
    RECT source{}, observed{};
    auto control = GetDlgItem(parent, anchor);
    if (!IsWindow(control) || GetParent(control) != parent ||
        !HostSchemeLayout::rectangle(resource, anchor, source) ||
        !GetWindowRect(control, &observed))
        return {};
    MapWindowPoints(nullptr, parent, reinterpret_cast<POINT*>(&observed), 2);
    return FrontendRules::calibrate(source, observed);
}

POINT FrontendMetrics::imageOffset(HWND window, SIZE original, POINT offset)
{
    RECT r{};
    if (!GetClientRect(window, &r) || r.right <= 0 || r.bottom <= 0)
        return offset;
    return {FrontendRules::pixels(offset.x, r.right, original.cx),
        FrontendRules::pixels(offset.y, r.bottom, original.cy)};
}

std::optional<SIZE> FrontendMetrics::stripFrame(HBITMAP image, unsigned resource)
{
    BITMAP loaded{};
    if (!image || !GetObject(image, sizeof(loaded), &loaded))
        return {};
    char exe[MAX_PATH]{};
    if (!GetModuleFileNameA(nullptr, exe, sizeof(exe)))
        return {};
    // Read the original resource metadata without running another module.
    auto module =
        LoadLibraryExA(exe, nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!module)
        return {};
    auto handle = FindResourceA(module, MAKEINTRESOURCEA(resource), RT_BITMAP);
    auto block = handle ? LoadResource(module, handle) : nullptr;
    auto bytes = block ? LockResource(block) : nullptr;
    std::optional<SIZE> result;
    if (bytes && SizeofResource(module, handle) >= sizeof(BITMAPINFOHEADER))
    {
        const auto& header = *static_cast<const BITMAPINFOHEADER*>(bytes);
        if (header.biSize >= sizeof(BITMAPINFOHEADER) && header.biHeight > 0)
            result = FrontendRules::stripFrame(
                {header.biWidth, header.biHeight}, {loaded.bmWidth, loaded.bmHeight});
    }
    FreeLibrary(module);
    return result;
}

bool FrontendMetrics::fitIndexed(HBITMAP& image, SIZE target)
{
    if (!image || !FrontendRules::bitmapExtent(target))
        return false;
    DIBSECTION source{};
    if (GetObject(image, sizeof(source), &source) != sizeof(source) ||
        source.dsBm.bmBitsPixel != 8 || !source.dsBm.bmBits ||
        !FrontendRules::bitmapExtent({source.dsBm.bmWidth, source.dsBm.bmHeight}))
        return false;
    if (source.dsBm.bmWidth == target.cx && source.dsBm.bmHeight == target.cy)
        return true;

    struct Info
    {
        BITMAPINFOHEADER header;
        std::array<RGBQUAD, 256> colors;
    } info{};

    auto dc = CreateCompatibleDC(nullptr);
    if (!dc)
        return false;
    auto previous = SelectObject(dc, image);
    const auto palette = GetDIBColorTable(dc, 0, 256, info.colors.data());
    SelectObject(dc, previous);
    DeleteDC(dc);
    if (!palette)
        return false;
    // Native 4CF820 reads BITMAP (not DIBSECTION) and assumes bottom-up rows.
    info.header.biSize = sizeof(BITMAPINFOHEADER);
    info.header.biWidth = target.cx;
    info.header.biHeight = target.cy;
    info.header.biPlanes = 1;
    info.header.biBitCount = 8;
    info.header.biCompression = BI_RGB;
    info.header.biClrUsed = 256;
    void* pixels = nullptr;
    auto resized = CreateDIBSection(
        nullptr, reinterpret_cast<BITMAPINFO*>(&info), DIB_RGB_COLORS, &pixels, nullptr, 0);
    if (!resized || !pixels)
    {
        if (resized)
            DeleteObject(resized);
        return false;
    }
    const auto stride = (target.cx + 3) & ~3;
    std::memset(pixels, 0, stride * target.cy);
    for (int y = 0; y < target.cy; ++y)
    {
        const int sy = y * source.dsBm.bmHeight / target.cy;
        const int row = source.dsBmih.biHeight > 0 ? source.dsBm.bmHeight - 1 - sy : sy;
        const auto input =
            static_cast<const BYTE*>(source.dsBm.bmBits) + row * source.dsBm.bmWidthBytes;
        auto output = static_cast<BYTE*>(pixels) + (target.cy - 1 - y) * stride;
        for (int x = 0; x < target.cx; ++x)
            output[x] = input[x * source.dsBm.bmWidth / target.cx];
    }
    DeleteObject(image);
    image = resized;
    return true;
}
