#include "Hosting.h"
#include "HostingPolicy.h"
#include "NativePush.h"
#include "NativeText.h"
#include "PopupClip.h"
#include "Hooks.h"
#include "Config.h"
#include <commctrl.h>
#include <cstdint>
#include <array>
#include <cstring>
#include <string>
#include <vector>

namespace
{
    constexpr UINT_PTR networkTag = 0x484248, dialogTag = 0x484249;
    constexpr unsigned buddyId = 0x7b20, privateId = 0x7b21, schemeId = 0x7b22;
    constexpr int switchResult = 0x7b23, submitResult = 0x7b24;
    constexpr UINT sendMessage = WM_APP + 0x248;
    constexpr UINT redrawMessage = WM_APP + 0x249;
    constexpr UINT closePopupMessage = WM_APP + 0x24d;
    constexpr UINT acceptMessage = WM_APP + 0x24e;
    constexpr UINT_PTR popupTag = 0x48424a;
    constexpr UINT_PTR buddyInputTag = 0x48424b;
    constexpr UINT_PTR acceptInputTag = 0x48424f;
    BYTE* network = nullptr;
    BYTE* activeDialog = nullptr;
    DWORD uiThread = 0;
    HWND networkWindow = nullptr;
    bool buddyMode = false, privateGame = false, sending = false;
    std::string gameName, localName, scheme = "Intermediate", pendingCommand;
    uint64_t pendingSince = 0;
    NativePush buddyButton, privateButton;
    BYTE* picker = nullptr;
    HWND pickerWindow = nullptr;
    std::vector<HWND> coveredControls;
    using Init = int(__thiscall*)(BYTE*);
    Init originalInit = nullptr;
    using Okay = void(__thiscall*)(BYTE*);
    Okay originalOkay = nullptr;
    using Modal = int(__stdcall*)(BYTE*);
    Modal originalModal = nullptr;
    using Popup = uintptr_t(__thiscall*)(BYTE*, char);
    Popup originalPopup = nullptr;
    using Paint = void(__thiscall*)(BYTE*, BYTE*);
    Paint originalPaint = nullptr;

    template <class T> T& f(BYTE* p, unsigned off)
    {
        return *reinterpret_cast<T*>(p + off);
    }

    bool networkValid()
    {
        return network && IsWindow(networkWindow) && GetCurrentThreadId() == uiThread &&
               f<void*>(network, 0) == Hooks::address(0x252248) &&
               f<HWND>(network, 0x20) == networkWindow;
    }

    bool dialogValid(BYTE* object)
    {
        return object && object == activeDialog &&
               f<void*>(object, 0) == Hooks::address(0x250980) && IsWindow(f<HWND>(object, 0x20));
    }

    void restoreCovered()
    {
        auto previous = std::move(coveredControls);
        coveredControls.clear();
        if (!buddyMode || !dialogValid(activeDialog))
            return;
        const auto root = f<HWND>(activeDialog, 0x20);
        for (auto hwnd : previous)
            if (IsWindow(hwnd) && GetParent(hwnd) == root)
                ShowWindow(hwnd, SW_SHOW);
    }

    void coverUnderPopup(BYTE* popup)
    {
        restoreCovered();
        if (!popup || !dialogValid(activeDialog))
            return;
        const auto root = f<HWND>(activeDialog, 0x20), window = f<HWND>(popup, 0x20);
        if (!IsWindow(window))
            return;
        RECT bounds{};
        GetWindowRect(window, &bounds);
        SetFocus(window);
        // Edits render outside the modal's cached composite. Hide only intersecting
        // controls owned by this form so they cannot draw over the popup, then restore
        // their exact previous visibility on close. No channel widgets are affected.
        const HWND candidates[]{GetDlgItem(root, 0x436), GetDlgItem(root, IDCANCEL)};
        for (auto hwnd : candidates)
        {
            if (!picker || f<BYTE*>(picker, 0x28c) != popup)
                break;
            if (!IsWindow(hwnd) || GetParent(hwnd) != root ||
                (GetWindowLongPtr(hwnd, GWL_STYLE) & WS_VISIBLE) == 0)
                continue;
            RECT item{}, intersection{};
            GetWindowRect(hwnd, &item);
            if (IntersectRect(&intersection, &item, &bounds))
            {
                coveredControls.push_back(hwnd);
                ShowWindow(hwnd, SW_HIDE);
            }
        }
    }

