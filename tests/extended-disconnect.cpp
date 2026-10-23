// Exercise the real Extended input/enable callbacks with actual Win32
// synchronous WM_CANCELMODE delivery, without loading or modifying W:A.
#include "../src/Extended.cpp"
#include <vector>
#include <cstdio>

namespace Hooks
{
    BYTE* address(DWORD rva)
    {
        return reinterpret_cast<BYTE*>(0x400000 + rva);
    }

    void prepare(DWORD, void*, void**) {}
}

namespace Options
{
    bool owns(void*)
    {
        return false;
    }
}

namespace Lobby
{
    bool menuAllowed(void*)
    {
        return false;
    }

    void menuPump() {}

    void menuNotice(const char*) {}

    uint32_t displayRaw(DWORD, unsigned)
    {
        return 0;
    }

    uint32_t requestedRaw(DWORD, unsigned)
    {
        return 0;
    }

    bool menuRequest(const char*, const std::string&, DWORD, int, Feedback, unsigned)
    {
        return false;
    }
}

namespace
{
    unsigned messages = 0;
    bool recursive = false;

    LRESULT CALLBACK observe(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR)
    {
        if (m == WM_CANCELMODE || m == WM_ENABLE)
        {
            if (++messages > 32)
            {
                recursive = true;
                return 0;
            }
        }
        return child(h, m, w, l, tag, 0);
    }
}

int main()
{
    std::vector<BYTE> object(0xb00), desc(0x900);
    std::array<BYTE*, 71> descriptors{};
    menu = object.data();
    descriptors[0] = desc.data();
    const auto& spec = specs[0];
    window = CreateWindowExA(
        0, "STATIC", "", 0, 0, 0, 640, 480, nullptr, nullptr, GetModuleHandle(nullptr), nullptr);
    const auto input = CreateWindowExA(0, "EDIT", "", WS_CHILD, 0, 0, 100, 20, window,
        reinterpret_cast<HMENU>(inputBase), nullptr, nullptr);
    const auto reset = CreateWindowExA(0, "STATIC", "", WS_CHILD, 0, 0, 21, 21, window,
        reinterpret_cast<HMENU>(resetBase), nullptr, nullptr);
    if (!window || !input || !reset)
        return 2;
    field<void*>(menu, 0) = Hooks::address(0x2503c0);
    field<HWND>(menu, 0x20) = window;
    field<int>(menu, 0x140) = 1;
    field<BYTE**>(menu, 0xa6c) = descriptors.data();
    field<BYTE**>(menu, 0xa70) = descriptors.data() + descriptors.size();
    auto d = desc.data();
    field<void*>(d, 0) = Hooks::address(spec.vtable);
    field<unsigned>(d, 8) = spec.index;
    field<unsigned>(d, 0x1c) = spec.offset;
    field<int>(d, 0x14) = 1;
    field<unsigned>(d, 0x10) = spec.page;
    field<void*>(d + spec.input, 0) = Hooks::address(0x25f2c0);
    field<HWND>(d + spec.input, 0x20) = input;
    field<void*>(d + spec.reset, 0) = Hooks::address(0x25f7f0);
    field<HWND>(d + spec.reset, 0x20) = reset;
    if (!descriptor(0) || !SetWindowSubclass(input, observe, tag, 0))
        return 3;
    enable(0, false);
    const bool disabled = !IsWindowEnabled(input) && !IsWindowEnabled(reset);
    const auto firstCount = messages;
    enable(0, false);
    const bool idempotent = messages == firstCount;
    SendMessage(input, WM_CANCELMODE, 0, 0);
    SendMessage(input, WM_KEYDOWN, VK_ESCAPE, 0);
    // A local editable menu (mode 0) has no HBC creator context. Repair its
    // layout without granting control ownership.
    const auto label = CreateWindowExA(
        0, "STATIC", "setting", WS_CHILD, 20, 22, 475, 20, window, nullptr, nullptr, nullptr);
    field<HWND>(d + 0x28, 0x20) = label;
    layoutMenu = menu;
    layoutWindow = window;
    const auto map = FrontendRules::calibrate({11, 2, 629, 372}, {125, 4, 1793, 836});
    bool layoutOk = bool(map);
    for (int mode : {0, 1})
    {
        field<int>(menu, 0x140) = mode;
        field<int>(d, 0x14) = mode;
        MoveWindow(label, 20, 22, 475, 20, FALSE);
        MoveWindow(input, 495, 23, 100, 19, FALSE);
        // wkSuperFrontend has already centered the 42px bitmap in the 21px cell.
        MoveWindow(reset, 590, 13, 42, 42, FALSE);
        if (map)
            repairRows(*map);
        auto rect = [&](HWND h) {
            RECT r{};
            GetWindowRect(h, &r);
            MapWindowPoints(nullptr, window, reinterpret_cast<POINT*>(&r), 2);
            return r;
        };
        const auto lr = rect(label), ir = rect(input), rr = rect(reset);
        const auto wantedLabel = map->rectangle({20, 22, 495, 42});
        const auto wantedReset = FrontendRules::bitmapCell(*map, {600, 23, 621, 44}, {42, 42});
        layoutOk = layoutOk && EqualRect(&lr, &wantedLabel) && EqualRect(&rr, &wantedReset) &&
                   ir.left > lr.left;
        if (mode == 0)
            layoutOk = layoutOk && !descriptor(0);
        repairRows(*map);
        const auto again = rect(reset);
        layoutOk = layoutOk && EqualRect(&again, &rr);
    }
    layoutMenu = nullptr;
    layoutWindow = nullptr;
    RemoveWindowSubclass(input, observe, tag);
    DestroyWindow(window);
    menu = nullptr;
    window = nullptr;
    std::printf("real disconnect callback: messages=%u recursive=%d disabled=%d idempotent=%d\n",
        messages, recursive, disabled, idempotent);
    std::printf(
        "real layout: editable/readonly rows, bitmap anchor and idempotence=%d\n", layoutOk);
    return recursive || !disabled || !idempotent || messages > 5 || !layoutOk ? 1 : 0;
}
