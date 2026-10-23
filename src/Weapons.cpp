#include "Weapons.h"
#include "WeaponSpecs.h"
#include "WeaponStarPolicy.h"
#include "InputModifiers.h"
#include "Lobby.h"
#include "Hooks.h"
#include "Config.h"
#include "UiFeedback.h"
#include "Performance.h"
#include <windows.h>
#include <commctrl.h>

namespace
{
    using namespace WeaponPolicy;
    BYTE* menu = nullptr;
    HWND window = nullptr;
    bool pumping = false, updating = false;
    int fuelWheel = 0;
    std::array<int, 2> toggleWheels{};
    int lastTeamWeapons = -1;
    int lastGridTab = -1, lastGridStar = -1;
    constexpr UINT_PTR tag = 0x484257;
    using Ctor = BYTE*(__stdcall*)(BYTE*, void*);
    using Init = int(__fastcall*)(void*, void*);
    Ctor originalCtor = nullptr;
    Init originalInit = nullptr;

    template <class T> T& field(BYTE* p, unsigned off)
    {
        return *reinterpret_cast<T*>(p + off);
    }

    bool valid()
    {
        return menu && IsWindow(window) && field<void*>(menu, 0) == Hooks::address(0x263f28) &&
               field<int>(menu, 0x244) == 1;
    }

    bool valid(const Spec& spec)
    {
        if (!valid())
            return false;
        auto object = menu + spec.offset;
        auto hwnd = field<HWND>(object, 0x20);
        return field<void*>(object, 0) == Hooks::address(0x25f7f0) && IsWindow(hwnd) &&
               GetParent(hwnd) == window && GetDlgCtrlID(hwnd) == static_cast<int>(spec.id);
    }

    bool validFuel()
    {
        if (!valid())
            return false;
        auto object = menu + 0x14a78;
        auto hwnd = field<HWND>(object, 0x20);
        return field<void*>(object, 0) == Hooks::address(0x255d80) && IsWindow(hwnd) &&
               GetParent(hwnd) == window && GetDlgCtrlID(hwnd) == 0x564 &&
               field<void*>(object, 0x2d8) == Hooks::address(0x2a95d4) &&
               field<int>(object, 0x2d0) == 0 && field<int>(object, 0x2d4) == 250;
    }

    void teamWeaponsPresentation(bool allowed)
    {
        if (!valid())
            return;
        // Team weapons use each team's chosen special weapon. Native 4F1740 closes
        // the shared eight-weapon group in this mode; 4F51D0 paints its door.
        const bool confirmedTeam = Lobby::confirmedRaw(0x48db02) != 0;
        const bool team = Lobby::displayRaw(0x48db02) != 0;
        field<int>(menu, 0x14c) = team ? 1 : 0;

        struct Member
        {
            unsigned button, id, label, labelId;
        };

        constexpr Member members[]{{0x9878, 0x54b, 0x16cec, 0x46a}, {0x6668, 0x54d, 0x16abc, 0x46d},
            {0x7ca8, 0x54e, 0x15d9c, 0x46c}, {0x2ec8, 0x54c, 0x1688c, 0x46b},
            {0x3f78, 0x54f, 0x15eb4, 0x46e}, {0x12f8, 0x551, 0x15824, 0x46f},
            {0x1e18, 0x550, 0x155f4, 0x470}, {0x55b8, 0x552, 0x16314, 0x471}};
        const bool enabled = allowed && !team;
        unsigned count = 0;
        for (const auto& m : members)
        {
            const Spec check{m.button, m.id, 0, "team weapon", -1};
            if (valid(check))
            {
                auto object = menu + m.button;
                field<int>(object, 0x584) = enabled ? 1 : 0;
                EnableWindow(field<HWND>(object, 0x20), enabled);
                ++count;
            }
            auto label = field<HWND>(menu + m.label, 0x20);
            if (IsWindow(label) && GetParent(label) == window &&
                GetDlgCtrlID(label) == static_cast<int>(m.labelId))
                EnableWindow(label, enabled);
        }
        if (lastTeamWeapons != static_cast<int>(confirmedTeam))
        {
            // 4F1740 plays these already-loaded wrapper objects, not table samples.
            // Bind silently; only a subsequent authoritative transition is audible.
            if (allowed && lastTeamWeapons != -1)
            {
                auto sample = menu + (confirmedTeam ? 0x150 : 0x158);
                const bool loaded = field<void*>(sample, 4) != nullptr;
                if (loaded)
                    UiFeedback::play(sample);
                Config::log("team weapons door sound transition=%s loaded=%d",
                    confirmedTeam ? "close" : "open", loaded);
            }
            // Secondary render object is menu+74 (not the grid children's+54).
            field<int>(menu, 0xfc) = 0;
            field<int>(menu, 0x100) = 0;
            InvalidateRect(window, nullptr, FALSE);
            Config::log(
                "team weapons presentation received=%d native_door_flag=%d controls=%u/8 enabled=%d star=%d",
                team, field<int>(menu, 0x14c), count, enabled, field<int>(menu, 0x164));
            lastTeamWeapons = confirmedTeam;
        }
    }

