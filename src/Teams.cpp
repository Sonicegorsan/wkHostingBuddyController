#include "Teams.h"
#include "TeamPolicy.h"
#include "Lobby.h"
#include "Hooks.h"
#include "Config.h"
#include "FrontendMetrics.h"
#include "UiFeedback.h"
#include <windows.h>
#include <commctrl.h>
#include <array>
#include <cstring>

namespace
{
    using TeamPolicy::Kind;

    struct Spec
    {
        unsigned offset, id, row;
        Kind kind;
    };

    constexpr std::array<Spec, 18> specs{
        {{0x3d4ac, 0x1b67, 0, Kind::Worms}, {0x3d5c4, 0x1b68, 0, Kind::Handicap},
            {0x3d6dc, 0x5f9, 0, Kind::Colour}, {0x3d164, 0x1b64, 1, Kind::Worms},
            {0x3d27c, 0x1b65, 1, Kind::Handicap}, {0x3d394, 0x1b66, 1, Kind::Colour},
            {0x3ce1c, 0x1b61, 2, Kind::Worms}, {0x3cf34, 0x1b62, 2, Kind::Handicap},
            {0x3d04c, 0x1b63, 2, Kind::Colour}, {0x3cad4, 0x1b5e, 3, Kind::Worms},
            {0x3cbec, 0x1b5f, 3, Kind::Handicap}, {0x3cd04, 0x1b60, 3, Kind::Colour},
            {0x3c78c, 0x1b5b, 4, Kind::Worms}, {0x3c8a4, 0x1b5c, 4, Kind::Handicap},
            {0x3c9bc, 0x1b5d, 4, Kind::Colour}, {0x3c55c, 0x1b58, 5, Kind::Worms},
            {0x3c444, 0x1b59, 5, Kind::Handicap}, {0x3c674, 0x1b5a, 5, Kind::Colour}}};
    BYTE* screen = nullptr;
    constexpr UINT_PTR tag = 0x484254;
    std::array<int, 18> wheels{};
    std::array<std::string, 18> originalSprites{};
    std::array<bool, 18> hovered{}, hoverLogged{};
    std::array<std::optional<int>, 18> shown{};
    std::array<BYTE*, 2> borders{}; // 56x18 worm count; 18x18 handicap/colour.
    std::array<SIZE, 2> borderSizes{};
    std::array<bool, 2> borderSizeLogged{};
    using LoadSprite = void*(__thiscall*)(void*, const char*);
    LoadSprite originalLoadSprite = nullptr;
    using Paint = void(__thiscall*)(void*, void*);
    Paint originalPaint = nullptr;

    template <class T> T& field(BYTE* p, unsigned off)
    {
        return *reinterpret_cast<T*>(p + off);
    }

    bool valid(size_t i)
    {
        if (!screen || field<void*>(screen, 0) != Hooks::address(0x25c810))
            return false;
        const auto& s = specs[i];
        auto object = screen + s.offset;
        auto hwnd = field<HWND>(object, 0x20);
        return field<void*>(object, 0) == Hooks::address(0x25d5e0) && IsWindow(hwnd) &&
               GetParent(hwnd) == field<HWND>(screen, 0x20) &&
               GetDlgCtrlID(hwnd) == static_cast<int>(s.id);
    }

    std::optional<TeamPolicy::Target> target(unsigned row)
    {
        std::array<bool, 6> active{};
        for (unsigned i = 0; i < 6; ++i)
            active[i] = *Hooks::address(0x478120 + i * 0xd7b) != 0;
        return TeamPolicy::target(row, active);
    }

    const char* kindName(Kind kind)
    {
        return kind == Kind::Worms ? "worms" : kind == Kind::Handicap ? "handicap" : "colour";
    }

