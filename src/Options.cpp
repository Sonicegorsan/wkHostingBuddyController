#include "Options.h"
#include "Lobby.h"
#include "Hooks.h"
#include "Config.h"
#include "MenuPolicy.h"
#include "InputModifiers.h"
#include <commctrl.h>
#include <cstring>

namespace
{
    using namespace MenuPolicy;
    BYTE* menu = nullptr;
    HWND window = nullptr;
    constexpr UINT_PTR subclass = 0x48424f, timer = 0x48424f;
    std::array<int, specs.size()> wheels{};
    bool updating = false, pumping = false;
    using Ctor = BYTE*(__stdcall*)(BYTE*, void*);
    using Init = int(__fastcall*)(void*, void*);
    Ctor originalCtor = nullptr;
    Init originalInit = nullptr;

    template <class T> T& field(BYTE* p, unsigned offset)
    {
        return *reinterpret_cast<T*>(p + offset);
    }

    bool valid(size_t index)
    {
        if (!menu || !window || !IsWindow(window) ||
            field<void*>(menu, 0) != Hooks::address(0x25e0f0) || field<int>(menu, 0x140) != 1)
            return false;
        const auto& spec = specs[index];
        auto object = menu + spec.offset;
        const auto hwnd = field<HWND>(object, 0x20);
        if (field<void*>(object, 0) !=
                Hooks::address(spec.frames && spec.rule != R::Objects ? 0x25fc40 : 0x255d80) ||
            !IsWindow(hwnd) || GetDlgCtrlID(hwnd) != static_cast<int>(spec.id))
            return false;
        if (spec.frames)
        {
            const DWORD first = field<DWORD>(object, 0xc4), last = field<DWORD>(object, 0xc8);
            return first && last >= first && last - first == spec.frames * sizeof(DWORD) &&
                   (spec.rule != R::Objects || field<void*>(object, 0x2d8) == nullptr);
        }
        return field<void*>(object, 0x2d8) == Hooks::address(spec.table);
    }

    void enable(bool yes)
    {
        for (size_t i = 0; i < specs.size(); i++)
            if (valid(i))
                field<BYTE>(menu + specs[i].offset, 0x2a8) = yes ? 1 : 0;
    }

    void showCheats()
    {
        if (!valid(0) || !Lobby::menuAllowed())
            return;
        // Read-only native renderer hides this opener when every cheat is off.
        // Our owned HB adapter can enable them, so keep its navigation available.
        auto hwnd = field<HWND>(menu + 0xacc, 0x20);
        if (IsWindow(hwnd) && GetParent(hwnd) == window && GetDlgCtrlID(hwnd) == 0x5b6)
            ShowWindow(hwnd, SW_SHOW);
    }

    void objectsPresentation()
    {
        if (!menu || !Lobby::menuAllowed())
            return;
        const bool mines = (objectMode(Lobby::displayRaw(0x48daf1)) & 1) != 0;
        for (size_t i = 0; i < specs.size(); ++i)
            if ((specs[i].rule == R::Fuse || specs[i].scheme == 0x48daf3) && valid(i))
            {
                const auto hwnd = field<HWND>(menu + specs[i].offset, 0x20);
                if (((GetWindowLongPtr(hwnd, GWL_STYLE) & WS_VISIBLE) != 0) != mines)
                    ShowWindow(hwnd, mines ? SW_SHOW : SW_HIDE);
            }
    }

    void suddenDeathPresentation()
    {
        if (!menu || !Lobby::menuAllowed())
            return;
        const bool show = waterRiseVisible(Lobby::displayRaw(0x48daea));
        for (size_t i = 0; i < specs.size(); ++i)
            if (specs[i].rule == R::WaterRise && valid(i))
            {
                auto object = menu + specs[i].offset;
                const auto hwnd = field<HWND>(object, 0x20);
                field<BYTE>(object, 0x2a8) = show ? 1 : 0;
                EnableWindow(hwnd, show);
                if (((GetWindowLongPtr(hwnd, GWL_STYLE) & WS_VISIBLE) != 0) != show)
                    ShowWindow(hwnd, show ? SW_SHOW : SW_HIDE);
            }
    }

    LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR)
    {
        if (msg == WM_NCDESTROY)
        {
            KillTimer(hwnd, timer);
            RemoveWindowSubclass(hwnd, proc, subclass);
            menu = nullptr;
            window = nullptr;
            wheels = {};
            Config::log("options menu destroyed");
        }
        else if (msg == WM_TIMER && wp == timer)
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
            auto hdr = reinterpret_cast<NMHDR*>(lp);
            // These notifications are the parent's original scheme-byte setters.
            // Intercept them too, so an alternate input path cannot write locally.
            for (const auto& spec : specs)
                if (hdr->idFrom == spec.id && hdr->code == static_cast<UINT>(-10000))
                    return 0;
        }
        else if (msg == WM_COMMAND && LOWORD(wp) == 0x4c0)
        {
            // Hidden native Cancel would restore a snapshot taken at menu entry.
            // Server-confirmed changes must never be rolled back from that snapshot.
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
            Config::log("owned lobby options constructed object=%p", result);
        }
        return result;
    }

    int __fastcall initHook(void* object, void* edx)
    {
        int result = originalInit(object, edx);
        if (object != menu)
            return result;
        window = field<HWND>(menu, 0x20);
        if (!IsWindow(window) || !SetWindowSubclass(window, proc, subclass, 0))
        {
            menu = nullptr;
            window = nullptr;
            return result;
        }
        unsigned validCount = 0;
        for (size_t i = 0; i < specs.size(); i++)
        {
            if (valid(i))
                ++validCount;
            else
                Config::log("options validation failed control=%s", specs[i].name);
        }
        enable(Lobby::menuAllowed());
        objectsPresentation();
        suddenDeathPresentation();
        showCheats();
        SetTimer(window, timer, 100, nullptr);
        Config::log("options initialized mode=%d controls=%u/%u HWND=%p", field<int>(menu, 0x140),
            validCount, static_cast<unsigned>(specs.size()), window);
        return result;
    }
}