    void sprite(BYTE* object, unsigned resource, int transparent)
    {
        const bool changed =
            field<unsigned>(object, 0x548) != resource || field<int>(object, 0xe4) != transparent;
        if (changed)
        {
            // 4CEE70: EAX transparency, object+four resource IDs, RET 14h.
            auto target = Hooks::address(0xcee70);
            __asm__ volatile("push %3; push %3; push %3; push %3; push %2; call *%1"
                : "+a"(transparent)
                : "r"(target), "r"(object), "r"(resource)
                : "ecx", "edx", "memory", "cc");
        }
        if (changed || field<BYTE>(object, 0x13c))
        {
            field<int>(object, 0xdc) = 0;
            field<int>(object, 0xe0) = 0;
            field<BYTE>(object, 0x13c) = 0;
            InvalidateRect(field<HWND>(object, 0x20), nullptr, FALSE);
        }
    }

    void restoreStarView()
    {
        if (!valid() || !Lobby::menuAllowed())
            return;
        teamWeaponsPresentation(true);
        auto opener = field<HWND>(menu + 0x248, 0x20);
        if (IsWindow(opener) && GetParent(opener) == window && GetDlgCtrlID(opener) == 0x5b6)
            ShowWindow(opener, SW_SHOW);
        if (!field<int>(menu, 0x164))
            return;
        for (const auto& u : WeaponStarPolicy::upgrades)
        {
            Spec check{u.offset, u.id, u.scheme, u.name, -1};
            if (!valid(check))
                continue;
            auto object = menu + u.offset;
            auto hwnd = field<HWND>(object, 0x20);
            const int raw = Lobby::displayRaw(u.scheme);
            if (raw > 1)
            {
                EnableWindow(hwnd, FALSE);
                field<int>(object, 0x584) = 0;
                continue;
            }
            const unsigned sprite = raw ? u.onSprite : u.offSprite;
            ::sprite(object, sprite, 1);
            ShowWindow(hwnd, SW_SHOW);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        const int tab = field<int>(menu, 0x168);
        // Utility powers/crate weights have no native grid here. Ammo and delay
        // must remain reachable even when a utility is currently unavailable.
        constexpr unsigned labels[]{0x176c4, 0x169a4, 0x160e4, 0x177dc, 0x17c3c, 0x16e04};
        size_t label = 0;
        for (const auto& spec : specs)
            if (spec.view == 1)
            {
                auto icon = menu + labels[label++];
                if (!valid(spec))
                    continue;
                const bool show = tab == 0 || tab == 2;
                const int raw = Lobby::displayRaw(spec.scheme + tab);
                if (show && raw <= maximum[tab])
                    sprite(
                        menu + spec.offset, field<unsigned>(menu, 0x184 + 4 * (12 * tab + raw)), 0);
                ShowWindow(field<HWND>(menu + spec.offset, 0x20), show ? SW_SHOW : SW_HIDE);
                auto hwnd = field<HWND>(icon, 0x20);
                if (IsWindow(hwnd) && GetParent(hwnd) == window)
                    ShowWindow(
                        hwnd, (show || (tab == 1 && spec.offset == 0xc4f8)) ? SW_SHOW : SW_HIDE);
            }
        if (validFuel())
        {
            auto object = menu + 0x14a78;
            auto hwnd = field<HWND>(object, 0x20);
            // Display only: payload byte remains untouched until HB's received scheme.
            field<int>(object, 0x2dc) = WeaponStarPolicy::fuelDisplay(Lobby::displayRaw(0x48dba1));
            field<BYTE>(object, 0x2a8) = 1;
            EnableWindow(hwnd, TRUE);
            field<int>(object, 0xdc) = 0;
            field<int>(object, 0xe0) = 0;
            ShowWindow(hwnd, tab == 1 ? SW_SHOW : SW_HIDE);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
    }

    void enable(bool yes)
    {
        for (const auto& spec : specs)
            if (valid(spec))
            {
                auto object = menu + spec.offset;
                field<int>(object, 0x584) = yes ? 1 : 0;
                EnableWindow(field<HWND>(object, 0x20), yes);
            }
        if (validFuel())
        {
            field<BYTE>(menu + 0x14a78, 0x2a8) = yes ? 1 : 0;
            EnableWindow(field<HWND>(menu + 0x14a78, 0x20), yes);
        }
        teamWeaponsPresentation(yes);
    }

    void request(const Spec& spec, const NMHDR& hdr)
    {
        if (!valid(spec) || !Lobby::menuAllowed())
            return;
        // Also reject alternate notifications from a control hidden by the door.
        if (!IsWindowEnabled(hdr.hwndFrom))
            return;
        const int view = field<int>(menu, 0x164) != 0;
        if (spec.view != -1 && spec.view != view)
            return;
        if (view)
            for (const auto& u : WeaponStarPolicy::upgrades)
                if (spec.offset == u.offset)
                {
                    const int raw = Lobby::requestedRaw(u.scheme);
                    const bool right = hdr.code == static_cast<UINT>(-5);
                    const auto next = WeaponStarPolicy::toggle(raw, right, hdr.idFrom == 0);
                    if (next && *next != raw)
                        Lobby::menuRequest(u.name,
                            std::string("!") + u.name + (*next ? " on" : " off"), u.scheme, *next,
                            Lobby::Feedback::Silent);
                    return;
                }
        const int tab = field<int>(menu, 0x168);
        if (tab < 0 || tab > 3)
            return;
        const DWORD rva = spec.scheme + tab;
        const int raw = Lobby::requestedRaw(rva);
        const auto next =
            choose(tab, raw, hdr.code == static_cast<UINT>(-2) ? 1 : -1, hdr.idFrom != 0);
        const auto text = next ? command(spec.name, tab, *next) : std::nullopt;
        // 4CE8D0/4CE9E0 retain native click audio; 4CE700 wheel is silent.
        // Adding feedback here would duplicate clicks and incorrectly sound wheels.
        if (text && *next != raw)
            Lobby::menuRequest(spec.name, *text, rva, *next, Lobby::Feedback::Silent);
    }

    LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR)
    {
        if (msg == WM_NCDESTROY)
        {
            KillTimer(hwnd, tag);
            RemoveWindowSubclass(hwnd, proc, tag);
            menu = nullptr;
            window = nullptr;
            fuelWheel = 0;
            lastTeamWeapons = -1;
            lastGridTab = lastGridStar = -1;
            Config::log("weapon menu destroyed");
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
        else if (msg == WM_COMMAND && LOWORD(wp) == 0x4c0)
        {
            // Cancel restores the entry snapshot, including already confirmed changes.
            return 0;
        }
        else if (msg == WM_COMMAND && LOWORD(wp) == 0x564)
        {
            // Native 4F51A0 writes the fuel byte from the local numeric value.
            return 0;
        }
        else if (msg == WM_NOTIFY && lp)
        {
            const auto& hdr = *reinterpret_cast<NMHDR*>(lp);
            if (hdr.code == static_cast<UINT>(-2) || hdr.code == static_cast<UINT>(-5))
            {
                // Wheel notifications have idFrom=0; resolve by the actual sender HWND.
                const auto id = GetDlgCtrlID(hdr.hwndFrom);
                for (const auto& spec : specs)
                    if (id == static_cast<int>(spec.id) &&
                        (spec.view == -1 || spec.view == (field<int>(menu, 0x164) != 0)))
                    {
                        if (valid(spec) && hdr.hwndFrom == field<HWND>(menu + spec.offset, 0x20))
                            request(spec, hdr);
                        return 0;
                    }
                if (id == 0x564)
                    return 0;
            }
            if (hdr.idFrom == 0x3ed || hdr.idFrom == 0x3ee || hdr.idFrom == 0x564)
                return 0;
        }
        const int previousTab = valid() ? field<int>(menu, 0x168) : -1;
        const int previousStar = valid() ? field<int>(menu, 0x164) : -1;
        const auto result = DefSubclassProc(hwnd, msg, wp, lp);
        // Native tabs/star may dispatch through COMMAND or NOTIFY. Reconcile the
        // whole grid before this navigation event returns, not on the next queue
        // timer. During import both native and HBC render received state throughout.
        if ((msg == WM_COMMAND || msg == WM_NOTIFY) && valid())
        {
            if (previousTab != field<int>(menu, 0x168) || previousStar != field<int>(menu, 0x164))
            {
                // Native navigation has already rebuilt its grid; reconcile display
                // values without issuing the same bulk bitmap load a second time.
                lastGridTab = field<int>(menu, 0x168);
                lastGridStar = field<int>(menu, 0x164) != 0;
                Weapons::refresh();
                Config::log("weapon navigation synchronized tab=%d star=%d",
                    field<int>(menu, 0x168), field<int>(menu, 0x164));
            }
            else if (msg == WM_COMMAND)
                restoreStarView();
        }
        return result;
    }

    LRESULT CALLBACK fuelProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR)
    {
        if (msg == WM_NCDESTROY)
            RemoveWindowSubclass(hwnd, fuelProc, tag);
        else if (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN || msg == WM_LBUTTONDBLCLK ||
                 msg == WM_RBUTTONDBLCLK || msg == WM_MOUSEWHEEL)
        {
            if (validFuel() && Lobby::menuAllowed() && field<int>(menu, 0x164) &&
                field<int>(menu, 0x168) == 1)
            {
                const bool wheel = msg == WM_MOUSEWHEEL;
                int steps = msg == WM_RBUTTONDOWN || msg == WM_RBUTTONDBLCLK ? -1 : 1;
                if (wheel)
                {
                    fuelWheel += GET_WHEEL_DELTA_WPARAM(wp);
                    steps = fuelWheel / WHEEL_DELTA;
                    fuelWheel %= WHEEL_DELTA;
                }
                const int raw = Lobby::requestedRaw(0x48dba1),
                          current = WeaponStarPolicy::fuelDisplay(raw);
                int desired = current;
                for (int i = 0; i < (steps < 0 ? -steps : steps); ++i)
                {
                    const auto next = WeaponStarPolicy::fuelNext(
                        desired + 5, steps > 0 ? 1 : -1, InputModifiers::fine(LOWORD(wp)), !wheel);
                    if (!next)
                        return 0;
                    desired = *next;
                }
                const auto text = WeaponStarPolicy::fuelCommand(desired);
                if (text && desired != current)
                    Lobby::menuRequest("jetpack fuel", *text, 0x48dba1,
                        WeaponStarPolicy::fuelWire(desired),
                        wheel       ? Lobby::Feedback::Silent
                        : steps < 0 ? Lobby::Feedback::RightClick
                                    : Lobby::Feedback::LeftClick);
            }
            return 0;
        }
        return DefSubclassProc(hwnd, msg, wp, lp);
    }

    // Generic toggles normally change their sprite before notifying the parent.
    // Intercept at the child window so even their visible value is server-owned.
    LRESULT CALLBACK toggleProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR rva)
    {
        if (msg == WM_NCDESTROY)
            RemoveWindowSubclass(hwnd, toggleProc, tag);
        else if (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN || msg == WM_LBUTTONDBLCLK ||
                 msg == WM_RBUTTONDBLCLK || msg == WM_MOUSEWHEEL)
        {
            if (valid() && Lobby::menuAllowed())
            {
                const bool wheel = msg == WM_MOUSEWHEEL;
                const int raw = Lobby::requestedRaw(static_cast<DWORD>(rva));
                if (raw > 1)
                    return 0;
                int desired = 1 - raw;
                if (wheel)
                {
                    auto& remainder = toggleWheels[rva == 0x48db02 ? 0 : 1];
                    remainder += GET_WHEEL_DELTA_WPARAM(wp);
                    const int steps = remainder / WHEEL_DELTA;
                    remainder %= WHEEL_DELTA;
                    if (!steps)
                        return 0;
                    desired = steps > 0 ? 1 : 0;
                    if (desired == raw)
                        return 0;
                }
                const char* name = rva == 0x48db02 ? "teamweapons" : "superweapons";
                Lobby::menuRequest(name, std::string("!") + name + (desired ? " on" : " off"),
                    static_cast<DWORD>(rva), desired,
                    wheel ? Lobby::Feedback::Silent
                    : msg == WM_RBUTTONDOWN || msg == WM_RBUTTONDBLCLK
                        ? Lobby::Feedback::RightClick
                        : Lobby::Feedback::LeftClick);
            }
            return 0;
        }
        return DefSubclassProc(hwnd, msg, wp, lp);
    }

