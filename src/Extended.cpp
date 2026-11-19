#include "Extended.h"
#include "ExtendedPolicy.h"
#include "Lobby.h"
#include "Options.h"
#include "Hooks.h"
#include "Config.h"
#include "UiFeedback.h"
#include "FrontendMetrics.h"
#include <windows.h>
#include <commctrl.h>
#include <cstring>

namespace
{
    using namespace ExtendedPolicy;
    BYTE* menu = nullptr;
    HWND window = nullptr;
    BYTE* layoutMenu = nullptr;
    HWND layoutWindow = nullptr;
    bool updating = false, pumping = false, controlsBound = false;
    std::array<bool, specs.size()> dirty{};
    constexpr UINT_PTR tag = 0x484245;
    constexpr UINT_PTR layoutTag = 0x484246;
    constexpr UINT layoutMessage = WM_APP + 0x351;
    constexpr UINT bindMessage = WM_APP + 0x352;
    constexpr DWORD scheme = 0x48dc04;
    constexpr unsigned inputBase = 0x4e20, resetBase = 0x55f0;
    using Ctor = BYTE*(__stdcall*)(BYTE*, void*);
    using Init = int(__fastcall*)(void*, void*);
    using Category = void(__fastcall*)(void*, void*);
    Ctor originalCtor = nullptr;
    Init originalInit = nullptr;
    Category originalCategory = nullptr;

    template <class T> T& field(BYTE* p, unsigned off)
    {
        return *reinterpret_cast<T*>(p + off);
    }

    bool validMenu(BYTE* owner, HWND root)
    {
        if (!owner || !IsWindow(root) || field<HWND>(owner, 0x20) != root ||
            field<void*>(owner, 0) != Hooks::address(0x2503c0))
            return false;
        const auto first = field<uintptr_t>(owner, 0xa6c), end = field<uintptr_t>(owner, 0xa70);
        return first && end >= first && end - first == 71 * sizeof(void*);
    }

    bool valid()
    {
        return validMenu(menu, window) && field<int>(menu, 0x140) == 1;
    }

    BYTE* checkedDescriptor(BYTE* owner, HWND root, size_t i)
    {
        if (!validMenu(owner, root) || i >= specs.size())
            return nullptr;
        const auto& s = specs[i];
        auto d = field<BYTE**>(owner, 0xa6c)[s.index];
        if (!d || field<void*>(d, 0) != Hooks::address(s.vtable) ||
            field<unsigned>(d, 8) != s.index || field<unsigned>(d, 0x1c) != s.offset ||
            field<unsigned>(d, 0x10) != s.page)
            return nullptr;
        const auto input = field<HWND>(d + s.input, 0x20), reset = field<HWND>(d + s.reset, 0x20);
        if (!IsWindow(input) || GetParent(input) != root ||
            GetDlgCtrlID(input) != static_cast<int>(inputBase + s.index) || !IsWindow(reset) ||
            GetParent(reset) != root ||
            GetDlgCtrlID(reset) != static_cast<int>(resetBase + s.index))
            return nullptr;
        const DWORD childVtable = numeric(s) ? 0x24a320 : combo(s) ? 0x24d1d0 : 0x25f2c0;
        if (field<void*>(d + s.input, 0) != Hooks::address(childVtable) ||
            field<void*>(d + s.reset, 0) != Hooks::address(0x25f7f0))
            return nullptr;
        return d;
    }

    BYTE* descriptor(size_t i)
    {
        if (!valid())
            return nullptr;
        auto d = checkedDescriptor(menu, window, i);
        return d && field<int>(d, 0x14) == 1 ? d : nullptr;
    }

