#include "../src/AgainButton.cpp"
#include <cstdio>
#include <cstdlib>
#include <map>

namespace Fixture
{
    unsigned failures = 0, allocated = 0;
    int hintCache = 0;
    BYTE* lastGeometry = nullptr;

    void __thiscall geometry(BYTE* graphics)
    {
        lastGeometry = graphics;
    }

    bool failCreate = false, failBind = false, failAfterWindow = false;
    WNDPROC buttonProc = nullptr;
    std::map<HWND, unsigned> labels;

    void check(bool condition, const char* text)
    {
        if (!condition)
        {
            ++failures;
            std::printf("FAIL %s\n", text);
        }
    }

    LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        if (msg == 0xbfff)
            return failBind ? 0 : 1;
        return CallWindowProc(buttonProc, hwnd, msg, wp, lp);
    }

    BYTE* __cdecl allocate(unsigned size)
    {
        ++allocated;
        return static_cast<BYTE*>(std::malloc(size));
    }

    void __attribute__((naked)) ctor()
    {
        __asm__("ret");
    }

    int __thiscall create(BYTE* object, DWORD ex, const char* cls, const char* text, DWORD style,
        int x, int y, int w, int h, HWND owner, HMENU id, void*)
    {
        if (failCreate)
            return 0;
        auto hwnd = CreateWindowExA(
            ex, cls, text, style, x, y, w, h, owner, id, GetModuleHandle(nullptr), nullptr);
        if (!hwnd)
            return 0;
        buttonProc = reinterpret_cast<WNDPROC>(
            SetWindowLongPtr(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(proc)));
        f<HWND>(object, 0x20) = hwnd;
        return failAfterWindow ? 0 : 1;
    }

    void* __stdcall label(BYTE* object, unsigned resource)
    {
        labels[f<HWND>(object, 0x20)] = resource;
        return nullptr;
    }

    void* __thiscall destroy(BYTE* object, char deleting)
    {
        check(deleting == 1 && !IsWindow(f<HWND>(object, 0x20)), "native window destroyed first");
        labels.erase(f<HWND>(object, 0x20));
        std::free(object);
        --allocated;
        return nullptr;
    }

    RECT rectangle(HWND hwnd)
    {
        RECT rect{};
        GetWindowRect(hwnd, &rect);
        MapWindowPoints(nullptr, GetParent(hwnd), reinterpret_cast<POINT*>(&rect), 2);
        return rect;
    }
}

namespace Hooks
{
    BYTE* address(DWORD rva)
    {
        if (rva == 0x1c0ae3)
            return reinterpret_cast<BYTE*>(&Fixture::allocate);
        if (rva == 0xce0a0 || rva == 0xce1e0)
            return reinterpret_cast<BYTE*>(&Fixture::ctor);
        if (rva == 0x1c5035)
            return reinterpret_cast<BYTE*>(&Fixture::create);
        if (rva == 0xce420)
            return reinterpret_cast<BYTE*>(&Fixture::label);
        if (rva == 0xce100)
            return reinterpret_cast<BYTE*>(&Fixture::destroy);
        if (rva == 0xc750)
            return reinterpret_cast<BYTE*>(&Fixture::geometry);
        if (rva == 0x48e474)
            return reinterpret_cast<BYTE*>(&Fixture::hintCache);
        return reinterpret_cast<BYTE*>(0x400000 + rva);
    }
}

namespace FrontendMetrics
{
    std::optional<FrontendRules::Layout> layout(HWND, unsigned, unsigned)
    {
        return {};
    }
}