    BYTE* __stdcall ctorHook(BYTE* object, void* parent)
    {
        auto result = originalCtor(object, parent);
        if (Lobby::menuAllowed(parent))
        {
            menu = result;
            fuelWheel = 0;
            toggleWheels = {};
            lastTeamWeapons = -1;
            lastGridTab = lastGridStar = -1;
            Config::log("owned lobby weapon menu constructed object=%p", result);
        }
        return result;
    }

    int __fastcall initHook(void* object, void* edx)
    {
        int result = originalInit(object, edx);
        if (object != menu)
            return result;
        window = field<HWND>(menu, 0x20);
        if (!valid() || !SetWindowSubclass(window, proc, tag, 0))
        {
            menu = nullptr;
            window = nullptr;
            return result;
        }
        unsigned count = 0;
        for (const auto& spec : specs)
            if (valid(spec))
                ++count;
            else
                Config::log("weapon validation failed name=%s id=%x", spec.name, spec.id);
        // +0x195d4 is the super-weapons cycle; +0x19888 is team weapons.
        for (const auto pair : {std::pair<unsigned, DWORD>{0x195d4, 0x48db03}, {0x19888, 0x48db02}})
        {
            auto toggle = menu + pair.first;
            auto hwnd = field<HWND>(toggle, 0x20);
            const int id = pair.second == 0x48db03 ? 0x3ee : 0x3ed;
            if (field<void*>(toggle, 0) == Hooks::address(0x25fc40) && IsWindow(hwnd) &&
                GetDlgCtrlID(hwnd) == id)
            {
                SetWindowSubclass(hwnd, toggleProc, tag, pair.second);
                EnableWindow(hwnd, TRUE);
            }
        }
        if (validFuel())
        {
            if (!SetWindowSubclass(field<HWND>(menu + 0x14a78, 0x20), fuelProc, tag, 0))
            {
                Config::log("jetpack fuel subclass failed");
                menu = nullptr;
                window = nullptr;
                return result;
            }
        }
        else
        {
            Config::log("jetpack fuel validation failed");
            menu = nullptr;
            window = nullptr;
            return result;
        }
        enable(Lobby::menuAllowed());
        SetTimer(window, tag, 100, nullptr);
        restoreStarView();
        lastGridTab = field<int>(menu, 0x168);
        lastGridStar = field<int>(menu, 0x164) != 0;
        Config::log("weapons initialized mode=%d tab=%d controls=%u/%u HWND=%p",
            field<int>(menu, 0x244), field<int>(menu, 0x168), count,
            static_cast<unsigned>(specs.size()), window);
        return result;
    }
}