    std::string teamSprite(Kind kind, int raw, bool button)
    {
        std::string name;
        if (kind == Kind::Worms)
        {
            if (raw < 1 || raw > 8)
                return {};
            name = "wormsinteam\\" + std::to_string(raw);
        }
        else if (kind == Kind::Handicap)
        {
            if (raw != 0 && raw != 1 && raw != 255)
                return {};
            name = std::string("handicap\\") + (raw == 255    ? "minus"
                                                   : raw == 1 ? "plus"
                                                              : "normal");
        }
        else
        {
            if (raw < 0 || raw > 5)
                return {};
            constexpr int allies[] = {2, 1, 3, 4, 6, 5};
            name = "allies\\ally" + std::to_string(allies[raw]);
        }
        return "graphics\\hostjoinscreen\\" + name + (button ? "_btn.bmp" : ".bmp");
    }

    void* __fastcall loadSpriteHook(BYTE* object, void*, const char* name)
    {
        // Native client team renderers load plain bitmaps on received updates.
        // Replace only the eighteen verified children in our owned live lobby.
        // 4463A0 is thiscall/RET 4; it owns bitmap and CString lifetime and resizing.
        size_t index = specs.size();
        std::string replacement;
        if (screen && Lobby::menuAllowed(screen) && name)
        {
            for (size_t i = 0; i < specs.size(); ++i)
            {
                if (object != screen + specs[i].offset || !valid(i))
                    continue;
                constexpr int candidates[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 255};
                for (int raw : candidates)
                {
                    const auto plain = teamSprite(specs[i].kind, raw, false);
                    if (!plain.empty() && std::strcmp(name, plain.c_str()) == 0)
                    {
                        index = i;
                        const auto team = target(specs[i].row);
                        const DWORD base = specs[i].kind == Kind::Worms      ? 0x478094
                                           : specs[i].kind == Kind::Handicap ? 0x478095
                                                                             : 0x477ffd;
                        const int displayed =
                            team ? static_cast<int>(Lobby::displayRaw(base + team->slot * 0xd7b))
                                 : raw;
                        replacement = teamSprite(specs[i].kind, displayed, true);
                        if (replacement.empty())
                            replacement = teamSprite(specs[i].kind, raw, true);
                        shown[i] = displayed;
                        break;
                    }
                }
                break;
            }
        }
        // Copy before the loader updates its retained CString: reload callers may
        // pass a pointer to that object's previous filename.
        if (index != specs.size())
            originalSprites[index] = name;
        auto result = originalLoadSprite(object, replacement.empty() ? name : replacement.c_str());
        if (index != specs.size())
        {
            // The static-image loader sets transparent blitting (+E4=1). Native host
            // buttons use opaque blitting, preserving the bitmap's black background.
            field<DWORD>(object, 0xe4) = 0;
            InvalidateRect(field<HWND>(object, 0x20), nullptr, FALSE);
            Config::log("team frame kind=%s row=%u sprite=%s", kindName(specs[index].kind),
                specs[index].row, replacement.c_str());
        }
        return result;
    }

    void surfaceCall(BYTE* surface, unsigned slot, bool key)
    {
        // These native surface virtuals return status through EDX, not EAX.
        // See native 4CF680: +1C takes (0,10h), RET 8; +18 releases, RET 0.
        DWORD status = 0;
        auto output = &status;
        auto call = field<BYTE**>(surface, 0)[slot / 4];
        if (key)
        {
            __asm__ volatile("push $0x10\n\tpush $0\n\tcall *%[call]"
                : "+c"(surface), "+d"(output)
                : [call] "r"(call)
                : "eax", "memory", "cc");
        }
        else
        {
            __asm__ volatile("call *%[call]"
                : "+c"(surface), "+d"(output)
                : [call] "r"(call)
                : "eax", "memory", "cc");
        }
    }

    void releaseBorder(BYTE*& border)
    {
        if (!border)
            return;
        auto surface = field<BYTE*>(border, 4);
        if (surface)
            surfaceCall(surface, 0x18, false);
        using Destroy = void(__thiscall*)(void*, unsigned);
        reinterpret_cast<Destroy>(field<BYTE**>(border, 0)[0])(border, 1);
        border = nullptr;
    }

