#include "AgainButton.h"
#include "Hooks.h"
#include "Config.h"
#include "HostSchemeLayout.h"
#include "FrontendMetrics.h"
#include "NativePush.h"
#include "NativeText.h"
#include <cstring>
#include <array>
#include <utility>

namespace
{
    BYTE* parent = nullptr;
    NativePush button, startButton;
    RECT startTarget{};
    int startArmed = -1;
    bool lobbyStart = false;

    struct Cell
    {
        HWND window = nullptr;
        BYTE* object = nullptr;
        RECT original{}, target{};
    };

    std::array<Cell, 3> cells{};
    RECT buttonTarget{};
    bool layoutApplied = false, confirming = false, finished = false;

    template <class T> T& f(BYTE* p, unsigned off)
    {
        return *reinterpret_cast<T*>(p + off);
    }

    void move(const Cell& cell, const RECT& rect)
    {
        if (!parent || !IsWindow(cell.window) || GetParent(cell.window) != f<HWND>(parent, 0x20))
            return;
        if (cell.object && GetDlgCtrlID(cell.window) == 0x6ab &&
            f<HWND>(cell.object, 0x20) == cell.window &&
            f<void*>(cell.object, 0) == Hooks::address(0x256860))
        {
            // Native chat-specific MoveWindow 41A810 also rebuilds its scrollbar twice
            // through 417AC0. Generic Win32 movement leaves that widget at the old edge.
            auto object = cell.object;
            auto box = &rect;
            auto fn = Hooks::address(0x1a810);
            __asm__ volatile("call *%[fn]"
                : "+c"(object), "+a"(box)
                : [fn] "r"(fn)
                : "edx", "memory", "cc");
            Config::log("result chat native resize bounds=(%ld,%ld,%ld,%ld)", rect.left, rect.top,
                rect.right, rect.bottom);
        }
        else
            MoveWindow(cell.window, rect.left, rect.top, rect.right - rect.left,
                rect.bottom - rect.top, FALSE);
        if (cell.object && f<HWND>(cell.object, 0x20) == cell.window &&
            f<BYTE*>(cell.object, 0x5c) == cell.object)
        {
            using Geometry = void(__thiscall*)(BYTE*);
            reinterpret_cast<Geometry>(Hooks::address(0xc750))(cell.object + 0x54);
            f<int>(cell.object, 0xdc) = 0;
            f<int>(cell.object, 0xe0) = 0;
        }
        InvalidateRect(cell.window, nullptr, FALSE);
    }

    void layout(bool active)
    {
        if (layoutApplied == active || !parent)
            return;
        for (const auto& cell : cells)
            if (cell.window)
                move(cell, active ? cell.target : cell.original);
        layoutApplied = active;
        *reinterpret_cast<int*>(Hooks::address(0x48e474)) = -1; // Native hint resource cache.
        InvalidateRect(f<HWND>(parent, 0x20), nullptr, FALSE);
    }

    void hoverHelp()
    {
        if (!AgainButton::owns(button.handle()) || !IsWindowVisible(button.handle()))
            return;
        POINT cursor{};
        RECT rect{};
        if (!GetCursorPos(&cursor) || !GetWindowRect(button.handle(), &rect) ||
            !PtInRect(&rect, cursor))
            return;
        // Native 46B330 wraps the localized hint using the updated help-window bounds.
        auto help = parent + 0xff28;
        auto target = Hooks::address(0x6b330);
        unsigned resource = finished ? 0x476 : 0x40d;
        __asm__ volatile("call *%[fn]"
            : "+c"(help), "+D"(resource)
            : [fn] "r"(target)
            : "eax", "edx", "memory", "cc");
    }
}

bool AgainButton::owns(HWND hwnd)
{
    return button.owns(hwnd);
}

bool AgainButton::ownsStart(HWND hwnd)
{
    return startButton.owns(hwnd);
}

bool AgainButton::hasStart()
{
    return ownsStart(startButton.handle());
}

