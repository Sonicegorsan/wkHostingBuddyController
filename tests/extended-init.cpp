// Real Win32 regression: a frontend replaces OnInitDialog and does not call
// HBC's initializer. Binding must survive category rendering inside construction.
#include "../src/Extended.cpp"
#include <vector>
#include <cstdio>

namespace Fixture
{
    std::array<BYTE, 1024> scheme{}, defaults{};
    std::array<void*, 8> vtable{};
    void** samples = nullptr;
    bool allowed = true;
    unsigned renders = 0, categories = 0, requests = 0;

    int __thiscall render(BYTE*)
    {
        ++renders;
        return 0;
    }

    void __fastcall category(void*, void*)
    {
        ++categories;
    }

    BYTE* __stdcall construct(BYTE* object, void*)
    {
        categoryHook(object, nullptr);
        return object;
    }

    void pump()
    {
        MSG message{};
        unsigned n = 0;
        while (n++ < 1000 && PeekMessage(&message, nullptr, 0, 0, PM_REMOVE))
            DispatchMessage(&message);
    }
}

namespace Hooks
{
    BYTE* address(DWORD rva)
    {
        if (rva >= 0x48dc04 && rva < 0x48dc04 + Fixture::scheme.size())
            return Fixture::scheme.data() + rva - 0x48dc04;
        if (rva >= 0x249ab8 && rva < 0x249ab8 + Fixture::defaults.size())
            return Fixture::defaults.data() + rva - 0x249ab8;
        if (rva == 0x2ac748)
            return reinterpret_cast<BYTE*>(&Fixture::samples);
        for (const auto& s : ExtendedPolicy::specs)
            if (rva == s.vtable)
                return reinterpret_cast<BYTE*>(Fixture::vtable.data());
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
        return Fixture::allowed;
    }

    void menuPump() {}

    void menuNotice(const char*) {}

    uint32_t displayRaw(DWORD rva, unsigned width)
    {
        uint32_t value = 0;
        memcpy(&value, Hooks::address(rva), width);
        return value;
    }

    uint32_t requestedRaw(DWORD rva, unsigned width)
    {
        return displayRaw(rva, width);
    }

    bool menuRequest(const char*, const std::string&, DWORD, int, Feedback, unsigned)
    {
        ++Fixture::requests;
        return true;
    }
}