namespace HostSchemeLayout
{
    bool rectangle(unsigned dialog, unsigned id, RECT& rect)
    {
        if (dialog == 0x169 && id == 0x1b69)
            rect = {483, 408, 633, 442};
        else if (dialog == 0x169 && id == 0x3ea)
            rect = {7, 408, 474, 424};
        else if (dialog == 0x169 && id == 0x1b6b)
            rect = {483, 447, 633, 472};
        else if (dialog == 0x169 && id == 0x44b)
            rect = {7, 427, 471, 473};
        else if (dialog == 0x145 && id == 0x6b4)
            rect = {513, 219, 631, 275};
        else if (dialog == 0x145 && id == 0x6f5)
            rect = {513, 436, 631, 472};
        else if (dialog == 0x145 && id == 0x1b6b)
            rect = {404, 436, 506, 472};
        else if (dialog == 0x145 && id == 0x44b)
            rect = {11, 437, 395, 476};
        else if (dialog == 0x145 && id == 0x6ab)
            rect = {9, 282, 631, 403};
        else if (dialog == 0x146 && id == 0x6ac)
            rect = {528, 322, 626, 432};
        else if (dialog == 0x146 && id == 0x1b6b)
            rect = {528, 440, 626, 468};
        else if (dialog == 0x146 && id == 0x44b)
            rect = {11, 436, 518, 478};
        else if (dialog == 0x146 && id == 0x6ab)
            rect = {11, 322, 518, 403};
        else
            return false;
        return true;
    }
}