void Options::install()
{
    Hooks::prepare(
        0xc5ab0, reinterpret_cast<void*>(ctorHook), reinterpret_cast<void**>(&originalCtor));
    Hooks::prepare(
        0xc6200, reinterpret_cast<void*>(initHook), reinterpret_cast<void**>(&originalInit));
}

void Options::disable()
{
    if (valid(0))
    {
        using Update = int(__stdcall*)(BYTE*);
        reinterpret_cast<Update>(Hooks::address(0xc67e0))(menu);
    }
    enable(false);
}

bool Options::owns(void* object)
{
    return object == menu && valid(0) && Lobby::menuAllowed();
}

void Options::refresh()
{
    if (!menu || !window || !IsWindow(window) || updating || !Lobby::menuAllowed())
        return;
    // Audited stdcall object on stack, RET 4. Read-only flag 1 is preserved:
    // this native updater then reads scheme bytes without normalizing them.
    updating = true;
    using Update = int(__stdcall*)(BYTE*);
    // During a predicted object-mode transition the native updater would first
    // hide/show mine controls from the old confirmed mode, then our overlay
    // would reverse it. Preserve their displayed visibility until the ACK.
    if (Lobby::displayRaw(0x48daf1) == Lobby::confirmedRaw(0x48daf1) &&
        Lobby::displayRaw(0x48daea) == Lobby::confirmedRaw(0x48daea))
        reinterpret_cast<Update>(Hooks::address(0xc67e0))(menu);
    for (size_t i = 0; i < specs.size(); ++i)
        if (valid(i))
        {
            const auto& s = specs[i];
            auto object = menu + s.offset;
            const int raw = Lobby::displayRaw(s.scheme);
            if (s.frames && s.rule != R::Objects)
            {
                int index = s.rule == R::Percent          ? raw / 10
                            : s.rule == R::NoCratesToggle ? (raw != 255)
                                                          : raw;
                if (s.kind == K::Wins && s.rule == R::Common)
                    index = static_cast<int>(std::upper_bound(Settings::wins.begin(),
                                                 Settings::wins.end(), raw) -
                                             Settings::wins.begin()) -
                            1;
                if (index >= 0 && index < s.frames)
                {
                    field<int>(object, 0x148) = index;
                    field<int>(object, 0xd0) = index;
                }
            }
            else
            {
                field<int>(object, 0x2dc) =
                    s.rule == R::Objects ? objectCount(objectIndex(raw)) : displayed(s, raw);
                if (s.rule == R::Objects)
                {
                    field<int>(object, 0x148) = objectMode(raw);
                    field<int>(object, 0xd0) = objectMode(raw);
                }
            }
            field<int>(object, 0xdc) = 0;
            field<int>(object, 0xe0) = 0;
            InvalidateRect(field<HWND>(object, 0x20), nullptr, FALSE);
        }
    enable(true);
    objectsPresentation();
    suddenDeathPresentation();
    showCheats();
    InvalidateRect(window, nullptr, FALSE);
    updating = false;
    Config::log("options refreshed from received scheme");
}

bool Options::input(void* object, UINT flags, int direction, int delta)
{
    if (!menu)
        return false;
    for (size_t i = 0; i < specs.size(); i++)
    {
        const auto& spec = specs[i];
        if (object != menu + spec.offset)
            continue;
        if (!valid(i) || !Lobby::menuAllowed())
        {
            enable(false);
            return true;
        }
        // Also gate input synchronously: a stale painted water button cannot submit
        // an edit after the visible sudden-death mode has switched to round end.
        if (spec.rule == R::WaterRise && !waterRiseVisible(Lobby::displayRaw(0x48daea)))
            return true;
        const int raw = Lobby::requestedRaw(spec.scheme);
        std::array<int, 14> table{};
        if (spec.count)
            memcpy(table.data(), Hooks::address(spec.table), spec.count * sizeof(int));
        const bool wrap = direction != 0;
        int steps = direction;
        if (!direction)
        {
            auto& remainder = wheels[i];
            remainder += static_cast<short>(delta);
            steps = remainder / WHEEL_DELTA;
            remainder %= WHEEL_DELTA;
        }
        int desired = displayed(spec, raw);
        for (int j = 0; j < (steps < 0 ? -steps : steps); j++)
        {
            auto next = choose(spec, expectedByte(desired), table.data(), steps > 0 ? 1 : -1,
                InputModifiers::fine(flags), wrap);
            if (!next)
            {
                Config::log("options unsupported value control=%s raw=%d", spec.name, raw);
                return true;
            }
            desired = *next;
        }
        if (desired == displayed(spec, raw))
            return true;
        const auto text = command(spec, desired);
        if (text)
            Lobby::menuRequest(spec.name, *text, spec.scheme, expectedByte(desired),
                !direction  ? Lobby::Feedback::Silent
                : steps < 0 ? Lobby::Feedback::RightClick
                            : Lobby::Feedback::LeftClick);
        else
        {
            Config::log("options no verified command control=%s desired=%d", spec.name, desired);
            Lobby::menuNotice("HBC: no verified HB command for this mode; nothing sent.");
        }
        return true;
    }
    return false;
}