void Weapons::install()
{
    Hooks::prepare(
        0xef320, reinterpret_cast<void*>(ctorHook), reinterpret_cast<void**>(&originalCtor));
    Hooks::prepare(
        0xf1b60, reinterpret_cast<void*>(initHook), reinterpret_cast<void**>(&originalInit));
}

void Weapons::disable()
{
    if (valid())
    {
        const int tab = field<int>(menu, 0x168), star = field<int>(menu, 0x164) != 0;
        if (tab >= 0 && tab < 4)
            for (const auto& s : specs)
                if (valid(s) && (s.view == -1 || s.view == star))
                {
                    const auto raw = Lobby::confirmedRaw(s.scheme + tab);
                    if (raw <= static_cast<unsigned>(maximum[tab]))
                        sprite(menu + s.offset, field<unsigned>(menu, 0x184 + 4 * (12 * tab + raw)),
                            0);
                }
        if (star)
            for (const auto& u : WeaponStarPolicy::upgrades)
            {
                Spec check{u.offset, u.id, u.scheme, u.name, -1};
                if (valid(check))
                    sprite(menu + u.offset,
                        Lobby::confirmedRaw(u.scheme) ? u.onSprite : u.offSprite, 1);
            }
        for (const auto pair : {std::pair<unsigned, DWORD>{0x195d4, 0x48db03}, {0x19888, 0x48db02}})
        {
            auto toggle = menu + pair.first;
            field<int>(toggle, 0x148) = Lobby::confirmedRaw(pair.second) ? 1 : 0;
            field<int>(toggle, 0xd0) = field<int>(toggle, 0x148);
            field<int>(toggle, 0xe0) = 0;
        }
        if (validFuel())
            field<int>(menu + 0x14a78, 0x2dc) =
                WeaponStarPolicy::fuelDisplay(Lobby::confirmedRaw(0x48dba1));
        field<int>(menu, 0x14c) = Lobby::confirmedRaw(0x48db02) ? 1 : 0;
        InvalidateRect(window, nullptr, FALSE);
    }
    enable(false);
}

