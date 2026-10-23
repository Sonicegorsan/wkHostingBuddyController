#include "Roster.h"
#include "RosterPolicy.h"
#include "RosterRemovals.h"
#include "RosterButton.h"
#include "AgainButton.h"
#include "Lobby.h"
#include "Hooks.h"
#include "Config.h"
#include "UiFeedback.h"
#include "Maps.h"
#include <commctrl.h>
#include <windowsx.h>
#include <cstring>

namespace
{
    BYTE* screen = nullptr;
    HWND players = nullptr, teams = nullptr;
    DWORD thread = 0;
    constexpr UINT_PTR tag = 0x484252;
    std::optional<RosterPolicy::Action> pending;
    std::optional<RosterPolicy::Action> waitingKick;
    std::optional<RosterPolicy::Action> waitingAgain;
    RosterRemovals removals;
    uint64_t sentAt = 0, lastSent = 0;
    bool hovered = false;
    int lastHostImage = -1;
    bool lastHostPhase = false;
    bool ownRemovalExposed = false;

    template <class T> T& f(BYTE* p, unsigned off)
    {
        return *reinterpret_cast<T*>(p + off);
    }

    bool endScreen()
    {
        return screen && f<void*>(screen, 0) == Hooks::address(0x25c238);
    }

    unsigned playerOffset()
    {
        return endScreen() ? 0x39c98 : 0x3f114;
    }

    unsigned teamOffset()
    {
        return endScreen() ? 0x3a004 : 0x3e288;
    }

    unsigned playerId()
    {
        return endScreen() ? 0x6c0 : 0x5d1;
    }

    unsigned teamId()
    {
        return endScreen() ? 0x6bd : 0x1b6a;
    }

    bool valid()
    {
        return screen && GetCurrentThreadId() == thread &&
               (endScreen() || f<void*>(screen, 0) == Hooks::address(0x25c810)) &&
               IsWindow(players) && IsWindow(teams) &&
               GetParent(players) == f<HWND>(screen, 0x20) &&
               GetParent(teams) == f<HWND>(screen, 0x20) &&
               GetDlgCtrlID(players) == static_cast<int>(playerId()) &&
               GetDlgCtrlID(teams) == static_cast<int>(teamId()) &&
               f<void*>(screen + playerOffset(), 0) ==
                   Hooks::address(endScreen() ? 0x25c9d0 : 0x253070) &&
               f<void*>(screen + teamOffset(), 0) ==
                   Hooks::address(endScreen() ? 0x25cb60 : 0x253310);
    }

    std::string bounded(BYTE* address, unsigned limit)
    {
        const auto p = reinterpret_cast<char*>(address);
        const auto n = strnlen(p, limit + 1);
        return n <= limit ? std::string(p, n) : std::string{};
    }

    RosterPolicy::State snapshot()
    {
        RosterPolicy::State s;
        s.local = *reinterpret_cast<unsigned*>(Hooks::address(0x4779e0));
        for (unsigned i = 0; i < 13; ++i)
        {
            auto p = Hooks::address(0x4779e4) + i * 0x78;
            s.players[i] = {f<BYTE>(p, 0x74) != 0, bounded(p, 16), f<BYTE>(p, 0x76) != 0,
                f<BYTE>(p, 0x75) == 1};
        }
        for (unsigned i = 0; i < 6; ++i)
        {
            auto p = Hooks::address(0x477ffc) + i * 0xd7b;
            s.teams[i] = {f<BYTE>(p, 0x124) != 0, bounded(p + 3, 16), f<BYTE>(p, 0)};
        }
        return s;
    }

    unsigned nativeFrame(unsigned slot)
    {
        return RosterPolicy::rowFrame(*Hooks::address(0x477a5a + slot * 0x78), endScreen(),
            *Hooks::address(0x477a59 + slot * 0x78) == 1);
    }

    BYTE* item(BYTE* list, int row)
    {
        const auto count = f<int>(list, 0x114);
        if (row < 0 || row >= count || count > 64)
            return nullptr;
        auto node = f<BYTE*>(list, 0x10c);
        for (int i = 0; node && i < row; ++i)
            node = f<BYTE*>(node, 0);
        return node ? f<BYTE*>(node, 8) : nullptr;
    }