    void __fastcall paintHook(BYTE* renderer, void*, BYTE* destination)
    {
        if (!buddyMode || renderer != privateButton.graphics() || !dialogValid(activeDialog) ||
            !picker)
        {
            originalPaint(renderer, destination);
            return;
        }
        const auto popup = f<BYTE*>(picker, 0x28c);
        if (!popup || !IsWindow(f<HWND>(popup, 0x20)) ||
            f<BYTE*>(renderer, 0x94) != activeDialog + 0x74 ||
            f<BYTE*>(popup + 0x54, 0x94) != activeDialog + 0x74)
        {
            originalPaint(renderer, destination);
            return;
        }
        // Both rectangles use the same native modal surface coordinates. Keep the
        // visible part of Private game without allocating or copying render surfaces.
        const auto clip = f<RECT>(renderer, 0x2c), source = f<RECT>(renderer, 0x3c),
                   bounds = f<RECT>(renderer, 0x4c);
        const auto fragments = PopupClip::subtract(bounds, f<RECT>(popup + 0x54, 0x4c));
        const auto cached = f<DWORD>(renderer, 0x8c);
        for (unsigned i = 0; i < fragments.count; ++i)
        {
            const auto r = fragments.rects[i];
            RECT visible{};
            if (!IntersectRect(&visible, &clip, &r))
                continue;
            f<RECT>(renderer, 0x2c) = visible;
            if ((f<DWORD>(renderer, 0xdc) & 0xf) != 7)
            {
                // Bitmap blits need paired source/destination crops. Style 7 draws text
                // and borders from full bounds; clip it without moving their anchors.
                f<RECT>(renderer, 0x3c) = {source.left + r.left - bounds.left,
                    source.top + r.top - bounds.top, source.right + r.right - bounds.right,
                    source.bottom + r.bottom - bounds.bottom};
                f<RECT>(renderer, 0x4c) = r;
            }
            f<DWORD>(renderer, 0x8c) = cached;
            originalPaint(renderer, destination);
        }
        f<RECT>(renderer, 0x2c) = clip;
        f<RECT>(renderer, 0x3c) = source;
        f<RECT>(renderer, 0x4c) = bounds;
    }

    void repaintForm()
    {
        if (!buddyMode || !dialogValid(activeDialog))
            return;
        auto renderer = activeDialog + 0x74;
        if (f<void*>(renderer, 0) != Hooks::address(0x250ae8))
            return;
        // 40CAA0 clears native cached surfaces and recursively resets drawn flags.
        // A modal has a cached composite; adding a popup dirties its parent while
        // unchanged labels/buttons retain 8C=1 and would be skipped after that clear.
        using Clear = void(__thiscall*)(BYTE*, BYTE*);
        reinterpret_cast<Clear>(Hooks::address(0xcaa0))(renderer, f<BYTE*>(renderer, 0x94));
        InvalidateRect(f<HWND>(activeDialog, 0x20), nullptr, FALSE);
    }