int main()
{
    using Fixture::check;
    char temporary[MAX_PATH]{}, directory[MAX_PATH]{};
    if (!GetTempPathA(sizeof(temporary), temporary) ||
        !GetTempFileNameA(temporary, "hbc", 0, directory) || !DeleteFileA(directory) ||
        !CreateDirectoryA(directory, nullptr))
        return 2;
    Config::dir = directory;
    const auto ini = Config::dir + "\\wkHostingBuddyController.ini";
    auto root = CreateWindowExA(0, "STATIC", "", WS_POPUP, 0, 0, 640, 480, nullptr, nullptr,
        GetModuleHandle(nullptr), nullptr);
    if (!root)
        return 2;
    const auto child = [&](const char* cls, unsigned id, RECT rect) {
        return CreateWindowExA(0, cls, "", WS_CHILD, rect.left, rect.top, rect.right - rect.left,
            rect.bottom - rect.top, root, reinterpret_cast<HMENU>(id), nullptr, nullptr);
    };
    auto edit = child("EDIT", 0x3ea, {7, 408, 633, 426});
    auto exit = child("BUTTON", 0x1b6b, {513, 436, 631, 472});
    auto saveScheme = child("BUTTON", 0x7b04, {329, 154, 444, 186});
    child("STATIC", 0x44b, {11, 437, 497, 476});
    child("STATIC", 0x6ab, {9, 282, 631, 403});
    const auto originalEdit = Fixture::rectangle(edit), originalExit = Fixture::rectangle(exit);
    std::array<BYTE, 0x43000> object{};
    f<HWND>(object.data(), 0x20) = root;
    f<void*>(object.data(), 0) = Hooks::address(0x25c810);
    check(!AgainButton::create(object.data()) && !AgainButton::hasStart(),
        "missing option preserves the lamp interface");
    check(WritePrivateProfileStringA("General", "NativeHostButtons", "1", ini.c_str()),
        "enable native host buttons");
    check(
        AgainButton::create(object.data()) && AgainButton::hasStart(), "create native lobby Start");
    check(AgainButton::ownsStart(startButton.handle()) && !AgainButton::owns(startButton.handle()),
        "Start and New Match have distinct command routes");
    check(GetDlgCtrlID(startButton.handle()) != GetDlgCtrlID(saveScheme) &&
              GetDlgItem(root, AgainButton::startId) == startButton.handle() &&
              GetDlgItem(root, 0x7b04) == saveScheme,
        "Start and scheme Save remain independently addressable in the same lobby");
    AgainButton::placeStart(true, false, true);
    const auto compact = Fixture::rectangle(edit);
    check(compact.right == 474 && compact.top == originalEdit.top &&
              compact.bottom == originalEdit.bottom,
        "Start reserves its column without changing the chat edit height");
    check(Fixture::labels[startButton.handle()] == 0x5f9 && IsWindowEnabled(startButton.handle()),
        "lobby Start uses native localization");
    check(Fixture::rectangle(exit).top >= Fixture::rectangle(startButton.handle()).bottom,
        "Start and Exit occupy separate native host rows");
    AgainButton::placeStart(true, true, false);
    check(Fixture::labels[startButton.handle()] == 5 && !IsWindowEnabled(startButton.handle()),
        "confirmed armed state becomes Cancel and respects busy state");
    AgainButton::placeStart(false, false, false);
    auto restored = Fixture::rectangle(edit);
    check(EqualRect(&restored, &originalEdit), "hiding Start restores the full chat edit");
    AgainButton::destroy();
    check(!Fixture::allocated && !AgainButton::hasStart(), "lobby teardown frees native controls");

    f<void*>(object.data(), 0) = Hooks::address(0x25c238);
    auto back = object.data() + 0x3aa8c;
    f<HWND>(back, 0x20) = exit;
    f<BYTE*>(back, 0x5c) = back;
    check(AgainButton::create(object.data()) && AgainButton::hasStart(),
        "round-end creates Next Round alongside New Match");
    AgainButton::place(true, true);
    check(Fixture::lastGeometry == back + 0x54, "round-end layout updates native Back geometry");
    Fixture::lastGeometry = nullptr;
    AgainButton::placeStart(true, false, false);
    check(Fixture::labels[startButton.handle()] == 0x409 &&
              Fixture::labels[button.handle()] == 0x40c && !IsWindowEnabled(startButton.handle()) &&
              IsWindowEnabled(button.handle()),
        "Next Round can wait for synchronization while New Match remains available");
    AgainButton::destroy();
    check(Fixture::lastGeometry == back + 0x54, "round teardown restores native Back geometry");
    restored = Fixture::rectangle(exit);
    check(!Fixture::allocated && EqualRect(&restored, &originalExit),
        "round teardown restores native layout and frees both buttons");

    f<void*>(object.data(), 0) = Hooks::address(0x25bff8);
    check(AgainButton::create(object.data()) && !AgainButton::hasStart() &&
              Fixture::labels[button.handle()] == 0x475,
        "finished match retains Play Again without an extra Next Round");
    AgainButton::destroy();
    WritePrivateProfileStringA("General", "NativeHostButtons", "0", ini.c_str());
    f<void*>(object.data(), 0) = Hooks::address(0x25c238);
    check(AgainButton::create(object.data()) && !AgainButton::hasStart(),
        "lamp mode retains New Match with no duplicate Start");
    AgainButton::destroy();

    WritePrivateProfileStringA("General", "NativeHostButtons", "1", ini.c_str());
    Fixture::failCreate = true;
    f<void*>(object.data(), 0) = Hooks::address(0x25c810);
    check(!AgainButton::create(object.data()) && !Fixture::allocated,
        "failed native window creation releases its allocated object");
    Fixture::failCreate = false;
    Fixture::failAfterWindow = true;
    check(!AgainButton::create(object.data()) && !Fixture::allocated &&
              !GetDlgItem(root, AgainButton::startId),
        "partial creation releases both HWND and native object");
    Fixture::failAfterWindow = false;
    Fixture::failBind = true;
    check(!AgainButton::create(object.data()) && !Fixture::allocated &&
              !GetDlgItem(root, AgainButton::startId),
        "failed graphics registration releases both HWND and native object");
    Fixture::failBind = false;
    check(AgainButton::create(object.data()) && AgainButton::hasStart(),
        "button creation recovers after a failed attempt");
    AgainButton::destroy();
    check(!Fixture::allocated, "recovered button releases its allocation");
    DestroyWindow(root);
    DeleteFileA(ini.c_str());
    RemoveDirectoryA(directory);
    std::printf("native host buttons failures=%u\n", Fixture::failures);
    return Fixture::failures ? 1 : 0;
}