    int hit(BYTE* list, POINT p)
    {
        const auto height = f<int>(list, 0x2ec);
        if (height <= 0 || p.x < f<int>(list, 0x290) || p.x >= f<int>(list, 0x298) ||
            p.y < f<int>(list, 0x294) || p.y >= f<int>(list, 0x29c))
            return -1;
        const auto y = p.y - f<int>(list, 0x2d8) - f<int>(list, 0x2c8);
        if (y < 0)
            return -1;
        const int row = y / height;
        return item(list, row) ? row : -1;
    }

    bool lampHit(BYTE* list, POINT point)
    {
        return point.x >= f<int>(list, 0x290) &&
               point.x < f<int>(list, 0x290) + RosterButton::extent().cx;
    }

    void dispatchRemoval()
    {
        if (pending || removals.empty() || !valid() || endScreen() || !Lobby::menuAllowed(screen))
            return;
        if (!Lobby::priorityReady())
            return;
        const auto now = GetTickCount64();
        if (lastSent && now - lastSent < 500)
            return;
        const auto action = removals.next(snapshot());
        if (!action)
            return;
        pending = *action;
        sentAt = lastSent = now;
        if (!Lobby::mapSend(action->command))
        {
            pending.reset();
            removals.clear();
            return;
        }
        Config::log(
            "roster removal sent slot=%u command=%s", action->slot, action->command.c_str());
    }

    void requestRemoval(unsigned slot)
    {
        if (!valid() || endScreen() || !Lobby::menuAllowed(screen))
            return;
        const auto state = snapshot();
        if (removals.contains(slot, state))
            return;
        if (pending && pending->kind != RosterPolicy::Kind::Remove)
        {
            Lobby::menuNotice("HBC: wait for the previous lobby action.");
            return;
        }
        const auto action = RosterPolicy::remove(state, slot, true);
        if (!action || !removals.add(*action))
            return;
        Lobby::prioritizeRoster();
        Config::log("foreign team removal queued slot=%u; received list retained", slot);
        UiFeedback::click(false);
        dispatchRemoval();
        Roster::refresh();
    }

    void dirty()
    {
        if (!valid())
            return;
        auto list = screen + playerOffset();
        f<int>(list, 0xdc) = f<int>(list, 0xe0) = 0;
        InvalidateRect(players, nullptr, FALSE);
    }

    void request(std::optional<RosterPolicy::Action> action, bool sound = true)
    {
        if (!action)
        {
            Lobby::menuNotice(
                "HBC: target is protected, absent, or its nickname cannot be represented in this text command.");
            return;
        }
        if (action->kind == RosterPolicy::Kind::Kick)
        {
            if (!valid() || endScreen() || !Lobby::menuAllowed(screen))
                return;
            if (waitingKick && waitingKick->slot == action->slot &&
                waitingKick->identity == action->identity)
                return;
            if (Roster::busy())
            {
                Lobby::menuNotice("HBC: wait for the previous lobby action.");
                return;
            }
            waitingKick = *action;
            Lobby::prioritizeRoster();
            if (sound)
                UiFeedback::click(false);
            Config::log("roster kick queued slot=%u", action->slot);
            Roster::pump();
            Roster::refresh();
            return;
        }
        if (!valid() || !Lobby::mapReady())
            return;
        if (Maps::busy())
        {
            Lobby::menuNotice("HBC: wait for the map update before starting another game action.");
            return;
        }
        if (endScreen() && !snapshot().players[0].synchronized)
            return;
        const auto now = GetTickCount64();
        if (lastSent && now - lastSent < 500)
        {
            Lobby::menuNotice("HBC: wait for the previous lobby action.");
            return;
        }
        if (!RosterPolicy::targetUnchanged(*action, snapshot()))
            return;
        pending = *action;
        sentAt = lastSent = now;
        if (!Lobby::mapSend(action->command))
        {
            pending.reset();
            return;
        }
        Config::log("roster action sent kind=%d slot=%u command=%s", static_cast<int>(action->kind),
            action->slot, action->command.c_str());
        if (sound)
            UiFeedback::click(false);
        Roster::refresh();
    }

    void dispatchNewMatch()
    {
        if (!waitingAgain)
            return;
        if (!valid() || !endScreen() || !Lobby::menuAllowed(screen) ||
            !RosterPolicy::targetUnchanged(*waitingAgain, snapshot()))
        {
            waitingAgain.reset();
            return;
        }
        // Waiting for New Match must not make Roster::busy(): that would prevent
        // the map queue from finishing its seed cleanup and deadlock both actions.
        if (Maps::busy() || Roster::busy() || !Lobby::priorityReady() ||
            !RosterPolicy::again(snapshot(), true, true))
            return;
        const auto now = GetTickCount64();
        if (lastSent && now - lastSent < 500)
            return;
        const auto action = *waitingAgain;
        waitingAgain.reset();
        request(action, false);
    }

    LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR)
    {
        if (msg == WM_NCDESTROY)
        {
            RemoveWindowSubclass(hwnd, proc, tag);
            return DefSubclassProc(hwnd, msg, wp, lp);
        }
        if (!valid() || !Lobby::menuAllowed(screen))
            return DefSubclassProc(hwnd, msg, wp, lp);
        if (msg == WM_MOUSEMOVE || msg == WM_MOUSELEAVE)
        {
            auto list = screen + playerOffset();
            const POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            auto row = msg == WM_MOUSEMOVE ? item(list, hit(list, point)) : nullptr;
            const auto s = snapshot();
            const auto slot = row ? f<unsigned>(row, 4) : 13;
            const bool hot = row && RosterPolicy::host(s, slot, true) && !AgainButton::hasStart() &&
                             (!endScreen() || s.players[0].synchronized) && lampHit(list, point) &&
                             !pending;
            if (hot != hovered)
            {
                hovered = hot;
                Roster::refresh();
                dirty();
            }
            if (msg == WM_MOUSEMOVE)
            {
                TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&track);
            }
        }
        return DefSubclassProc(hwnd, msg, wp, lp);
    }
}

bool Roster::busy()
{
    return pending.has_value() || waitingKick.has_value() || !removals.empty();
}

void Roster::bind(BYTE* lobby)
{
    disable();
    screen = lobby;
    thread = GetCurrentThreadId();
    players = f<HWND>(screen + playerOffset(), 0x20);
    teams = f<HWND>(screen + teamOffset(), 0x20);
    if (!valid() || !Lobby::menuAllowed(lobby) || !SetWindowSubclass(players, proc, tag, 0))
    {
        disable();
        return;
    }
    RosterButton::create(screen);
    AgainButton::create(screen);
    Config::log("roster controls bound players=%p teams=%p host_slot=0", players, teams);
    refresh();
}

void Roster::disable()
{
    removals.clear();
    pending.reset();
    waitingKick.reset();
    waitingAgain.reset();
    AgainButton::destroy();
    RosterButton::destroy();
    if (valid())
    {
        if (ownRemovalExposed && !endScreen())
        {
            const auto state = snapshot();
            f<BYTE>(screen, 0x3e588) = state.local < 13 && state.players[state.local].ready ? 0 : 1;
        }
        hovered = false;
        pending.reset();
        auto list = screen + playerOffset();
        if (!endScreen())
            for (int i = 0; i < f<int>(list, 0x114) && i < 13; ++i)
                if (auto row = item(list, i))
                {
                    const auto slot = f<unsigned>(row, 4);
                    if (slot < 13)
                        f<int>(row, 8) = nativeFrame(slot);
                }
        dirty();
        RemoveWindowSubclass(players, proc, tag);
    }
    screen = nullptr;
    players = teams = nullptr;
    thread = 0;
    pending.reset();
    hovered = false;
    sentAt = lastSent = 0;
    lastHostImage = -1;
    lastHostPhase = false;
    ownRemovalExposed = false;
}