    bool loadBorder(size_t i, SIZE target = {})
    {
        using Convert = BYTE*(__stdcall*)(HBITMAP);
        const char* names[] = {
            "graphics\\buttonborders\\5618.bmp", "graphics\\buttonborders\\1818.bmp"};
        auto image = static_cast<HBITMAP>(LoadImageA(GetModuleHandleA(nullptr), names[i],
            IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE | LR_CREATEDIBSECTION));
        if (!image)
        {
            Config::log("team hover border missing sprite=%s", names[i]);
            return false;
        }
        if (target.cx && (!FrontendMetrics::fitIndexed(image, target)))
        {
            DeleteObject(image);
            return false;
        }
        BITMAP bitmap{};
        if (!GetObject(image, sizeof(bitmap), &bitmap) || bitmap.bmWidth <= 0 ||
            bitmap.bmHeight <= 0)
        {
            DeleteObject(image);
            return false;
        }
        auto border = reinterpret_cast<Convert>(Hooks::address(0xcf820))(image);
        if (!border)
        {
            DeleteObject(image);
            return false;
        }
        auto surface = field<BYTE*>(border, 4);
        if (surface)
            surfaceCall(surface, 0x1c, true);
        releaseBorder(borders[i]);
        borders[i] = border;
        borderSizes[i] = {bitmap.bmWidth, bitmap.bmHeight};
        Config::log("team hover border loaded sprite=%s size=%ldx%ld", names[i], bitmap.bmWidth,
            bitmap.bmHeight);
        return true;
    }

    void loadBorders()
    {
        for (size_t i = 0; i < borders.size(); ++i)
            loadBorder(i);
    }

    void freeBorders()
    {
        for (auto& border : borders)
            releaseBorder(border);
        borderSizes = {};
        borderSizeLogged = {};
    }

    void* renderHover(BYTE* border, void* destination, BYTE* control)
    {
        // Native 409890: EAX=border resource, ECX=render destination, one coordinate
        // record on stack, RET 4. It preserves EBX/ESI/EDI/EBP and reads only the
        // control's clip/destination rectangles. Its cache writes include +13C,
        // beyond this 118-byte static class, so give it a padded scratch record.
        // No virtual CWnd methods are called on this record.
        std::array<DWORD, 0x140 / 4> coordinates{};
        std::memcpy(coordinates.data(), control, 0x118);
        auto data = coordinates.data();
        auto call = Hooks::address(0x9890);
        void* result = border;
        __asm__ volatile("push %[data]\n\tcall *%[call]"
            : "+a"(result), "+c"(destination)
            : [data] "r"(data), [call] "r"(call)
            : "edx", "memory", "cc");
        return result;
    }

    void __fastcall paintHook(BYTE* render, void*, void* destination)
    {
        originalPaint(render, destination);
        if (!screen || !Lobby::menuAllowed(screen))
            return;
        for (size_t i = 0; i < specs.size(); ++i)
        {
            auto object = screen + specs[i].offset;
            if (render != object + 0x54 || !hovered[i] || !valid(i))
                continue;
            const size_t borderIndex = specs[i].kind == Kind::Worms ? 0 : 1;
            auto border = borders[borderIndex];
            // Match native clipping and parent enable state while modal menus are open.
            if (!border || field<DWORD>(render, 0x84) ||
                !IsWindowVisible(field<HWND>(object, 0x20)) ||
                !IsWindowEnabled(field<HWND>(screen, 0x20)))
                return;
            // The software branch of 409890 copies the destination rectangle's extent
            // from our border bitmap. +A0/+A4 are destination coordinates in its other
            // branch, not dimensions. Bound only the extent that can overread pixels.
            const long long clippedWidth =
                static_cast<long long>(field<int>(object, 0x68)) - field<int>(object, 0x60);
            const long long clippedHeight =
                static_cast<long long>(field<int>(object, 0x6c)) - field<int>(object, 0x64);
            if (clippedWidth > 0 && clippedWidth <= 2048 && clippedHeight > 0 &&
                clippedHeight <= 2048 &&
                (clippedWidth != borderSizes[borderIndex].cx ||
                    clippedHeight != borderSizes[borderIndex].cy))
            {
                if (loadBorder(borderIndex,
                        {static_cast<LONG>(clippedWidth), static_cast<LONG>(clippedHeight)}))
                    border = borders[borderIndex];
            }
            if (clippedWidth <= 0 || clippedHeight <= 0 ||
                clippedWidth > borderSizes[borderIndex].cx ||
                clippedHeight > borderSizes[borderIndex].cy)
            {
                if (!borderSizeLogged[borderIndex])
                {
                    Config::log("team hover border skipped: extent=%lldx%lld bitmap=%ldx%ld",
                        clippedWidth, clippedHeight, borderSizes[borderIndex].cx,
                        borderSizes[borderIndex].cy);
                    borderSizeLogged[borderIndex] = true;
                }
                return;
            }
            renderHover(border, destination, object);
            if (!hoverLogged[i])
            {
                Config::log("team native hover painted kind=%s row=%u", kindName(specs[i].kind),
                    specs[i].row);
                hoverLogged[i] = true;
            }
            return;
        }
    }