void Weapons::refresh()
{
    if (!valid() || updating || !Lobby::menuAllowed())
        return;
    PerformanceSpan elapsed("weapon presentation");
    const int tab = field<int>(menu, 0x168);
    if (tab < 0 || tab > 3)
        return;
    if (field<int>(menu, 0x164))
    {
        lastGridTab = tab;
        lastGridStar = 1;
        for (const auto pair : {std::pair<unsigned, DWORD>{0x195d4, 0x48db03}, {0x19888, 0x48db02}})
        {
            auto toggle = menu + pair.first;
            field<int>(toggle, 0x148) = Lobby::displayRaw(pair.second) ? 1 : 0;
            field<int>(toggle, 0xd0) = field<int>(toggle, 0x148);
            field<int>(toggle, 0xe0) = 0;
        }
        enable(true);
        restoreStarView();
        InvalidateRect(window, nullptr, FALSE);
        Config::log("weapon star view refreshed from received scheme tab=%d", tab);
        return;
    }
    // Native sprite lookup has twelve slots per tab and assumes menu ranges.
    // Do not index it using an extended scheme value it cannot display.
    bool nativeSafe = true;
    for (const auto& spec : specs)
        if ((spec.view == -1 || spec.view == (field<int>(menu, 0x164) != 0)) &&
            *Hooks::address(spec.scheme + tab) > maximum[tab])
            nativeSafe = false;
    updating = true;
    // Audited usercall: menu in EAX, RET 0, preserves EBX/ESI/EDI/EBP.
    if (nativeSafe && (lastGridTab != tab || lastGridStar != 0))
    {
        PerformanceSpan nativeElapsed("weapon full native rebuild");
        auto target = Hooks::address(0xf3780);
        auto object = menu;
        __asm__ volatile("call *%1" : "+a"(object) : "r"(target) : "ecx", "edx", "memory", "cc");
        lastGridTab = tab;
        lastGridStar = 0;
    }
    for (const auto pair : {std::pair<unsigned, DWORD>{0x195d4, 0x48db03}, {0x19888, 0x48db02}})
    {
        auto toggle = menu + pair.first;
        field<int>(toggle, 0x148) = Lobby::displayRaw(pair.second) ? 1 : 0;
        field<int>(toggle, 0xd0) = field<int>(toggle, 0x148);
        field<int>(toggle, 0xe0) = 0;
    }
    for (const auto& spec : specs)
        if (valid(spec) && spec.view != 1)
        {
            const int raw = Lobby::displayRaw(spec.scheme + tab);
            if (raw >= 0 && raw <= maximum[tab])
                sprite(menu + spec.offset, field<unsigned>(menu, 0x184 + 4 * (12 * tab + raw)), 0);
        }
    enable(true);
    restoreStarView();
    InvalidateRect(window, nullptr, FALSE);
    updating = false;
    Config::log("weapons refreshed from received scheme tab=%d", tab);
}