    void repairRows(const FrontendRules::Layout& calibration)
    {
        if (!validMenu(layoutMenu, layoutWindow))
            return;
        const auto map = &calibration;
        if (map->observed.right - map->observed.left == map->source.right - map->source.left &&
            map->observed.bottom - map->observed.top == map->source.bottom - map->source.top)
            return;
        unsigned count = 0;
        for (size_t i = 0; i < specs.size(); ++i)
        {
            auto d = checkedDescriptor(layoutMenu, layoutWindow, i);
            if (!d)
                continue;
            const auto& s = specs[i];
            auto label = d + (s.width == 4 ? 0x2c : 0x28);
            const auto h = field<HWND>(label, 0x20);
            RECT r{};
            if (!IsWindow(h) || GetParent(h) != layoutWindow || !GetWindowRect(h, &r))
                continue;
            MapWindowPoints(nullptr, layoutWindow, reinterpret_cast<POINT*>(&r), 2);
            // Descriptor initialization 453740/451AB0 uses native 20-pixel rows and
            // labels 475/375 wide. Only repair that exact unscaled geometry; never
            // scale a page that wkSuperFrontend has already placed correctly.
            if (r.left != 20 || r.bottom - r.top != 20 ||
                (r.right - r.left != 475 && r.right - r.left != 375))
                continue;
            const auto move = [&](BYTE* child, bool bitmap) {
                auto hwnd = field<HWND>(child, 0x20);
                RECT old{};
                if (!IsWindow(hwnd) || GetParent(hwnd) != layoutWindow ||
                    !GetWindowRect(hwnd, &old))
                    return;
                MapWindowPoints(nullptr, layoutWindow, reinterpret_cast<POINT*>(&old), 2);
                // reset.bmp can already be enlarged and centered by wkSuperFrontend.
                // Its old top is then NOT the row coordinate. Anchor to the label row.
                auto next = bitmap
                                ? FrontendRules::bitmapCell(*map, {600, r.top + 1, 621, r.top + 22},
                                      {old.right - old.left, old.bottom - old.top})
                                : map->rectangle(old);
                MoveWindow(hwnd, next.left, next.top, next.right - next.left,
                    next.bottom - next.top, FALSE);
            };
            move(label, false);
            move(d + s.input, false);
            move(d + s.reset, true);
            ++count;
        }
        if (count)
        {
            InvalidateRect(layoutWindow, nullptr, FALSE);
            Config::log("extended classic descriptor geometry repaired mode=%d controls=%u",
                field<int>(layoutMenu, 0x140), count);
        }
    }

    void repairLayout()
    {
        if (!validMenu(layoutMenu, layoutWindow))
            return;
        if (const auto map = FrontendMetrics::layout(layoutWindow, 0x135e, 0x64))
            repairRows(*map);
    }

    void bindOwnedControls();

    LRESULT CALLBACK layoutParent(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR)
    {
        if (msg == WM_NCDESTROY)
        {
            KillTimer(hwnd, layoutTag);
            RemoveWindowSubclass(hwnd, layoutParent, layoutTag);
            if (hwnd == layoutWindow)
            {
                if (menu == layoutMenu)
                {
                    menu = nullptr;
                    window = nullptr;
                    controlsBound = false;
                    dirty = {};
                }
                layoutWindow = nullptr;
                layoutMenu = nullptr;
            }
        }
        else if (hwnd == layoutWindow && (msg == bindMessage || msg == layoutMessage ||
                                             (msg == WM_TIMER && wp == layoutTag)))
        {
            // Another frontend may replace OnInitDialog instead of chaining it. The
            // still-owned category callback schedules this after native construction.
            bindOwnedControls();
            repairLayout();
            return 0;
        }
        return DefSubclassProc(hwnd, msg, wp, lp);
    }

    void scheduleBindings(void* object)
    {
        if (object != layoutMenu)
            return;
        auto root = field<HWND>(layoutMenu, 0x20);
        if (!validMenu(layoutMenu, root))
            return;
        if (!SetWindowSubclass(root, layoutParent, layoutTag, 0))
            return;
        layoutWindow = root;
        SetTimer(root, layoutTag, 100, nullptr);
        PostMessage(root, bindMessage, 0, 0);
    }

