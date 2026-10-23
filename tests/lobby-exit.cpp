// Exercise the production exit guard with real HWNDs, plus the native EAX ABI.
#include "LobbyExit.h"
#include <vector>
#include <cstdio>
BYTE* screen = nullptr;
HWND dialog = nullptr;
DWORD uiThread = 0;
bool leaving = false, tearingDown = false;
constexpr DWORD clientVtable = 0x25c810;

template <class T> T& field(BYTE* p, unsigned off)
{
    return *reinterpret_cast<T*>(p + off);
}

namespace Hooks
{
    BYTE* address(DWORD rva)
    {
        return reinterpret_cast<BYTE*>(0x400000 + rva);
    }
}

extern "C"
{
    void hbcLobbyLeaveHook();
    void* hbcLobbyOriginalLeave = nullptr;

    __attribute__((force_align_arg_pointer)) void hbcLobbyBeforeLeave(void* object)
    {
        const bool supported = screen && (field<void*>(screen, 0) == Hooks::address(clientVtable) ||
                                             field<void*>(screen, 0) == Hooks::address(0x25c238));
        LobbyExit::begin(object, screen, dialog, uiThread, tearingDown, leaving, supported);
    }

    unsigned hbcExitInputs[7]{}, hbcExitFlags = 0, hbcExitResult = 0;

    __attribute__((naked)) void originalLeaveFixture()
    {
        __asm__ volatile(
            "mov %eax,_hbcExitInputs; mov %ecx,_hbcExitInputs+4; mov %edx,_hbcExitInputs+8;"
            "mov %ebx,_hbcExitInputs+12; mov %esi,_hbcExitInputs+16; mov %edi,_hbcExitInputs+20; mov %ebp,_hbcExitInputs+24;"
            "pushfl; pop _hbcExitFlags; mov $321,%eax; ret;");
    }
}

DWORD WINAPI foreign(void* object)
{
    hbcLobbyBeforeLeave(object);
    return 0;
}

int main()
{
    unsigned bad = 0;
    auto check = [&](bool yes, const char* name) {
        if (!yes)
        {
            ++bad;
            std::printf("FAILED %s\n", name);
        }
    };
    std::vector<BYTE> object(0x100), other(0x100);
    const auto window = CreateWindowExA(0, "STATIC", "exit fixture", WS_POPUP, 0, 0, 20, 20,
        nullptr, nullptr, GetModuleHandle(nullptr), nullptr);
    if (!window)
        return 2;
    screen = object.data();
    dialog = window;
    uiThread = GetCurrentThreadId();
    field<HWND>(screen, 0x20) = dialog;
    field<void*>(screen, 0) = Hooks::address(clientVtable);
    auto show = [&]() {
        leaving = false;
        ShowWindow(window, SW_SHOWNOACTIVATE);
    };
    show();
    hbcLobbyBeforeLeave(other.data());
    check(IsWindowVisible(window) && !leaving, "unrelated dialogs stay visible");
    auto worker = CreateThread(nullptr, 0, foreign, screen, 0, nullptr);
    WaitForSingleObject(worker, 5000);
    CloseHandle(worker);
    check(IsWindowVisible(window) && !leaving, "foreign thread cannot hide lobby");
    tearingDown = true;
    hbcLobbyBeforeLeave(screen);
    tearingDown = false;
    check(IsWindowVisible(window) && !leaving, "reentrant teardown does not hide");
    screen = nullptr;
    hbcLobbyBeforeLeave(object.data());
    check(IsWindowVisible(window) && !leaving,
        "disconnect-reset binding retains native query background");
    screen = object.data();
    field<void*>(screen, 0) = Hooks::address(0x250980);
    hbcLobbyBeforeLeave(screen);
    check(IsWindowVisible(window) && !leaving, "unknown native class rejected");
    for (auto klass : {clientVtable, DWORD(0x25c238)})
    {
        field<void*>(screen, 0) = Hooks::address(klass);
        show();
        hbcLobbyBeforeLeave(screen);
        check(!IsWindowVisible(window) && leaving,
            "accepted client/round-end exit hides before native shutdown");
        hbcLobbyBeforeLeave(screen);
        check(!IsWindowVisible(window), "repeated exit is harmless");
    }
    hbcLobbyOriginalLeave = reinterpret_cast<void*>(originalLeaveFixture);
    // Unrelated EAX exercises the no-op callback through the register adapter.
    __asm__ volatile("pushal; mov $101,%%eax; mov $102,%%ecx; mov $103,%%edx; mov $104,%%ebx;"
                     "mov $105,%%esi; mov $106,%%edi; mov $107,%%ebp; stc; call _hbcLobbyLeaveHook;"
                     "mov %%eax,_hbcExitResult; popal;" ::
                         : "memory", "cc");
    for (unsigned i = 0; i < 7; ++i)
        check(hbcExitInputs[i] == 101 + i, "native inputs preserved across helper");
    check((hbcExitFlags & 1) && hbcExitResult == 321,
        "native flags, return and stack contract preserved");
    screen = nullptr;
    dialog = nullptr;
    DestroyWindow(window);
    std::printf("lobby exit guard/ABI failures=%u\n", bad);
    return bad ? 1 : 0;
}