bool AgainButton::create(BYTE* end)
{
    destroy();
    parent = end;
    lobbyStart = f<void*>(end, 0) == Hooks::address(0x25c810);
    finished = f<void*>(end, 0) == Hooks::address(0x25bff8);
    if (!lobbyStart && !finished && f<void*>(end, 0) != Hooks::address(0x25c238))
        return false;
    const bool native = Config::nativeHostButtons();
    if (lobbyStart && !native)
        return false;
    RECT client{};
    auto owner = f<HWND>(parent, 0x20);
    if (!GetClientRect(owner, &client))
        return false;
    auto map = FrontendMetrics::layout(owner, lobbyStart ? 0x169 : finished ? 0x148 : 0x147, 0x6ab);
    if (client.right == 640 && client.bottom == 480)
        map = FrontendRules::calibrate({0, 0, 640, 480}, {0, 0, 640, 480});
    if (!map)
        return false;
    if (lobbyStart)
    {
        if (!HostSchemeLayout::rectangle(0x169, 0x1b69, startTarget))
            return false;
        startTarget = map->rectangle(startTarget);
        auto& edit = cells[0];
        edit.window = GetDlgItem(owner, 0x3ea);
        RECT target{};
        if (!IsWindow(edit.window) || !HostSchemeLayout::rectangle(0x169, 0x3ea, target) ||
            !GetWindowRect(edit.window, &edit.original))
            return false;
        MapWindowPoints(nullptr, owner, reinterpret_cast<POINT*>(&edit.original), 2);
        edit.target = edit.original;
        // Reserve the native Start column without changing the edit's font/height.
        edit.target.right = map->rectangle(target).right;
        const unsigned ids[]{0x1b6b, 0x44b}, offsets[]{0x3f480, 0xff28};
        for (unsigned i = 0; i < 2; ++i)
        {
            auto& cell = cells[i + 1];
            cell.window = GetDlgItem(owner, ids[i]);
            if (!IsWindow(cell.window) ||
                !HostSchemeLayout::rectangle(0x169, ids[i], cell.target) ||
                !GetWindowRect(cell.window, &cell.original))
            {
                destroy();
                return false;
            }
            MapWindowPoints(nullptr, owner, reinterpret_cast<POINT*>(&cell.original), 2);
            cell.target = map->rectangle(cell.target);
            cell.object = parent + offsets[i];
        }
        if (!startButton.create(parent, startId, startTarget, 0x5f9, 0x5fa))
        {
            destroy();
            return false;
        }
        Config::log("native host Start button created HWND=%p", startButton.handle());
        return true;
    }
    const unsigned dialog = finished ? 0x146 : 0x145;
    if (!HostSchemeLayout::rectangle(dialog, finished ? 0x6ac : 0x6f5, buttonTarget))
        return false;
    buttonTarget = map->rectangle(buttonTarget);
    // Keep the chat edit's existing font/frontend geometry; mapping its template
    // rectangle changes its height.
    // Back belongs to the individual dialog. Help and chat belong to their common base.
    const std::pair<unsigned, unsigned> controls[]{
        {0x1b6b, finished ? 0x10528u : 0x3aa8cu}, {0x44b, 0xff28}, {0x6ab, 0x10318}};
    for (size_t i = 0; i < cells.size(); ++i)
    {
        const auto [id, offset] = controls[i];
        auto& cell = cells[i];
        cell.window = GetDlgItem(f<HWND>(parent, 0x20), id);
        if (!IsWindow(cell.window) || GetParent(cell.window) != f<HWND>(parent, 0x20) ||
            !HostSchemeLayout::rectangle(dialog, id, cell.target))
        {
            destroy();
            return false;
        }
        cell.target = map->rectangle(cell.target);
        cell.object = parent + offset;
        GetWindowRect(cell.window, &cell.original);
        MapWindowPoints(
            nullptr, f<HWND>(parent, 0x20), reinterpret_cast<POINT*>(&cell.original), 2);
    }
    if (!button.create(
            parent, id, buttonTarget, finished ? 0x475 : 0x40c, finished ? 0x476 : 0x40d))
    {
        destroy();
        return false;
    }
    if (native && !finished && HostSchemeLayout::rectangle(0x145, 0x6b4, startTarget))
    {
        startTarget = map->rectangle(startTarget);
        if (!startButton.create(parent, startId, startTarget, 0x409, 0x40a))
            Config::log("native Next Round button unavailable; retaining host lamp input");
    }
    Config::log("native Again button created HWND=%p", button.handle());
    return true;
}