void Roster::refresh()
{
    if (!valid() || !Lobby::menuAllowed(screen))
        return;
    auto list = screen + playerOffset();
    const auto s = snapshot();
    // Native 4BFF30 disables CTeamList's click byte when our lamp is lit. Keep
    // removal available; the handler below sends native ready-off then removal.
    // This is the list's input flag, never the authoritative player-ready byte.
    if (!endScreen() && !f<BYTE>(screen, 0x1052e) && s.local < 13 && s.players[s.local].ready)
    {
        if (!f<BYTE>(screen, 0x3e588))
        {
            f<BYTE>(screen, 0x3e588) = 1;
            ownRemovalExposed = true;
        }
    }
    bool hostReady = false;
    bool placed = false;
    for (int i = 0; i < f<int>(list, 0x114) && i < 13; ++i)
        if (auto row = item(list, i))
        {
            if (!RosterPolicy::host(s, f<unsigned>(row, 4), true))
                continue;
            // Show only native received readiness, including the original icon fallback.
            // End rows are owned by the native phase renderer. Do not replace clock 9
            // from flags before that renderer has actually switched the row to a lamp.
            const int frame = endScreen() ? f<int>(row, 8) : nativeFrame(0);
            hostReady = RosterPolicy::lampVisible(endScreen(), s.players[0].synchronized, frame);
            if (endScreen() &&
                (lastHostImage != frame || lastHostPhase != s.players[0].synchronized))
            {
                lastHostImage = frame;
                lastHostPhase = s.players[0].synchronized;
                Config::log("HB round row phase_ack=%d native_image=%d lamp_overlay=%d",
                    lastHostPhase, frame, hostReady);
            }
            if (!endScreen() && f<int>(row, 8) != frame)
            {
                f<int>(row, 8) = frame;
                dirty();
            }
            if (RosterButton::exists())
            {
                // Native 41FDA0 places the first image at clip.left+indent+2 and row.top.
                // Align with that icon origin rather than centering within the row.
                const int height = f<int>(list, 0x2ec);
                const int top = f<int>(list, 0x294) + f<int>(list, 0x2c8) + i * height;
                const int left = f<int>(list, 0x290) + f<int>(list, 0x2c4) + 2;
                const auto extent = RosterButton::extent();
                RECT cell{left, top, left + extent.cx, top + extent.cy};
                const bool visible =
                    hostReady && (GetWindowLongPtr(players, GWL_STYLE) & WS_VISIBLE) &&
                    cell.top >= f<int>(list, 0x294) && cell.bottom <= f<int>(list, 0x29c);
                MapWindowPoints(players, f<HWND>(screen, 0x20), reinterpret_cast<POINT*>(&cell), 2);
                RosterButton::place(cell, visible, frame != 0, !busy());
                placed = true;
            }
        }
    // New Match exists while players return; the native HB row's clock/lamp
    // controls only the mini-lamp overlay, not this button's visibility.
    AgainButton::place(endScreen(),
        s.players[0].present && RosterPolicy::allSynchronized(s) && !busy() && !waitingAgain);
    AgainButton::placeStart(true, s.players[0].ready,
        hostReady && (!endScreen() || RosterPolicy::allSynchronized(s)) && !busy() &&
            !waitingAgain && !Maps::busy());
    if (RosterButton::exists() && !placed)
    {
        RECT empty{};
        RosterButton::place(empty, false, false, false);
    }
}

bool Roster::command(WPARAM wp, LPARAM lp)
{
    if (valid() && Lobby::menuAllowed(screen) && LOWORD(wp) == AgainButton::startId &&
        HIWORD(wp) == BN_CLICKED && AgainButton::ownsStart(reinterpret_cast<HWND>(lp)))
    {
        const auto state = snapshot();
        if (!busy() && !waitingAgain && (!endScreen() || RosterPolicy::allSynchronized(state)))
            request(RosterPolicy::toggleStart(state, true), false);
        refresh();
        return true;
    }
    if (!valid() || !endScreen() || !Lobby::menuAllowed(screen) || LOWORD(wp) != AgainButton::id ||
        HIWORD(wp) != BN_CLICKED || !AgainButton::owns(reinterpret_cast<HWND>(lp)))
        return false;
    const auto action = RosterPolicy::again(snapshot(), true, true);
    if (!busy() && !waitingAgain && action && AgainButton::confirmNewMatch() && valid() &&
        endScreen() && Lobby::menuAllowed(screen) && !waitingAgain &&
        RosterPolicy::targetUnchanged(*action, snapshot()))
    {
        waitingAgain = *action;
        Config::log("New Match confirmed; waiting for outstanding map/lobby updates");
        dispatchNewMatch();
    }
    refresh();
    return true;
}

void Roster::cancelNewMatch()
{
    if (!waitingAgain)
        return;
    waitingAgain.reset();
    Config::log("queued New Match cancelled");
    refresh();
}

void Roster::cancelQueued()
{
    removals.clear();
    waitingKick.reset();
    waitingAgain.reset();
    refresh();
}

void Roster::listRefreshed(void* object)
{
    if (valid() && endScreen() && object == screen + playerOffset())
        refresh();
}

void Roster::roundReturnReceived()
{
    if (pending && pending->kind == RosterPolicy::Kind::Again)
        Config::log(
            "Again received native return-to-lobby packet; keeping controls busy until transition");
}