    LRESULT CALLBACK popupProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR root)
    {
        if (msg == WM_GETDLGCODE && wp == VK_RETURN && buddyMode && dialogValid(activeDialog))
            return DefSubclassProc(hwnd, msg, wp, lp) | DLGC_WANTMESSAGE;
        if (msg == WM_KEYDOWN && wp == VK_RETURN)
        {
            if (!(lp & (1L << 30)) && buddyMode && dialogValid(activeDialog) && picker &&
                f<BYTE*>(picker, 0x28c) && f<HWND>(f<BYTE*>(picker, 0x28c), 0x20) == hwnd)
                PostMessage(reinterpret_cast<HWND>(root), closePopupMessage,
                    reinterpret_cast<WPARAM>(hwnd), 0);
            return 0;
        }
        if (msg == WM_CHAR && wp == VK_RETURN)
            return 0;
        if (msg == WM_LBUTTONDBLCLK)
        {
            const auto result = DefSubclassProc(hwnd, msg, wp, lp);
            if (buddyMode && dialogValid(activeDialog) && picker && IsWindow(hwnd) &&
                f<BYTE*>(picker, 0x28c) && f<HWND>(f<BYTE*>(picker, 0x28c), 0x20) == hwnd)
                PostMessage(reinterpret_cast<HWND>(root), closePopupMessage,
                    reinterpret_cast<WPARAM>(hwnd), 0);
            return result;
        }
        if (msg == WM_NCDESTROY)
        {
            RemoveWindowSubclass(hwnd, popupProc, popupTag);
            restoreCovered();
            // Queue after the native deleting destructor removes its renderer node.
            if (buddyMode && dialogValid(activeDialog) &&
                f<HWND>(activeDialog, 0x20) == reinterpret_cast<HWND>(root))
                PostMessage(reinterpret_cast<HWND>(root), redrawMessage, 0, 0);
        }
        return DefSubclassProc(hwnd, msg, wp, lp);
    }

    uintptr_t __fastcall popupHook(BYTE* object, void*, char show)
    {
        const bool owned = buddyMode && object == picker && dialogValid(activeDialog);
        const auto previous = owned ? f<BYTE*>(object, 0x28c) : nullptr;
        const auto result = originalPopup(object, show);
        if (owned && object == picker && dialogValid(activeDialog))
        {
            const auto popup = f<BYTE*>(object, 0x28c);
            if (popup != previous)
            {
                if (popup && IsWindow(f<HWND>(popup, 0x20)))
                {
                    SetWindowSubclass(f<HWND>(popup, 0x20), popupProc, popupTag,
                        reinterpret_cast<DWORD_PTR>(f<HWND>(activeDialog, 0x20)));
                    coverUnderPopup(popup);
                }
                else
                    restoreCovered();
                repaintForm();
            }
        }
        return result;
    }

    std::string text(HWND window)
    {
        char value[256]{};
        if (!IsWindow(window))
            return {};
        GetWindowTextA(window, value, sizeof(value));
        return value;
    }

    RECT rectangle(HWND window, HWND parent)
    {
        RECT r{};
        GetWindowRect(window, &r);
        MapWindowPoints(nullptr, parent, reinterpret_cast<POINT*>(&r), 2);
        return r;
    }

    void finish(BYTE* object, int result)
    {
        using End = void(__thiscall*)(BYTE*, int);
        reinterpret_cast<End>(Hooks::address(0x1cab72))(object, result);
    }

    void destroyPicker()
    {
        if (!picker)
            return;
        if (f<void*>(picker, 0x28c))
        {
            auto object = picker;
            auto call = Hooks::address(0xa890);
            __asm__ volatile("call *%[fn]"
                : "+D"(object)
                : [fn] "r"(call)
                : "eax", "ecx", "edx", "memory", "cc");
        }
        if (IsWindow(pickerWindow))
            DestroyWindow(pickerWindow);
        pickerWindow = nullptr;
        // CGenCombo's virtual +4 is its native deleting destructor, unlike +0 RTTI.
        using Delete = void*(__thiscall*)(BYTE*, unsigned);
        reinterpret_cast<Delete>(f<BYTE**>(picker, 0)[1])(picker, 1);
        picker = nullptr;
    }

    void cleanControls()
    {
        restoreCovered();
        buddyButton.destroy();
        privateButton.destroy();
        destroyPicker();
    }

    bool makePicker(BYTE* parent, const RECT& r)
    {
        using Allocate = BYTE*(__cdecl*)(unsigned);
        // Native popup 40B8F0 writes the selection-notification guard at 41C.
        picker = reinterpret_cast<Allocate>(Hooks::address(0x1c0ae3))(0x420);
        if (!picker)
            return false;
        memset(picker, 0, 0x420);
        // Native CGenCombo 409D30 is stdcall(object, maxChars, dropdown flag), RET 0C.
        using Construct = BYTE*(__stdcall*)(BYTE*, unsigned, unsigned);
        reinterpret_cast<Construct>(Hooks::address(0x9d30))(picker, 127, 0);
        RECT client{};
        GetClientRect(f<HWND>(parent, 0x20), &client);
        const int lineHeight = *reinterpret_cast<int*>(Hooks::address(0x3a9fc0));
        f<int>(picker, 0x408) = HostingPolicy::dropdownRows(r.bottom, client.bottom, lineHeight);
        using Window = int(__thiscall*)(
            BYTE*, DWORD, const char*, const char*, DWORD, int, int, int, int, HWND, HMENU, void*);
        if (!reinterpret_cast<Window>(Hooks::address(0x1c5035))(picker, 0, "EDIT", scheme.c_str(),
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | 1, r.left, r.top, r.right - r.left,
                r.bottom - r.top, f<HWND>(parent, 0x20), reinterpret_cast<HMENU>(schemeId),
                nullptr))
            return false;
        pickerWindow = f<HWND>(picker, 0x20);
        if (!SendMessage(pickerWindow, 0xbfff, 0, reinterpret_cast<LPARAM>(parent + 0x74)))
            return false;
        // Native 40A3B0: ECX plain name, two stack arguments (combo,item data), RET 8.
        using Add = int(__thiscall*)(const char*, BYTE*, unsigned);
        unsigned index = 0;
        int selected = -1;
        for (auto name : HostingSchemes::names)
        {
            const int row =
                reinterpret_cast<Add>(Hooks::address(0xa3b0))(name.data(), picker, index);
            if (name == scheme)
                selected = row;
            ++index;
        }
        // Graphics initialization clears the initial EDIT text. Select the real row
        // after adding all names so display and selection agree from the first frame.
        if (selected >= 0)
        {
            auto object = picker;
            auto call = Hooks::address(0xafa0);
            __asm__ volatile("call *%[fn]"
                : "+D"(object), "+S"(selected)
                : [fn] "r"(call)
                : "eax", "ecx", "edx", "memory", "cc");
        }
        Config::log("HB create picker allocated420 rows=%d line_height=%d initial=%s",
            f<int>(picker, 0x408), lineHeight, scheme.c_str());
        return true;
    }

    void privateText()
    {
        RECT r{};
        GetClientRect(privateButton.handle(), &r);
        const int lineHeight = *reinterpret_cast<int*>(Hooks::address(0x3a9fc0));
        const bool compact = r.right > 0 && lineHeight > 0 && r.right < lineHeight * 10;
        const auto label =
            std::string(privateGame ? "[X] " : "[ ] ") + NativeText::privateGame(compact);
        privateButton.text(label.c_str());
    }

    void updateOkay()
    {
        if (!dialogValid(activeDialog) || !buddyMode)
            return;
        const auto name = text(GetDlgItem(f<HWND>(activeDialog, 0x20), 0x436));
        EnableWindow(GetDlgItem(f<HWND>(activeDialog, 0x20), IDOK),
            HostingPolicy::command(text(pickerWindow), name, privateGame).has_value());
    }

    LRESULT CALLBACK acceptInputProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR)
    {
        if (msg == WM_NCDESTROY)
        {
            RemoveWindowSubclass(hwnd, acceptInputProc, acceptInputTag);
            return DefSubclassProc(hwnd, msg, wp, lp);
        }
        if (msg == WM_GETDLGCODE && wp == VK_RETURN && buddyMode && dialogValid(activeDialog))
            return DefSubclassProc(hwnd, msg, wp, lp) | DLGC_WANTMESSAGE;
        if (buddyMode && dialogValid(activeDialog) &&
            ((msg == WM_KEYDOWN && wp == VK_RETURN) || (msg == WM_CHAR && wp == VK_RETURN)))
        {
            if (msg == WM_KEYDOWN && !(lp & (1L << 30)))
                PostMessage(f<HWND>(activeDialog, 0x20), acceptMessage, 0, 0);
            return 0;
        }
        return DefSubclassProc(hwnd, msg, wp, lp);
    }

    LRESULT CALLBACK buddyInputProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR)
    {
        if (msg == WM_NCDESTROY)
            RemoveWindowSubclass(hwnd, buddyInputProc, buddyInputTag);
        // CPush 4CE330/4CE390 play the click sample on right down/double-click.
        // HostingBuddy is a left-click action; consume the complete right-button
        // sequence before the native handler, without changing other CPush controls.
        if (msg == WM_RBUTTONDOWN || msg == WM_RBUTTONUP || msg == WM_RBUTTONDBLCLK)
            return 0;
        return DefSubclassProc(hwnd, msg, wp, lp);
    }

    LRESULT CALLBACK dialogProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR)
    {
        if (msg == WM_NCDESTROY)
        {
            RemoveWindowSubclass(hwnd, dialogProc, dialogTag);
            return DefSubclassProc(hwnd, msg, wp, lp);
        }
        if (msg == redrawMessage)
        {
            repaintForm();
            return 0;
        }
        if (msg == acceptMessage)
        {
            if (!buddyMode || !dialogValid(activeDialog) || !picker)
                return 0;
            const auto popup = f<BYTE*>(picker, 0x28c);
            if (popup && IsWindow(f<HWND>(popup, 0x20)))
            {
                PostMessage(
                    hwnd, closePopupMessage, reinterpret_cast<WPARAM>(f<HWND>(popup, 0x20)), 0);
                return 0;
            }
            updateOkay();
            if (IsWindowEnabled(GetDlgItem(hwnd, IDOK)))
                SendMessage(hwnd, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED),
                    reinterpret_cast<LPARAM>(GetDlgItem(hwnd, IDOK)));
            return 0;
        }
        if (msg == closePopupMessage)
        {
            if (buddyMode && dialogValid(activeDialog) && picker)
            {
                const auto popup = f<BYTE*>(picker, 0x28c);
                if (popup && f<HWND>(popup, 0x20) == reinterpret_cast<HWND>(wp))
                {
                    // Keyboard type-ahead changes only the popup highlight. Closing alone
                    // leaves the combo caption on the previous scheme; commit its row first.
                    using Selected = int(__thiscall*)(BYTE*);
                    int row = reinterpret_cast<Selected>(Hooks::address(0x1cf50))(popup);
                    if (row >= 0 && row < f<int>(picker, 0x3f8))
                    {
                        auto combo = picker;
                        auto select = Hooks::address(0xafa0);
                        __asm__ volatile("call *%[fn]"
                            : "+D"(combo), "+S"(row)
                            : [fn] "r"(select)
                            : "eax", "ecx", "edx", "memory", "cc");
                        f<int>(picker, 0xdc) = 0;
                        f<int>(picker, 0xe0) = 0;
                    }
                    auto object = picker;
                    auto close = Hooks::address(0xa890);
                    // Close after native double-click dispatch has returned (no popup UAF).
                    __asm__ volatile("call *%[fn]"
                        : "+D"(object)
                        : [fn] "r"(close)
                        : "eax", "ecx", "edx", "memory", "cc");
                    SetFocus(pickerWindow);
                    updateOkay();
                    repaintForm();
                }
            }
            return 0;
        }
        if (dialogValid(activeDialog) && msg == WM_COMMAND)
        {
            if (buddyMode && LOWORD(wp) == IDCANCEL)
            {
                gameName = text(GetDlgItem(hwnd, 0x436));
                const auto selected = text(pickerWindow);
                if (HostingPolicy::command(selected, "", privateGame))
                    scheme = selected;
            }
            if (LOWORD(wp) == buddyId && HIWORD(wp) == BN_CLICKED &&
                buddyButton.owns(reinterpret_cast<HWND>(lp)))
            {
                localName = text(GetDlgItem(hwnd, 0x436));
                finish(activeDialog, switchResult);
                return 0;
            }
            if (buddyMode && LOWORD(wp) == privateId && HIWORD(wp) == BN_CLICKED &&
                privateButton.owns(reinterpret_cast<HWND>(lp)))
            {
                privateGame = !privateGame;
                privateText();
                return 0;
            }
        }
        const auto result = DefSubclassProc(hwnd, msg, wp, lp);
        if (buddyMode && (msg == WM_COMMAND || msg == WM_NOTIFY))
            updateOkay();
        return result;
    }

    LRESULT CALLBACK networkProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR)
    {
        if (msg == WM_NCDESTROY)
        {
            pendingCommand.clear();
            network = nullptr;
            networkWindow = nullptr;
            RemoveWindowSubclass(hwnd, networkProc, networkTag);
            return DefSubclassProc(hwnd, msg, wp, lp);
        }
        if (msg == sendMessage || (msg == WM_TIMER && wp == networkTag))
        {
            if (pendingCommand.empty())
            {
                KillTimer(hwnd, networkTag);
                return 0;
            }
            if (!networkValid() || GetTickCount64() - pendingSince > 3000)
            {
                Config::log("HB create request cancelled: WormNet context unavailable");
                pendingCommand.clear();
                KillTimer(hwnd, networkTag);
                return 0;
            }
            if (f<unsigned>(network, 0x70ec) != 6 || !IsWindowEnabled(hwnd) || sending)
                return 0;
            auto chat = GetDlgItem(hwnd, 1002);
            if (!IsWindow(chat) || chat != f<HWND>(network + 0x7b30, 0x20))
                return 0;
            const auto draft = text(chat);
            const auto command = pendingCommand;
            pendingCommand.clear();
            KillTimer(hwnd, networkTag);
            sending = true;
            SetWindowTextA(chat, command.c_str());
            if (text(chat) == command)
            {
                Config::log("HB create submit private=%d scheme=%s", privateGame, scheme.c_str());
                SendMessageA(chat, WM_KEYDOWN, VK_RETURN, 0);
            }
            if (networkValid() && IsWindow(chat) && text(chat).empty() && !draft.empty())
                SetWindowTextA(chat, draft.c_str());
            sending = false;
            return 0;
        }
        return DefSubclassProc(hwnd, msg, wp, lp);
    }

    int __fastcall initHook(BYTE* object, void*)
    {
        const auto result = originalInit(object);
        if (object != activeDialog || !dialogValid(object))
            return result;
        const auto hwnd = f<HWND>(object, 0x20);
        auto ok = GetDlgItem(hwnd, IDOK);
        auto cancel = GetDlgItem(hwnd, IDCANCEL);
        if (!IsWindow(ok) || !IsWindow(cancel) || !GetDlgItem(hwnd, 0x436) ||
            !GetDlgItem(hwnd, 0x437))
            return result;
        SetWindowSubclass(hwnd, dialogProc, dialogTag, 0);
        const auto left = rectangle(ok, hwnd), right = rectangle(cancel, hwnd);
        if (!buddyMode)
        {
            if (!localName.empty())
                SetWindowTextA(GetDlgItem(hwnd, 0x436), localName.c_str());
            const int gap = right.left - left.right;
            const int pad = std::max<LONG>(4, (left.bottom - left.top) / 4);
            RECT target{left.right + pad, left.top, right.left - pad, left.bottom};
            if (gap > 2 * pad && buddyButton.create(object, buddyId, target, 4, 0))
            {
                if (SetWindowSubclass(buddyButton.handle(), buddyInputProc, buddyInputTag, 0))
                {
                    buddyButton.text("HostingBuddy");
                    buddyButton.show(true, true);
                }
                else
                {
                    buddyButton.destroy();
                    Config::log("HB create button input binding failed");
                }
            }
        }
        else
        {
            auto name = GetDlgItem(hwnd, 0x436), password = GetDlgItem(hwnd, 0x437);
            const auto first = rectangle(name, hwnd), second = rectangle(password, hwnd);
            // Keep the native dialog and its initialized render surfaces at their
            // original size. The middle bottom slot has room for the private flag.
            const int pad = std::max<LONG>(4, (left.bottom - left.top) / 4);
            ShowWindow(password, SW_HIDE);
            SetWindowTextA(GetDlgItem(hwnd, 0x411), NativeText::get(0x3b7).c_str());
            SetWindowTextA(GetDlgItem(hwnd, 0x598), NativeText::get(0x5ad).c_str());
            SetWindowTextA(cancel, NativeText::get(5).c_str());
            SetWindowTextA(ok, NativeText::get(0x56b).c_str());
            MoveWindow(name, second.left, second.top, second.right - second.left,
                second.bottom - second.top, FALSE);
            SetWindowTextA(name, gameName.c_str());
            SendMessageA(name, EM_LIMITTEXT, 64, 0);
            RECT flag{left.right + pad, left.top, right.left - pad, left.bottom};
            if (!makePicker(object, first) || !privateButton.create(object, privateId, flag, 4, 0))
            {
                Config::log("HB create form unavailable; returning to original dialog");
                finish(object, IDCANCEL);
                return result;
            }
            privateText();
            privateButton.show(true, true);
            SetWindowSubclass(privateButton.handle(), buddyInputProc, buddyInputTag, 0);
            SetWindowSubclass(pickerWindow, acceptInputProc, acceptInputTag, 0);
            SetWindowSubclass(name, acceptInputProc, acceptInputTag, 0);
            SetFocus(pickerWindow);
            updateOkay();
            repaintForm();
        }
        Config::log("HB create dialog initialized form=%s", buddyMode ? "buddy" : "native");
        return result;
    }

    void __fastcall okayHook(BYTE* object, void*)
    {
        if (object != activeDialog || !buddyMode)
        {
            originalOkay(object);
            return;
        }
        if (!networkValid())
        {
            finish(object, IDCANCEL);
            return;
        }
        const auto name = text(GetDlgItem(f<HWND>(object, 0x20), 0x436));
        const auto selected = text(pickerWindow);
        const auto command = HostingPolicy::command(selected, name, privateGame);
        if (!command)
        {
            updateOkay();
            return;
        }
        gameName = name;
        scheme = selected;
        pendingCommand = *command;
        finish(object, submitResult);
    }

    int __stdcall modalHook(BYTE* object)
    {
        // Bind directly to the actual game-name modal's verified WormNet owner.
        // 4788E0/state 10 are the channel-connect path, not the Create game prompt.
        // CNetJoin's 140/148 are not connection flags (uninitialized in live data).
        if (activeDialog || __builtin_return_address(0) != Hooks::address(0x77ed8) ||
            f<void*>(object, 0) != Hooks::address(0x250980) || f<unsigned>(object, 0x58) != 0x67)
            return originalModal(object);
        auto owner = f<BYTE*>(object, 0x68);
        if (!owner || f<void*>(owner, 0) != Hooks::address(0x252248) ||
            !IsWindow(f<HWND>(owner, 0x20)) || f<unsigned>(owner, 0x70ec) != 6 ||
            f<unsigned>(owner, 0x7550) != 6)
            return originalModal(object);
        if (IsWindow(networkWindow) && networkWindow != f<HWND>(owner, 0x20))
            RemoveWindowSubclass(networkWindow, networkProc, networkTag);
        network = owner;
        uiThread = GetCurrentThreadId();
        networkWindow = f<HWND>(owner, 0x20);
        SetWindowSubclass(networkWindow, networkProc, networkTag, 0);
        Config::log("HB create prompt bound network=%p HWND=%p", network, networkWindow);
        activeDialog = object;
        buddyMode = false;
        gameName.clear();
        localName.clear();
        int result = IDCANCEL;
        alignas(8) std::array<BYTE, 0xd00> fresh{};
        BYTE* current = object;
        bool constructed = false;
        using Construct = BYTE*(__stdcall*)(BYTE*, BYTE*, unsigned);
        using Destroy = void(__stdcall*)(BYTE*);
        using Copy = void(__thiscall*)(BYTE*, const BYTE*);
        for (;;)
        {
            activeDialog = current;
            result = originalModal(current);
            cleanControls();
            // The engine's CFastDlg renderer retains surfaces until C++ destruction;
            // a second DoModal on the same constructed object reuses stale graphics.
            // Copy native result strings before destroying a fresh normal form.
            if (constructed)
            {
                if (!buddyMode && result == IDOK)
                {
                    reinterpret_cast<Copy>(Hooks::address(0x1d20))(object + 0x128, current + 0x128);
                    reinterpret_cast<Copy>(Hooks::address(0x1d20))(object + 0x12c, current + 0x12c);
                }
                reinterpret_cast<Destroy>(Hooks::address(0x5cf70))(current);
                constructed = false;
            }
            if (!networkValid())
            {
                pendingCommand.clear();
                result = IDCANCEL;
                break;
            }
            if (result == switchResult)
                buddyMode = true;
            else if (buddyMode && result == IDCANCEL)
                buddyMode = false;
            else
                break;
            fresh.fill(0);
            reinterpret_cast<Construct>(Hooks::address(0x5ce10))(fresh.data(), owner, 1);
            current = fresh.data();
            constructed = true;
        }
        activeDialog = nullptr;
        buddyMode = false;
        if (result == submitResult && networkValid())
        {
            pendingSince = GetTickCount64();
            const auto hwnd = f<HWND>(network, 0x20);
            SetTimer(hwnd, networkTag, 100, nullptr);
            PostMessage(hwnd, sendMessage, 0, 0);
            // Original frontend treats only IDOK as a request to host locally.
            return IDCANCEL;
        }
        return result;
    }
}

bool Hosting::canReplace()
{
    return !IsWindow(networkWindow) && !activeDialog && pendingCommand.empty() && !sending;
}

void Hosting::disable()
{
    if (IsWindow(networkWindow))
    {
        KillTimer(networkWindow, networkTag);
        RemoveWindowSubclass(networkWindow, networkProc, networkTag);
    }
    network = nullptr;
    networkWindow = nullptr;
    pendingCommand.clear();
}

void Hosting::install()
{
    Hooks::prepare(
        0x5d1d0, reinterpret_cast<void*>(initHook), reinterpret_cast<void**>(&originalInit));
    Hooks::prepare(
        0x5d100, reinterpret_cast<void*>(okayHook), reinterpret_cast<void**>(&originalOkay));
    Hooks::prepare(
        0xfd60, reinterpret_cast<void*>(modalHook), reinterpret_cast<void**>(&originalModal));
    Hooks::prepare(
        0xa8f0, reinterpret_cast<void*>(popupHook), reinterpret_cast<void**>(&originalPopup));
    Hooks::prepare(
        0x9380, reinterpret_cast<void*>(paintHook), reinterpret_cast<void**>(&originalPaint));
}