    uint32_t raw(size_t i, bool defaults = false)
    {
        uint32_t value = 0;
        const auto& s = specs[i];
        memcpy(&value, Hooks::address((defaults ? 0x249ab8 : scheme) + s.offset), s.width);
        return value;
    }

    void enable(size_t i, bool yes)
    {
        auto d = descriptor(i);
        if (!d)
            return;
        const auto& s = specs[i];
        auto input = d + s.input;
        // Presentation only; descriptor+14 and dialog+140 stay native readonly 1.
        if (numeric(s))
            field<BYTE>(input, 0x10c) = yes ? 0 : 1;
        else if (combo(s))
            field<BYTE>(input, 0x419) = yes ? 0 : 1;
        else
            field<BYTE>(input, 0x140) = yes ? 1 : 0;
        const auto inputWindow = field<HWND>(input, 0x20);
        if (bool(IsWindowEnabled(inputWindow)) != yes)
            EnableWindow(inputWindow, yes);
        field<int>(d + s.reset, 0x584) = yes ? 1 : 0;
        const auto resetWindow = field<HWND>(d + s.reset, 0x20);
        if (bool(IsWindowEnabled(resetWindow)) != yes)
            EnableWindow(resetWindow, yes);
    }

    void resetPresentation(size_t i, std::optional<uint32_t> value)
    {
        auto d = descriptor(i);
        if (!d)
            return;
        const auto& s = specs[i];
        const auto input = field<HWND>(d + s.input, 0x20), reset = field<HWND>(d + s.reset, 0x20);
        const bool show =
            (GetWindowLongPtr(input, GWL_STYLE) & WS_VISIBLE) && (!value || *value != raw(i, true));
        if (((GetWindowLongPtr(reset, GWL_STYLE) & WS_VISIBLE) != 0) != show)
            ShowWindow(reset, show ? SW_SHOW : SW_HIDE);
    }

    void draftColour(size_t i, bool good);

