// Exercise the actual round-end command handler and a real map transaction.
#include "../src/Roster.cpp"
#include "MapQueue.h"
#include <vector>
#include <cstdio>

namespace Fixture
{
    std::array<BYTE, 13 * 0x78> playerData{};
    std::array<BYTE, 6 * 0xd7b> teamData{};
    unsigned local = 1;
    void** samples = nullptr;
    MapQueue::Queue map;
    MapPolicy::State accepted{};
    HWND root = nullptr, again = nullptr, start = nullptr;
    bool enabled = false, allowed = true, busyInConfirmation = false, consent = true;
    bool transportReady = true;
    unsigned confirmations = 0, sends = 0;
    std::string wire;
}

namespace Hooks
{
    BYTE* address(DWORD rva)
    {
        if (rva == 0x4779e0)
            return reinterpret_cast<BYTE*>(&Fixture::local);
        if (rva >= 0x4779e4 && rva < 0x4779e4 + Fixture::playerData.size())
            return Fixture::playerData.data() + rva - 0x4779e4;
        if (rva >= 0x477ffc && rva < 0x477ffc + Fixture::teamData.size())
            return Fixture::teamData.data() + rva - 0x477ffc;
        if (rva == 0x2ac748)
            return reinterpret_cast<BYTE*>(&Fixture::samples);
        return reinterpret_cast<BYTE*>(0x400000 + rva);
    }
}

namespace Config
{
    void log(const char*, ...) {}
}

namespace Lobby
{
    bool menuAllowed(void*)
    {
        return Fixture::allowed;
    }

    bool mapReady()
    {
        return Fixture::allowed && !Roster::busy();
    }

    bool mapSend(const std::string& text)
    {
        ++Fixture::sends;
        Fixture::wire = text;
        return true;
    }

    bool priorityReady()
    {
        return Fixture::transportReady;
    }

    void prioritizeRoster() {}

    void menuNotice(const char*) {}
}

namespace Maps
{
    bool busy()
    {
        return Fixture::map.busy();
    }
}

namespace RosterButton
{
    bool create(BYTE*)
    {
        return false;
    }

    void destroy() {}

    bool owns(HWND)
    {
        return false;
    }

    bool exists()
    {
        return false;
    }

    SIZE extent()
    {
        return {18, 18};
    }

    void place(const RECT&, bool, bool, bool) {}
}

namespace AgainButton
{
    bool create(BYTE*)
    {
        return true;
    }

    void destroy() {}

    bool owns(HWND h)
    {
        return h == Fixture::again;
    }

    bool ownsStart(HWND h)
    {
        return h && h == Fixture::start;
    }

    bool hasStart()
    {
        return Fixture::start != nullptr;
    }

    void placeStart(bool, bool, bool) {}

    void place(bool visible, bool enabled)
    {
        Fixture::enabled = visible && enabled;
        EnableWindow(Fixture::again, Fixture::enabled);
    }

    bool confirmNewMatch()
    {
        ++Fixture::confirmations;
        if (Fixture::busyInConfirmation)
            Fixture::map.enqueue(MapPolicy::Kind::Water, 20, Fixture::accepted, 0);
        return Fixture::consent;
    }
}

