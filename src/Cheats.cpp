#include "Cheats.h"
#include "Options.h"
#include "Lobby.h"
#include "Hooks.h"
#include "Config.h"
#include <windows.h>
#include <commctrl.h>
#include <array>

namespace
{
    struct Spec
    {
        unsigned offset, id, rva;
        const char* command;
    };

    constexpr std::array<Spec, 4> specs{
        {{0x350, 0x6a4, 0x48dafb, "sheepheaven"}, {0x604, 0x6a5, 0x48daf9, "blood"},
            {0x8b8, 0x6a6, 0x48dafc, "godmode"}, {0xb6c, 0x6a7, 0x48dafd, "indland"}}};
    BYTE* menu = nullptr;
    HWND window = nullptr;
    bool pumping = false, configured = false;
    std::array<int, specs.size()> wheels{};
    constexpr UINT_PTR tag = 0x484243;
    using Ctor = BYTE*(__stdcall*)(BYTE*, void*);
    using Init = int(__fastcall*)(void*, void*);
    Ctor originalCtor = nullptr;
    Init originalInit = nullptr;

    template <class T> T& field(BYTE* p, unsigned offset)
    {
        return *reinterpret_cast<T*>(p + offset);
    }

    bool valid()
    {
        return menu && IsWindow(window) && field<void*>(menu, 0) == Hooks::address(0x24cf38) &&
               field<int>(menu, 0x128) == 1;
    }

    bool valid(size_t index)
    {
        if (!valid())
            return false;
        const auto& s = specs[index];
        auto object = menu + s.offset;
        auto hwnd = field<HWND>(object, 0x20);
        const auto first = field<DWORD>(object, 0xc4), last = field<DWORD>(object, 0xc8);
        return field<void*>(object, 0) == Hooks::address(0x25fc40) && IsWindow(hwnd) &&
               GetParent(hwnd) == window && GetDlgCtrlID(hwnd) == static_cast<int>(s.id) && first &&
               last >= first && last - first == 2 * sizeof(DWORD);
    }

    void enable(bool yes)
    {
        for (size_t i = 0; i < specs.size(); ++i)
            if (valid(i))
            {
                auto object = menu + specs[i].offset;
                field<BYTE>(object, 0x2a8) = yes ? 1 : 0;
                EnableWindow(field<HWND>(object, 0x20), yes);
            }
    }

    LRESULT CALLBACK child(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR index)
    {
        if (msg == WM_NCDESTROY)
            RemoveWindowSubclass(hwnd, child, tag);
        else if (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN || msg == WM_LBUTTONDBLCLK ||
                 msg == WM_RBUTTONDBLCLK || msg == WM_MOUSEWHEEL)
        {
            // Intercept before the native cycle changes even its visible frame.
            if (configured && index < specs.size() && valid(index) && Lobby::menuAllowed())
            {
                const auto& s = specs[index];
                const auto raw = Lobby::requestedRaw(s.rva);
                if (raw <= 1)
                {
                    const bool wheel = msg == WM_MOUSEWHEEL;
                    int desired = raw ? 0 : 1;
                    if (wheel)
                    {
                        auto& remainder = wheels[index];
                        remainder += GET_WHEEL_DELTA_WPARAM(wp);
                        const int steps = remainder / WHEEL_DELTA;
                        remainder %= WHEEL_DELTA;
                        if (!steps)
                            return 0;
                        desired = steps > 0 ? 1 : 0;
                        if (desired == raw)
                            return 0;
                    }
                    Lobby::menuRequest(s.command,
                        std::string("!") + s.command + (desired ? " on" : " off"), s.rva, desired,
                        wheel ? Lobby::Feedback::Silent
                        : msg == WM_RBUTTONDOWN || msg == WM_RBUTTONDBLCLK
                            ? Lobby::Feedback::RightClick
                            : Lobby::Feedback::LeftClick);
                }
                else
                    Lobby::menuNotice("HBC: this cheat value is outside the native on/off range.");
            }
            return 0;
        }
        return DefSubclassProc(hwnd, msg, wp, lp);
    }