    void present(size_t i)
    {
        auto d = descriptor(i);
        if (!d)
            return;
        const auto& s = specs[i];
        auto input = d + s.input;
        auto hwnd = field<HWND>(input, 0x20);
        const bool focused = numeric(s) && GetFocus() == hwnd;
        const auto predicted = Lobby::displayRaw(scheme + s.offset, s.width);
        char before[64]{}, after[64]{};
        std::array<DWORD, 6> selection{};
        if (focused)
        {
            GetWindowTextA(hwnd, before, sizeof(before));
            memcpy(selection.data(), input + 0x158, sizeof(selection));
        }
        // Audited descriptor virtual+10 renders received data without scheme writes.
        using Render = int(__thiscall*)(BYTE*);
        const auto render = field<Render*>(d, 0)[4];
        // A native render includes ShowWindow(reset) from confirmed bytes. Avoid
        // temporarily hiding the focused Tab stop before restoring its prediction.
        if (predicted == raw(i))
            render(d);
        if (predicted != raw(i) && ExtendedPolicy::valid(s, predicted))
        {
            auto input = d + s.input;
            auto hwnd = field<HWND>(input, 0x20);
            if (numeric(s))
            {
                draftColour(i, true);
                auto text = argument(s, predicted);
                if (text)
                {
                    if (fixed(s))
                    {
                        char native[64]{};
                        snprintf(native, sizeof(native), "%.5f",
                            static_cast<double>(signedValue(s, predicted)) / 65536.0);
                        *text = native;
                    }
                    SetWindowTextA(hwnd, text->c_str());
                }
            }
            else if (combo(s))
            {
                auto index = selectionIndex(s, predicted);
                if (index)
                {
                    // Use window messaging rather than an unaudited formatter ABI.
                    SendMessage(hwnd, CB_SETCURSEL, *index, 0);
                }
            }
            else
            {
                const int check = s.kind == Kind::TriState && predicted == 128 ? BST_INDETERMINATE
                                  : s.kind == Kind::BiasedToggle
                                      ? (predicted == 0 ? BST_CHECKED : BST_UNCHECKED)
                                  : predicted ? BST_CHECKED
                                              : BST_UNCHECKED;
                SendMessage(hwnd, BM_SETCHECK, check, 0);
            }
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        enable(i, Lobby::menuAllowed() && ExtendedPolicy::valid(specs[i], raw(i)));
        resetPresentation(i, predicted);
        if (focused)
        {
            GetWindowTextA(hwnd, after, sizeof(after));
            if (strcmp(before, after) == 0)
                memcpy(input + 0x158, selection.data(), sizeof(selection));
        }
    }

    bool request(size_t i, uint32_t desired)
    {
        const auto& s = specs[i];
        const auto text = command(s, desired);
        if (!text || desired == Lobby::requestedRaw(scheme + s.offset, s.width))
            return false;
        return Lobby::menuRequest(s.name, *text, scheme + s.offset, static_cast<int>(desired),
            Lobby::Feedback::Silent, s.width);
    }

    std::optional<uint32_t> nativeParse(size_t i)
    {
        auto d = descriptor(i);
        if (!d || !numeric(specs[i]))
            return std::nullopt;
        const auto& s = specs[i];
        auto input = d + s.input;
        if (GetWindowTextLengthA(field<HWND>(input, 0x20)) >= 64)
            return std::nullopt;
        // Audited native pure readers: stdcall(edit,out,type,min,max), RET 14h.
        // Output is a local variable; none of these readers writes scheme globals.
        const DWORD rva = s.kind == Kind::SignedFixed ? 0x560b0
                          : s.kind == Kind::Signed    ? 0x550b0
                          : s.width == 4              ? 0x546d0
                          : s.width == 2              ? 0x555f0
                                                      : 0x54b50;
        using Read = unsigned char(__stdcall*)(BYTE*, uint32_t*, int, unsigned, unsigned);
        const unsigned minimum = s.width == 4   ? field<unsigned>(d, 0x24)
                                 : s.width == 2 ? field<unsigned short>(d, 0x24)
                                                : field<BYTE>(d, 0x24);
        const unsigned maximum = s.width == 4   ? field<unsigned>(d, 0x28)
                                 : s.width == 2 ? field<unsigned short>(d, 0x26)
                                                : field<BYTE>(d, 0x25);
        uint32_t value = 0;
        const bool parsed = reinterpret_cast<Read>(Hooks::address(rva))(
                                input, &value, field<int>(d, 0x20), minimum, maximum) != 0;
        return parsed && ExtendedPolicy::valid(s, value) ? std::optional<uint32_t>{value}
                                                         : std::nullopt;
    }

    void draftColour(size_t i, bool good)
    {
        auto d = descriptor(i);
        if (!d)
            return;
        const auto& s = specs[i];
        auto label = d + (s.width == 4 ? 0x2c : 0x28);
        // 450570/450E40/451810/452380 choose the same native text roles.
        field<BYTE>(d, 0x1a) = good ? 1 : 0;
        field<int>(label, 0x110) = good ? 0 : 7;
        field<int>(label, 0x104) =
            good ? (label == field<BYTE*>(Hooks::address(0x3a03ec), 0) ? 0 : 3) : 7;
        field<int>(label, 0xdc) = 0;
        field<int>(label, 0xe0) = 0;
        InvalidateRect(field<HWND>(label, 0x20), nullptr, FALSE);
        if (!good && IsWindowVisible(field<HWND>(label, 0x20)))
            ShowWindow(field<HWND>(d + s.reset, 0x20), SW_SHOW);
    }

    void changed(size_t i)
    {
        dirty[i] = true;
        const auto value = nativeParse(i);
        draftColour(i, value.has_value());
        resetPresentation(i, value);
    }

    void commit(size_t i)
    {
        auto d = descriptor(i);
        if (!d || !dirty[i])
            return;
        const auto desired = nativeParse(i);
        draftColour(i, desired.has_value());
        if (!desired)
        {
            Config::log("extended draft invalid control=%s; no command sent", specs[i].name);
            return;
        }
        dirty[i] = false;
        // Enqueue before rendering; reverting to old confirmed data here can hide
        // the Tab destination (reset) while Windows is transferring focus to it.
        if (!request(i, *desired))
        {
            updating = true;
            present(i);
            updating = false;
        }
    }

    void resetDraft(size_t i)
    {
        if (!descriptor(i))
            return;
        const auto desired = raw(i, true);
        dirty[i] = false;
        if (!request(i, desired))
        {
            updating = true;
            present(i);
            updating = false;
        }
    }

    void selected(size_t i, BYTE* d)
    {
        const auto desired = selectionRaw(specs[i], field<int>(d + specs[i].input, 0x414));
        if (!desired || !request(i, *desired))
        {
            updating = true;
            present(i);
            updating = false;
        }
    }

    LRESULT CALLBACK child(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR index)
    {
        if (msg == WM_NCDESTROY)
        {
            RemoveWindowSubclass(hwnd, child, tag);
            return DefSubclassProc(hwnd, msg, wp, lp);
        }
        if (index >= specs.size() || !descriptor(index))
            return DefSubclassProc(hwnd, msg, wp, lp);
        const auto& s = specs[index];
        if (!Lobby::menuAllowed())
        {
            // EnableWindow(FALSE) synchronously sends WM_CANCELMODE before changing
            // WS_DISABLED. Calling enable again here recursively reenters this window
            // on disconnect. The lifecycle/parent timer owns disabling; this callback
            // only rejects mutation input.
            if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK || msg == WM_RBUTTONDOWN ||
                msg == WM_RBUTTONDBLCLK || msg == WM_MOUSEWHEEL ||
                (msg == WM_CHAR && (wp != VK_ESCAPE && wp != VK_RETURN && wp != VK_TAB)) ||
                (msg == WM_KEYDOWN && (wp != VK_ESCAPE && wp != VK_RETURN && wp != VK_TAB)))
                return 0;
            return DefSubclassProc(hwnd, msg, wp, lp);
        }
        if (numeric(s))
        {
            if (msg == WM_SETFOCUS)
            {
                const auto result = DefSubclassProc(hwnd, msg, wp, lp);
                if ((GetKeyState(VK_TAB) & 0x8000) && descriptor(index))
                {
                    auto input = descriptor(index) + s.input;
                    auto select = Hooks::address(0x13a70);
                    // Native CGenEdit select-all uses ESI and updates both byte/pixel ranges.
                    __asm__ volatile("call *%[fn]"
                        : "+S"(input)
                        : [fn] "r"(select)
                        : "eax", "ecx", "edx", "memory", "cc");
                }
                return result;
            }
            if (msg == WM_KEYDOWN && wp == VK_RETURN)
            {
                dirty[index] = true;
                commit(index);
                return 0;
            }
            if (msg == WM_KEYDOWN && wp == VK_ESCAPE)
            {
                dirty[index] = false;
                updating = true;
                present(index);
                updating = false;
                return 0;
            }
            if (msg == WM_CHAR && (wp == VK_RETURN || wp == VK_ESCAPE))
                return 0;
            if (msg == WM_KILLFOCUS)
                commit(index);
        }
        else if (!combo(s))
        {
            // Checkboxes normally mutate their visual state before parent notification.
            if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK)
            {
                UiFeedback::click(false);
                if (auto desired = cycle(s, Lobby::requestedRaw(scheme + s.offset, s.width)))
                    request(index, *desired);
                return 0;
            }
            if (msg == WM_LBUTTONUP || msg == WM_MOUSEWHEEL)
                return 0;
            if (msg == WM_KEYDOWN && wp == VK_SPACE)
            {
                if (!(lp & (1L << 30)))
                    if (auto desired = cycle(s, Lobby::requestedRaw(scheme + s.offset, s.width)))
                        request(index, *desired);
                return 0;
            }
            if ((msg == WM_KEYUP || msg == WM_CHAR) && wp == VK_SPACE)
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
            dirty = {};
            controlsBound = false;
            Config::log("extended menu destroyed");
            return DefSubclassProc(hwnd, msg, wp, lp);
        }
        if (msg == WM_TIMER && wp == tag)
        {
            repairLayout();
            if (!pumping)
            {
                pumping = true;
                Lobby::menuPump();
                pumping = false;
            }
            if (!Lobby::menuAllowed())
                Extended::disable();
            return 0;
        }
        if (msg == layoutMessage)
        {
            repairLayout();
            return 0;
        }
        if (msg == WM_CLOSE || (msg == WM_COMMAND && (LOWORD(wp) == 2 || LOWORD(wp) == 0x4c0)))
        {
            // Native Cancel may restore the entry snapshot, overwriting HB state.
            PostMessageA(hwnd, WM_COMMAND, 0x4bf, 0);
            return 0;
        }
        if (msg == WM_COMMAND && LOWORD(wp) >= inputBase && LOWORD(wp) < inputBase + 71)
        {
            const auto id = LOWORD(wp), code = HIWORD(wp);
            for (size_t i = 0; i < specs.size(); ++i)
                if (id == inputBase + specs[i].index)
                {
                    auto d = descriptor(i);
                    if (!d || updating)
                        return 0;
                    const auto& s = specs[i];
                    if (lp && reinterpret_cast<HWND>(lp) != field<HWND>(d + s.input, 0x20))
                        return 0;
                    if (numeric(s))
                    {
                        if (code == EN_CHANGE)
                            changed(i);
                        else if (code == EN_KILLFOCUS)
                            commit(i);
                    }
                    else if (combo(s) && code == CBN_SELCHANGE)
                        selected(i, d);
                    return 0;
                }
            return 0;
        }
        if (msg == WM_COMMAND && LOWORD(wp) >= resetBase && LOWORD(wp) < resetBase + 71)
        {
            for (size_t i = 0; i < specs.size(); ++i)
                if (LOWORD(wp) == resetBase + specs[i].index)
                {
                    resetDraft(i);
                    return 0;
                }
            return 0;
        }
        if (msg == WM_NOTIFY && lp)
        {
            const auto& hdr = *reinterpret_cast<NMHDR*>(lp);
            // Native custom text/combos use code 300; reset grids use -2/-5.
            const int id = GetDlgCtrlID(hdr.hwndFrom);
            if (id >= static_cast<int>(inputBase) && id < static_cast<int>(inputBase + 71))
            {
                if (updating || !Lobby::menuAllowed())
                    return 0;
                for (size_t i = 0; i < specs.size(); ++i)
                    if (id == static_cast<int>(inputBase + specs[i].index))
                    {
                        auto d = descriptor(i);
                        if (!d)
                            return 0;
                        const auto event = inputEvent(hdr.code);
                        if (event == InputEvent::Changed)
                        {
                            if (numeric(specs[i]))
                                changed(i);
                            else if (combo(specs[i]))
                                selected(i, d);
                        }
                        else if (event == InputEvent::FocusLost)
                        {
                            // Native 450EE0 commits/normalizes current input. It is NOT reset.
                            // Opening a combo popup sends this too; leave its selection alone.
                            if (numeric(specs[i]))
                                commit(i);
                            else
                                Config::log(
                                    "extended combo focus lost name=%s; no command", specs[i].name);
                        }
                        return 0;
                    }
                return 0;
            }
            if (id >= static_cast<int>(resetBase) && id < static_cast<int>(resetBase + 71))
            {
                if (hdr.code == static_cast<UINT>(-2))
                    for (size_t i = 0; i < specs.size(); ++i)
                        if (id == static_cast<int>(resetBase + specs[i].index))
                            resetDraft(i);
                return 0;
            }
        }
        return DefSubclassProc(hwnd, msg, wp, lp);
    }

    void __fastcall categoryHook(void* object, void* edx)
    {
        if (object != menu || !valid() || !controlsBound)
        {
            originalCategory(object, edx);
            scheduleBindings(object);
            return;
        }
        // 44E1C0 calls all descriptor category/render virtuals. Their SetWindowText
        // notifications are presentation changes, never new user drafts.
        const bool previousUpdating = updating;
        updating = true;
        originalCategory(object, edx);
        dirty = {};
        updating = previousUpdating;
        // Restore the owned input presentation after the final native readonly render,
        // including MFC dispatches that do not traverse the parent window subclass.
        Extended::refresh();
        scheduleBindings(object);
        PostMessage(window, layoutMessage, 0, 0);
        Config::log("extended native category rendered page=%d", field<int>(menu, 0xa4c) + 1);
    }

    BYTE* __stdcall ctorHook(BYTE* object, void* owner)
    {
        auto result = originalCtor(object, owner);
        layoutMenu = result;
        layoutWindow = nullptr;
        if (Options::owns(owner) || Lobby::menuAllowed(owner))
        {
            menu = result;
            window = nullptr;
            dirty = {};
            controlsBound = false;
            Config::log("owned extended menu constructed object=%p", result);
        }
        // The first category render can run inside originalCtor, before ownership
        // is recorded. Schedule binding here too if another frontend bypasses init.
        scheduleBindings(result);
        return result;
    }

    void bindOwnedControls()
    {
        if (controlsBound || menu != layoutMenu || !validMenu(menu, layoutWindow) ||
            field<int>(menu, 0x140) != 1)
            return;
        window = field<HWND>(menu, 0x20);
        // Wait for all descriptors. A partial readonly adapter must never expose an
        // unhooked native setter, and an early category call is not final init.
        for (size_t i = 0; i < specs.size(); ++i)
            if (!descriptor(i))
                return;
        if (!SetWindowSubclass(window, parent, tag, 0))
            return;
        unsigned count = 0;
        for (size_t i = 0; i < specs.size(); ++i)
        {
            auto d = descriptor(i);
            if (d && SetWindowSubclass(field<HWND>(d + specs[i].input, 0x20), child, tag, i))
                ++count;
            else
                break;
        }
        if (count != specs.size())
        {
            for (size_t i = 0; i < count; ++i)
                if (auto d = descriptor(i))
                    RemoveWindowSubclass(field<HWND>(d + specs[i].input, 0x20), child, tag);
            RemoveWindowSubclass(window, parent, tag);
            return;
        }
        controlsBound = true;
        Extended::refresh();
        SetTimer(window, tag, 100, nullptr);
        PostMessage(window, layoutMessage, 0, 0);
        Config::log(
            "extended bound after native category/init mode=%d controls=%u/%u (all seven pages)",
            field<int>(menu, 0x140), count, static_cast<unsigned>(specs.size()));
    }

    int __fastcall initHook(void* object, void* edx)
    {
        const int result = originalInit(object, edx);
        scheduleBindings(object);
        return result;
    }
}

void Extended::install()
{
    Hooks::prepare(
        0x4ddc0, reinterpret_cast<void*>(ctorHook), reinterpret_cast<void**>(&originalCtor));
    Hooks::prepare(
        0x4e3d0, reinterpret_cast<void*>(initHook), reinterpret_cast<void**>(&originalInit));
    Hooks::prepare(0x4e1c0, reinterpret_cast<void*>(categoryHook),
        reinterpret_cast<void**>(&originalCategory));
}

void Extended::disable()
{
    if (!controlsBound)
        return;
    if (!updating)
    {
        updating = true;
        for (size_t i = 0; i < specs.size(); ++i)
        {
            auto d = descriptor(i);
            if (d)
            {
                using Render = int(__thiscall*)(BYTE*);
                field<Render*>(d, 0)[4](d);
            }
            enable(i, false);
        }
        updating = false;
    }
}

void Extended::refresh()
{
    if (!controlsBound || !valid() || updating || !Lobby::menuAllowed())
        return;
    updating = true;
    for (size_t i = 0; i < specs.size(); ++i)
        if (!dirty[i])
            present(i);
    updating = false;
    InvalidateRect(window, nullptr, FALSE);
    Config::log("extended controls refreshed from received scheme");
}