    void setHover(size_t index, bool on)
    {
        if (hovered[index] == on)
            return;
        hovered[index] = on;
        hoverLogged[index] = false;
        auto object = screen + specs[index].offset;
        // Native button state setter 4CEDF0 dirties these presentation cache fields.
        field<DWORD>(object, 0xdc) = 0;
        field<DWORD>(object, 0xe0) = 0;
        InvalidateRect(field<HWND>(object, 0x20), nullptr, FALSE);
    }

    LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR index)
    {
        if (msg == WM_NCDESTROY)
        {
            if (index < hovered.size())
                hovered[index] = false;
            RemoveWindowSubclass(hwnd, proc, tag);
        }
        else if ((msg == WM_MOUSEMOVE || msg == WM_MOUSELEAVE) && index < specs.size() &&
                 valid(index))
        {
            const bool on = msg == WM_MOUSEMOVE && Lobby::menuAllowed(screen) &&
                            target(specs[index].row) && IsWindowEnabled(field<HWND>(screen, 0x20));
            setHover(index, on);
            if (on)
            {
                TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&track);
            }
        }
        else if (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN || msg == WM_LBUTTONDBLCLK ||
                 msg == WM_RBUTTONDBLCLK || msg == WM_MOUSEWHEEL)
        {
            if (index >= specs.size() || !valid(index) || !Lobby::menuAllowed(screen))
                return 0;
            const auto& s = specs[index];
            const auto team = target(s.row);
            if (!team)
                return 0;
            int direction = msg == WM_RBUTTONDOWN || msg == WM_RBUTTONDBLCLK ? -1 : 1;
            int steps = direction;
            if (msg == WM_MOUSEWHEEL)
            {
                auto& remainder = wheels[index];
                remainder += GET_WHEEL_DELTA_WPARAM(wp);
                if (remainder < WHEEL_DELTA && remainder > -WHEEL_DELTA)
                    return 0;
                steps = remainder / WHEEL_DELTA;
                direction = steps > 0 ? 1 : -1;
                remainder %= WHEEL_DELTA;
            }
            const DWORD base = s.kind == Kind::Worms      ? 0x478094
                               : s.kind == Kind::Handicap ? 0x478095
                                                          : 0x477ffd;
            const DWORD rva = base + team->slot * 0xd7b;
            const int raw = Lobby::requestedRaw(rva);
            std::optional<int> desired = raw;
            for (int step = 0; step < (steps < 0 ? -steps : steps); ++step)
            {
                desired = TeamPolicy::choose(s.kind, *desired, direction, msg != WM_MOUSEWHEEL);
                if (!desired)
                    return 0;
            }
            if (!desired)
                return 0;
            // Native clicks keep their feedback even at a clamped worm-count endpoint.
            // Wheel attempts remain silent, and unchanged values send no command.
            // Native team controls use the ordinary selection sound for either button.
            if (msg != WM_MOUSEWHEEL)
                UiFeedback::click(false);
            if (*desired == raw)
                return 0;
            const auto text = TeamPolicy::command(s.kind, team->number, *desired);
            const char* kind = s.kind == Kind::Worms      ? "worms"
                               : s.kind == Kind::Handicap ? "handicap"
                                                          : "colour";
            const std::string name = "team " + std::to_string(team->number) + " " + kind;
            Config::log("team input row=%u slot=%u current=%d desired=%d direction=%d", s.row,
                team->slot, raw, *desired, direction);
            if (text)
                Lobby::menuRequest(name.c_str(), *text, rva, *desired, Lobby::Feedback::Silent);
            return 0;
        }
        return DefSubclassProc(hwnd, msg, wp, lp);
    }
}