    LRESULT CALLBACK parent(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR)
    {
        if (msg == WM_NCDESTROY)
        {
            KillTimer(hwnd, tag);
            RemoveWindowSubclass(hwnd, parent, tag);
            menu = nullptr;
            window = nullptr;
            configured = false;
            wheels = {};
            Config::log("cheats menu destroyed");
        }
        else if (msg == WM_TIMER && wp == tag)
        {
            if (!pumping)
            {
                pumping = true;
                Lobby::menuPump();
                pumping = false;
            }
            if (!Lobby::menuAllowed())
                enable(false);
            return 0;
        }
        else if (msg == WM_NOTIFY && lp)
        {
            const auto& hdr = *reinterpret_cast<NMHDR*>(lp);
            for (const auto& s : specs)
                if (hdr.idFrom == s.id)
                    return 0;
        }
        return DefSubclassProc(hwnd, msg, wp, lp);
    }

    BYTE* __stdcall ctorHook(BYTE* object, void* owner)
    {
        auto result = originalCtor(object, owner);
        if (Options::owns(owner))
        {
            menu = result;
            configured = false;
            Config::log("owned options cheats constructed object=%p", result);
        }
        return result;
    }

    int __fastcall initHook(void* object, void* edx)
    {
        int result = originalInit(object, edx);
        if (object != menu)
            return result;
        window = field<HWND>(menu, 0x20);
        if (!valid() || !SetWindowSubclass(window, parent, tag, 0))
        {
            menu = nullptr;
            window = nullptr;
            return result;
        }
        unsigned count = 0;
        for (size_t i = 0; i < specs.size(); ++i)
            if (valid(i))
            {
                auto hwnd = field<HWND>(menu + specs[i].offset, 0x20);
                if (SetWindowSubclass(hwnd, child, tag, i))
                {
                    ++count;
                    ShowWindow(hwnd, SW_SHOW);
                }
                else
                    Config::log("cheats subclass failed control=%s", specs[i].command);
            }
            else
                Config::log("cheats validation failed control=%s", specs[i].command);
        if (count != specs.size())
        {
            enable(false);
            return result;
        }
        configured = true;
        Cheats::refresh();
        SetTimer(window, tag, 100, nullptr);
        Config::log(
            "cheats initialized read_only=%d controls=%u/4", field<int>(menu, 0x128), count);
        return result;
    }
}

void Cheats::install()
{
    Hooks::prepare(
        0x37850, reinterpret_cast<void*>(ctorHook), reinterpret_cast<void**>(&originalCtor));
    Hooks::prepare(
        0x37c80, reinterpret_cast<void*>(initHook), reinterpret_cast<void**>(&originalInit));
}

void Cheats::disable()
{
    for (size_t i = 0; i < specs.size(); ++i)
        if (valid(i))
        {
            auto object = menu + specs[i].offset;
            const int frame = Lobby::confirmedRaw(specs[i].rva) == 1 ? 1 : 0;
            field<int>(object, 0x148) = frame;
            field<int>(object, 0xd0) = frame;
            field<int>(object, 0xe0) = 0;
            InvalidateRect(field<HWND>(object, 0x20), nullptr, FALSE);
        }
    enable(false);
}

void Cheats::refresh()
{
    if (!configured || !valid() || !Lobby::menuAllowed())
        return;
    for (size_t i = 0; i < specs.size(); ++i)
        if (valid(i))
        {
            auto object = menu + specs[i].offset;
            const auto raw = Lobby::displayRaw(specs[i].rva);
            // Presentation fields only: scheme bytes and read-only mode are preserved.
            const int frame = raw == 1 ? 1 : 0;
            field<int>(object, 0x148) = frame;
            field<int>(object, 0xd0) = frame;
            field<int>(object, 0xe0) = 0;
            InvalidateRect(field<HWND>(object, 0x20), nullptr, FALSE);
        }
    enable(true);
    Config::log("cheats refreshed from received scheme");
}