int main()
{
    unsigned failures = 0;
    auto check = [&](bool yes, const char* message) {
        if (!yes)
        {
            ++failures;
            std::printf("FAILED %s\n", message);
        }
    };
    Fixture::vtable[4] = reinterpret_cast<void*>(Fixture::render);
    originalCategory = Fixture::category;
    std::vector<BYTE> object(0xb00);
    std::array<std::vector<BYTE>, 71> data;
    std::array<BYTE*, 71> descriptors{};
    const auto root = CreateWindowExA(
        0, "STATIC", "", 0, 0, 0, 1920, 1080, nullptr, nullptr, GetModuleHandle(nullptr), nullptr);
    if (!root)
        return 2;
    menu = layoutMenu = object.data();
    window = layoutWindow = nullptr;
    controlsBound = false;
    field<void*>(menu, 0) = Hooks::address(0x2503c0);
    field<HWND>(menu, 0x20) = root;
    field<int>(menu, 0x140) = 1;
    field<BYTE**>(menu, 0xa6c) = descriptors.data();
    field<BYTE**>(menu, 0xa70) = descriptors.data() + 71;
    for (size_t i = 0; i < specs.size(); ++i)
    {
        const auto& s = specs[i];
        data[i].resize(0xc00);
        auto d = data[i].data();
        descriptors[s.index] = d;
        field<void*>(d, 0) = Hooks::address(s.vtable);
        field<unsigned>(d, 8) = s.index;
        field<unsigned>(d, 0x1c) = s.offset;
        field<unsigned>(d, 0x10) = s.page;
        field<int>(d, 0x14) = 1;
        field<void*>(d + s.input, 0) = Hooks::address(numeric(s) ? 0x24a320
                                                      : combo(s) ? 0x24d1d0
                                                                 : 0x25f2c0);
        field<void*>(d + s.reset, 0) = Hooks::address(0x25f7f0);
        auto input = CreateWindowExA(0,
            numeric(s) ? "EDIT"
            : combo(s) ? "COMBOBOX"
                       : "STATIC",
            "", WS_CHILD, 495, 23, 100, 20, root, reinterpret_cast<HMENU>(inputBase + s.index),
            nullptr, nullptr);
        auto reset = CreateWindowExA(0, "STATIC", "", WS_CHILD, 600, 23, 42, 42, root,
            reinterpret_cast<HMENU>(resetBase + s.index), nullptr, nullptr);
        field<HWND>(d + s.input, 0x20) = input;
        field<HWND>(d + s.reset, 0x20) = reset;
        if (numeric(s))
            field<BYTE>(d + s.input, 0x10c) = 1;
        else if (combo(s))
            field<BYTE>(d + s.input, 0x419) = 1;
        else
            field<BYTE>(d + s.input, 0x140) = 0;
        const uint32_t value = s.minimum > 0 ? static_cast<uint32_t>(s.minimum) : 0;
        memcpy(Fixture::scheme.data() + s.offset, &value, s.width);
    }
    // Native construction renders the first page before ctorHook records ownership.
    // The frontend then bypasses initHook; no further category change is required.
    menu = layoutMenu = nullptr;
    originalCtor = Fixture::construct;
    ctorHook(object.data(), nullptr);
    check(!controlsBound, "binding is deferred until native initialization returns");
    Fixture::pump();
    check(controlsBound && Fixture::categories == 1,
        "first page binds despite category rendering before ownership is recorded");
    if (!controlsBound)
    {
        DestroyWindow(root);
        return failures;
    }
    unsigned hooked = 0;
    for (size_t i = 0; i < specs.size(); ++i)
    {
        if (descriptor(i))
            ++hooked;
    }
    check(controlsBound && hooked == 71,
        "production binding completes only after all71 input subclasses succeed");
    auto first = descriptor(0);
    auto checkbox = field<HWND>(first + specs[0].input, 0x20);
    check(field<int>(menu, 0x140) == 1 && field<int>(first, 0x14) == 1 &&
              field<BYTE>(first + specs[0].input, 0x140) == 1,
        "native readonly ownership retained while our control becomes interactive");
    SendMessage(checkbox, WM_LBUTTONDOWN, MK_LBUTTON, 0);
    check(Fixture::requests == 1 && Fixture::scheme[specs[0].offset] == 0,
        "real click queues an HB intent without mutating confirmed scheme memory");
    const auto previousRenders = Fixture::renders;
    Fixture::pump();
    bindOwnedControls();
    check(Fixture::renders == previousRenders, "repeated deferred attachment is idempotent");
    Fixture::allowed = false;
    Extended::disable();
    SendMessage(checkbox, WM_LBUTTONDOWN, MK_LBUTTON, 0);
    check(Fixture::requests == 1 && !IsWindowEnabled(checkbox),
        "permission loss disables editing without recursive callbacks");
    DestroyWindow(root);
    check(!menu && !layoutMenu && !controlsBound, "native destruction clears both bindings");
    // Local editable menus are geometry-only, never granted HB input ownership.
    const auto local =
        CreateWindowExA(0, "STATIC", "", 0, 0, 0, 640, 480, nullptr, nullptr, nullptr, nullptr);
    menu = nullptr;
    layoutMenu = object.data();
    field<HWND>(layoutMenu, 0x20) = local;
    field<int>(layoutMenu, 0x140) = 0;
    scheduleBindings(layoutMenu);
    Fixture::pump();
    check(!controlsBound && !menu, "mode0 remains native and unowned");
    DestroyWindow(local);
    std::printf("bypassed OnInitDialog: hooked=%u requests=%u failures=%u\n", hooked,
        Fixture::requests, failures);
    return failures ? 1 : 0;
}