void Teams::disable()
{
    for (size_t i = 0; i < specs.size(); ++i)
        if (valid(i))
        {
            auto object = screen + specs[i].offset;
            TRACKMOUSEEVENT track{
                sizeof(track), TME_CANCEL | TME_LEAVE, field<HWND>(object, 0x20), 0};
            TrackMouseEvent(&track);
            RemoveWindowSubclass(field<HWND>(object, 0x20), proc, tag);
            if (!originalSprites[i].empty() && originalLoadSprite)
            {
                const auto team = target(specs[i].row);
                const DWORD base = specs[i].kind == Kind::Worms      ? 0x478094
                                   : specs[i].kind == Kind::Handicap ? 0x478095
                                                                     : 0x477ffd;
                const auto accepted =
                    team ? teamSprite(
                               specs[i].kind, Lobby::confirmedRaw(base + team->slot * 0xd7b), false)
                         : originalSprites[i];
                originalLoadSprite(object, accepted.c_str());
                InvalidateRect(field<HWND>(object, 0x20), nullptr, FALSE);
            }
        }
    screen = nullptr;
    wheels = {};
    originalSprites = {};
    hovered = {};
    hoverLogged = {};
    shown = {};
    freeBorders();
}

void Teams::install()
{
    Hooks::prepare(0x463a0, reinterpret_cast<void*>(loadSpriteHook),
        reinterpret_cast<void**>(&originalLoadSprite));
    Hooks::prepare(
        0xbfc0, reinterpret_cast<void*>(paintHook), reinterpret_cast<void**>(&originalPaint));
}

void Teams::refresh()
{
    if (!screen || !Lobby::menuAllowed(screen))
        return;
    for (size_t i = 0; i < specs.size(); ++i)
        if (valid(i))
        {
            const auto team = target(specs[i].row);
            auto window = field<HWND>(screen + specs[i].offset, 0x20);
            if (((GetWindowLongPtr(window, GWL_STYLE) & WS_VISIBLE) != 0) != team.has_value())
                ShowWindow(window, team ? SW_SHOW : SW_HIDE);
            if (!team)
                continue;
            const DWORD base = specs[i].kind == Kind::Worms      ? 0x478094
                               : specs[i].kind == Kind::Handicap ? 0x478095
                                                                 : 0x477ffd;
            const int raw = Lobby::displayRaw(base + team->slot * 0xd7b);
            if (shown[i] == raw)
                continue;
            const auto name = teamSprite(specs[i].kind, raw, false);
            if (!name.empty())
            {
                loadSpriteHook(screen + specs[i].offset, nullptr, name.c_str());
                shown[i] = raw;
            }
        }
}

void Teams::bind(void* object)
{
    disable();
    screen = static_cast<BYTE*>(object);
    if (!Lobby::menuAllowed(object))
    {
        screen = nullptr;
        return;
    }
    unsigned count = 0;
    for (size_t i = 0; i < specs.size(); ++i)
        if (valid(i) &&
            SetWindowSubclass(field<HWND>(screen + specs[i].offset, 0x20), proc, tag, i))
            ++count;
    Config::log("team controls validated=%u/18", count);
    if (count != specs.size())
    {
        disable();
        return;
    }
    loadBorders();
    // The first client rendering already happened before creator confirmation.
    // Reuse exactly the same loader once to show the current confirmed value.
    auto load = reinterpret_cast<LoadSprite>(Hooks::address(0x463a0));
    for (size_t i = 0; i < specs.size(); ++i)
    {
        const auto team = target(specs[i].row);
        if (!team)
            continue;
        const DWORD base = specs[i].kind == Kind::Worms      ? 0x478094
                           : specs[i].kind == Kind::Handicap ? 0x478095
                                                             : 0x477ffd;
        const auto sprite =
            teamSprite(specs[i].kind, *Hooks::address(base + team->slot * 0xd7b), false);
        if (!sprite.empty())
            load(screen + specs[i].offset, sprite.c_str());
    }
}