void AgainButton::destroy()
{
    layout(false);
    cells = {};
    startButton.destroy();
    button.destroy();
    startArmed = -1;
    lobbyStart = false;
    parent = nullptr;
}

void AgainButton::place(bool visible, bool enabled)
{
    if (!owns(button.handle()) || !parent)
        return;
    if (!visible)
    {
        if (GetWindowLongPtr(button.handle(), GWL_STYLE) & WS_VISIBLE)
            ShowWindow(button.handle(), SW_HIDE);
        layout(false);
        return;
    }
    const bool changedLayout = !layoutApplied;
    layout(true);
    const RECT cell = buttonTarget;
    RECT previous{};
    GetWindowRect(button.handle(), &previous);
    MapWindowPoints(nullptr, f<HWND>(parent, 0x20), reinterpret_cast<POINT*>(&previous), 2);
    if (!EqualRect(&cell, &previous))
        SetWindowPos(button.handle(), HWND_TOP, cell.left, cell.top, cell.right - cell.left,
            cell.bottom - cell.top, SWP_NOACTIVATE);
    const bool changed = changedLayout ||
                         IsWindowEnabled(button.handle()) != (enabled && !confirming) ||
                         !(GetWindowLongPtr(button.handle(), GWL_STYLE) & WS_VISIBLE);
    EnableWindow(button.handle(), enabled && !confirming);
    if (!(GetWindowLongPtr(button.handle(), GWL_STYLE) & WS_VISIBLE))
    {
        SetWindowPos(
            button.handle(), HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        ShowWindow(button.handle(), SW_SHOW);
    }
    if (changed)
        hoverHelp();
}

bool AgainButton::confirmNewMatch()
{
    if (!owns(button.handle()) || !parent || finished || confirming)
        return false;
    auto owner = parent;
    auto hwnd = button.handle();
    const auto title = NativeText::get(0x40c);
    const auto message = NativeText::get(0x40e);
    if (title.empty() || message.empty())
        return false;
    confirming = true;
    EnableWindow(hwnd, FALSE);
    // Original 4AEAB0 constructs CFastMessageBox with flags 34h and treats 6 as Yes.
    // Its stack object fits 1658h; extra zeroed storage keeps native ownership.
    alignas(8) std::array<BYTE, 0x1800> box{};
    using Construct = BYTE*(__stdcall*)(BYTE*, const char*, const char*, unsigned, int, BYTE*);
    using Modal = int(__stdcall*)(BYTE*);
    using Destroy = void(__stdcall*)(BYTE*);
    reinterpret_cast<Construct>(Hooks::address(0x46ba0))(
        box.data(), message.c_str(), title.c_str(), 0x34, 0, owner);
    const int result = reinterpret_cast<Modal>(Hooks::address(0xfd60))(box.data());
    reinterpret_cast<Destroy>(Hooks::address(0x29610))(box.data());
    confirming = false;
    Config::log("native New Match confirmation result=%d", result);
    return result == 6 && parent == owner && owns(hwnd);
}

void AgainButton::placeStart(bool visible, bool armed, bool enabled)
{
    if (!hasStart() || !parent)
        return;
    if (lobbyStart)
        layout(visible);
    if (startArmed != static_cast<int>(armed))
    {
        // A second !start can force readiness. Show Cancel and send !stop instead.
        startButton.label(armed        ? 5
                          : lobbyStart ? 0x5f9
                                       : 0x409,
            armed        ? 5
            : lobbyStart ? 0x5fa
                         : 0x40a);
        startArmed = armed;
    }
    startButton.show(visible, enabled);
}