int main()
{
    using namespace Fixture;
    unsigned failed = 0;
    auto check = [&](bool yes, const char* text) {
        if (!yes)
        {
            ++failed;
            std::printf("FAIL %s\n", text);
        }
    };
    root = CreateWindowExA(
        0, "STATIC", "", 0, 0, 0, 640, 480, nullptr, nullptr, GetModuleHandle(nullptr), nullptr);
    if (!root)
        return 2;
    std::vector<BYTE> object(0x42000);
    screen = object.data();
    thread = GetCurrentThreadId();
    f<void*>(screen, 0) = Hooks::address(0x25c238);
    f<HWND>(screen, 0x20) = root;
    players = CreateWindowExA(0, "LISTBOX", "", WS_CHILD, 0, 0, 100, 100, root,
        reinterpret_cast<HMENU>(0x6c0), nullptr, nullptr);
    teams = CreateWindowExA(0, "LISTBOX", "", WS_CHILD, 100, 0, 100, 100, root,
        reinterpret_cast<HMENU>(0x6bd), nullptr, nullptr);
    again = CreateWindowExA(0, "BUTTON", "New Match", WS_CHILD, 0, 200, 100, 30, root,
        reinterpret_cast<HMENU>(AgainButton::id), nullptr, nullptr);
    f<void*>(screen + playerOffset(), 0) = Hooks::address(0x25c9d0);
    f<void*>(screen + teamOffset(), 0) = Hooks::address(0x25cb60);
    std::memcpy(playerData.data(), "HostingBuddy", 13);
    playerData[0x74] = playerData[0x75] = 1;
    accepted.kind = 2;
    accepted.subtype = 0;
    auto click = [&] {
        return Roster::command(
            MAKEWPARAM(AgainButton::id, BN_CLICKED), reinterpret_cast<LPARAM>(again));
    };
    auto blocked = [&](const char* phase) {
        Roster::pump();
        Roster::refresh();
        check(!enabled && !IsWindowEnabled(again), phase);
        const auto before = confirmations;
        click();
        check(confirmations == before && sends == 0,
            "queued New Match opens no repeated confirmation and sends nothing before map completion");
        check(!Roster::busy(), "deferred New Match leaves the map dispatcher unblocked");
    };
    Roster::refresh();
    check(enabled, "idle synchronized round end enables New Match");
    check(map.enqueue(MapPolicy::Kind::Style, 1, accepted, 0, 123),
        "enqueue style with explicit seed");
    Roster::refresh();
    check(enabled, "map work still allows requesting New Match");
    click();
    check(confirmations == 1 && sends == 0,
        "confirmation during map work records intent without sending");
    blocked("accepted deferred request disables duplicate clicks");
    auto tick = [&](uint64_t now) {
        map.tick(now, accepted, [](const std::string&) { return true; });
    };
    tick(0);
    check(map.phase() == MapQueue::Phase::Setting, "style setting in flight");
    blocked("style acknowledgement disables New Match");
    auto setting = MapPolicy::request(MapPolicy::Kind::Style, 1, accepted);
    map.chat("SYS::ALL:" + setting->ack);
    tick(500);
    check(map.phase() == MapQueue::Phase::Seed, "explicit seed in flight");
    blocked("seed acknowledgement disables New Match");
    map.chat("SYS::ALL:The land seed will be set to 0x7B for the next random map generated.");
    tick(1000);
    check(map.phase() == MapQueue::Phase::Map, "map reload in flight");
    blocked("received map still required");
    accepted.subtype = 1;
    accepted.landSeed = 123;
    map.received(accepted);
    blocked("received map with pending seed cleanup keeps New Match disabled");
    tick(1500);
    check(map.phase() == MapQueue::Phase::Clear, "seed cleanup in flight");
    blocked("default-seed acknowledgement still required");
    map.chat(
        "SYS::ALL:The land seed will be left at the default value for the next random map generated.");
    transportReady = false;
    Roster::pump();
    Roster::refresh();
    check(sends == 0 && !enabled, "completed map still respects the shared transport pacing");
    transportReady = true;
    Roster::pump();
    Roster::refresh();
    check(!map.busy() && sends == 1 && wire == "!again" && !enabled,
        "cleanup acknowledgement automatically sends exactly one deferred !again");
    const auto before = confirmations;
    click();
    check(confirmations == before && sends == 1,
        "outstanding !again suppresses repeated confirmation");
    pending.reset();
    sends = confirmations = 0;
    consent = false;
    Roster::refresh();
    click();
    Roster::pump();
    check(sends == 0 && confirmations == 1 && enabled,
        "cancelled confirmation leaves idle button available and queues nothing");
    consent = true;
    busyInConfirmation = true;
    click();
    Roster::refresh();
    check(confirmations == 2 && sends == 0 && !enabled,
        "map queued inside confirmation defers the confirmed action");
    map.reset();
    Roster::pump();
    Roster::refresh();
    check(
        sends == 1 && !enabled, "map started during confirmation also drains before deferred send");
    pending.reset();
    sends = 0;
    busyInConfirmation = false;
    map.enqueue(MapPolicy::Kind::Water, 20, accepted, 0);
    Roster::refresh();
    click();
    Roster::cancelNewMatch();
    map.reset();
    Roster::pump();
    Roster::refresh();
    check(
        sends == 0 && enabled, "explicit cancellation discards only the unsent New Match request");
    map.enqueue(MapPolicy::Kind::Water, 20, accepted, 0);
    click();
    playerData[0] = 'X';
    map.reset();
    Roster::pump();
    Roster::refresh();
    check(sends == 0 && enabled,
        "changed host identity cancels the old request instead of applying it to a replacement");
    playerData[0] = 'H';
    click();
    check(sends == 1 && wire == "!again",
        "idle New Match still sends immediately after confirmation");
    pending.reset();
    sends = 0;
    map.enqueue(MapPolicy::Kind::Water, 20, accepted, 0);
    click();
    waitingKick = RosterPolicy::Action{RosterPolicy::Kind::Kick, 2, "Guest", "!kick Guest"};
    check(removals.add({RosterPolicy::Kind::Remove, 0, "Team", "!remove 1"}),
        "queue a team removal before cancellation");
    pending = RosterPolicy::Action{RosterPolicy::Kind::Start, 0, "HostingBuddy", "!start"};
    sentAt = GetTickCount64();
    Roster::cancelQueued();
    check(!waitingAgain && !waitingKick && removals.empty(),
        "cancellation clears every unsent roster action");
    check(pending && pending->command == "!start" && Roster::busy(),
        "cancellation preserves an already-sent roster action");
    map.reset();
    Roster::pump();
    check(pending && sends == 0, "cancelled actions are not sent while the reply is outstanding");
    playerData[0x76] = 1;
    Roster::received();
    Roster::pump();
    check(!pending && !Roster::busy() && sends == 0,
        "the outstanding roster reply drains without restarting cancelled actions");
    playerData[0x76] = 0;
    start = CreateWindowExA(0, "BUTTON", "Next Round", WS_CHILD, 0, 150, 100, 30, root,
        reinterpret_cast<HMENU>(AgainButton::startId), nullptr, nullptr);
    const auto startClick = [&] {
        return Roster::command(
            MAKEWPARAM(AgainButton::startId, BN_CLICKED), reinterpret_cast<LPARAM>(start));
    };
    playerData[0x75] = 0;
    check(startClick() && sends == 0, "native Next Round waits for round synchronization");
    playerData[0x75] = 1;
    transportReady = false;
    check(startClick() && sends == 0, "Next Round respects the shared chat interval");
    transportReady = true;
    check(startClick() && sends == 1 && wire == "!start",
        "native Next Round uses the shared confirmed start path");
    startClick();
    check(sends == 1, "native Start does not resend while its acknowledgement is outstanding");
    playerData[0x76] = 1;
    Roster::received();
    check(startClick() && sends == 2 && wire == "!stop",
        "armed native Start cancels instead of force-readying players with a second !start");
    playerData[0x76] = 0;
    Roster::received();
    sends = 0;
    DestroyWindow(start);
    start = nullptr;
    map.enqueue(MapPolicy::Kind::Water, 20, accepted, 0);
    click();
    Roster::disable();
    map.reset();
    Roster::pump();
    check(sends == 0, "screen teardown cannot carry New Match into a later session");
    pending.reset();
    screen = nullptr;
    players = teams = nullptr;
    DestroyWindow(root);
    std::printf("new-match regression failures=%u\n", failed);
    return failed ? 1 : 0;
}
