#pragma once
#include "Hooks.h"
#include <windows.h>
#include <cstring>

// Native CPush, game allocation and graphics registration, no host action.
class NativePush
{
    BYTE* object = nullptr;
    HWND window = nullptr;

  public:
    HWND handle() const
    {
        return window;
    }

    BYTE* graphics() const
    {
        return object ? object + 0x54 : nullptr;
    }

    void text(const char* label)
    {
        if (IsWindow(window))
            SetWindowTextA(window, label);
    }

    bool owns(HWND hwnd) const
    {
        return object && IsWindow(window) && hwnd == window;
    }

    void destroy()
    {
        if (IsWindow(window))
            DestroyWindow(window);
        window = nullptr;
        if (object)
        {
            using D = void*(__thiscall*)(BYTE*, char);
            reinterpret_cast<D>(Hooks::address(0xce100))(object, 1);
            object = nullptr;
        }
    }

    bool create(BYTE* parent, unsigned id, const RECT& r, unsigned label, unsigned hint)
    {
        destroy();
        using A = BYTE*(__cdecl*)(unsigned);
        object = reinterpret_cast<A>(Hooks::address(0x1c0ae3))(0x150);
        if (!object)
            return false;
        memset(object, 0, 0x150);
        auto item = object;
        auto ctor = Hooks::address(0xce0a0);
        __asm__ volatile("call *%[fn]"
            : "+S"(item)
            : [fn] "r"(ctor)
            : "eax", "ecx", "edx", "memory", "cc");
        using C = int(__thiscall*)(
            BYTE*, DWORD, const char*, const char*, DWORD, int, int, int, int, HWND, HMENU, void*);
        // CPush needs the Button procedure to generate BN_CLICKED.
        const bool created =
            reinterpret_cast<C>(Hooks::address(0x1c5035))(object, 0, "BUTTON", "",
                WS_CHILD | WS_TABSTOP, r.left, r.top, r.right - r.left, r.bottom - r.top,
                *reinterpret_cast<HWND*>(parent + 0x20), reinterpret_cast<HMENU>(id), nullptr) != 0;
        window = *reinterpret_cast<HWND*>(object + 0x20);
        if (!created || !IsWindow(window) ||
            !SendMessage(window, 0xbfff, 0, reinterpret_cast<LPARAM>(parent + 0x74)))
        {
            destroy();
            return false;
        }
        this->label(label, hint);
        return true;
    }

    void label(unsigned text, unsigned hint)
    {
        if (!object || !IsWindow(window))
            return;
        using L = void*(__stdcall*)(BYTE*, unsigned);
        reinterpret_cast<L>(Hooks::address(0xce420))(object, text);
        auto item = object;
        auto help = Hooks::address(0xce1e0);
        __asm__ volatile("call *%[fn]"
            : "+S"(item), "+a"(hint)
            : [fn] "r"(help)
            : "ecx", "edx", "memory", "cc");
    }

    void show(bool visible, bool enabled)
    {
        if (!IsWindow(window))
            return;
        EnableWindow(window, enabled);
        if (((GetWindowLongPtr(window, GWL_STYLE) & WS_VISIBLE) != 0) != visible)
            ShowWindow(window, visible ? SW_SHOW : SW_HIDE);
    }
};