bool Roster::notification(WPARAM, LPARAM lp)
{
    if (!lp || !valid())
        return false;
    const auto& hdr = *reinterpret_cast<const NMHDR*>(lp);
    if (!Lobby::menuAllowed(screen))
        return false;
    if (RosterButton::owns(hdr.hwndFrom) && hdr.idFrom == RosterButton::id)
    {
        // Native GraphicButton already provides its click audio and pressed frame.
        if (hdr.code == static_cast<UINT>(-2))
            request(RosterPolicy::toggleStart(snapshot(), true), false);
        return true;
    }
    if (hdr.code != static_cast<UINT>(-2))
        return false;
    const bool player = hdr.hwndFrom == players && hdr.idFrom == playerId();
    const bool team = hdr.hwndFrom == teams && hdr.idFrom == teamId();
    if (!player && !team)
        return false;
    // End-of-round team/player rows retain their native behavior; only the HB
    // lamp is adapted here. Remove/Kick remain ordinary-lobby operations.
    if (endScreen() && team)
        return false;
    const int index =
        *reinterpret_cast<const int*>(reinterpret_cast<const BYTE*>(lp) + sizeof(NMHDR));
    auto list = screen + (player ? playerOffset() : teamOffset());
    auto row = item(list, index);
    if (!row)
        return true;
    const auto slot = f<unsigned>(row, 4);
    const auto s = snapshot();
    if (endScreen() && slot != 0)
        return false;
    if (team)
    {
        const auto route = RosterPolicy::removalRoute(s, slot, true);
        if (route == RosterPolicy::RemovalRoute::NativeOwn)
        {
            Lobby::prioritizeRoster();
            if (RosterPolicy::unlightOwnRemoval(s, slot))
            {
                if (f<BYTE>(screen, 0x1052e))
                    return true; // Native countdown click starts a game.
                using ToggleReady = int(__thiscall*)(BYTE*);
                reinterpret_cast<ToggleReady>(Hooks::address(0xbed20))(screen);
                Config::log(
                    "own team removal: native ready-off requested before native remove slot=%u",
                    slot);
            }
            Config::log("own team removal delegated to native handler slot=%u", slot);
            return false;
        }
        if (route == RosterPolicy::RemovalRoute::BotOther)
            requestRemoval(slot);
        return true;
    }
    POINT point{};
    GetCursorPos(&point);
    ScreenToClient(players, &point);
    if (slot == 0)
    {
        if (!AgainButton::hasStart() && lampHit(list, point))
            request(RosterPolicy::toggleStart(s, true));
    }
    else
        request(RosterPolicy::kick(s, slot, true));
    return true;
}

void Roster::chat(std::string_view text)
{
    if (pending && pending->kind == RosterPolicy::Kind::Start && RosterPolicy::startQueued(text))
    {
        Config::log("roster start accepted; HB waiting for player readiness");
        if (RosterPolicy::confirmed(*pending, snapshot()))
            pending.reset();
        refresh();
        return;
    }
    if (pending && CommandQueue::rejection(std::string(text)))
    {
        Lobby::menuNotice("HBC: bot rejected the lobby action; queued removals cancelled.");
        pending.reset();
        removals.clear();
        refresh();
    }
}

void Roster::received()
{
    if (!valid())
        return;
    if (pending && RosterPolicy::confirmed(*pending, snapshot()))
    {
        Config::log("roster action confirmed kind=%d slot=%u", static_cast<int>(pending->kind),
            pending->slot);
        pending.reset();
    }
    if (!removals.empty())
    {
        removals.prune(snapshot());
        dispatchRemoval();
    }
    refresh();
}

void Roster::pump()
{
    if (pending && GetTickCount64() - sentAt >= 8000)
    {
        Lobby::menuNotice(
            "HBC: lobby action has no received confirmation; queued removals cancelled.");
        pending.reset();
        removals.clear();
        refresh();
    }
    if (waitingKick && !pending && valid() && Lobby::priorityReady())
    {
        const auto action = *waitingKick;
        waitingKick.reset();
        if (RosterPolicy::targetUnchanged(action, snapshot()))
        {
            pending = action;
            sentAt = lastSent = GetTickCount64();
            if (!Lobby::mapSend(action.command))
                pending.reset();
            else
                Config::log("priority roster kick sent slot=%u command=%s", action.slot,
                    action.command.c_str());
        }
        refresh();
    }
    dispatchRemoval();
    dispatchNewMatch();
}
