#include "RosterPolicy.h"
#include "RosterRemovals.h"
#include <cstdio>
using namespace RosterPolicy;

int main()
{
    int fails = 0;
    auto check = [&](bool b, const char* text) {
        if (!b)
        {
            ++fails;
            printf("FAIL %s\n", text);
        }
    };
    {
        State state;
        state.local = 2;
        state.teams[1] = {true, "Mine", 2};
        state.teams[4] = {true, "Other", 3};
        check(removalRoute(state, 1, true) == RemovalRoute::NativeOwn && !remove(state, 1, true),
            "own team uses native route without constructing a bot command");
        check(removalRoute(state, 1, false) == RemovalRoute::NativeOwn,
            "guest retains native own-team removal");
        check(removalRoute(state, 4, true) == RemovalRoute::BotOther &&
                  remove(state, 4, true)->command == "!remove 2",
            "creator moderates foreign team using confirmed compact number");
        check(
            removalRoute(state, 4, false) == RemovalRoute::Unavailable && !remove(state, 4, false),
            "guest cannot moderate foreign team");
        check(removalRoute(state, 0, true) == RemovalRoute::Unavailable &&
                  removalRoute(state, 6, true) == RemovalRoute::Unavailable,
            "absent or invalid team has no removal route");
    }
    State s;
    s.local = 1;
    s.players[0] = {true, "WormNet"};
    s.players[1] = {true, "Owner"};
    s.players[4] = {true, "Guest"};
    {
        State roster;
        roster.teams[1] = {true, "A", 1};
        roster.teams[4] = {true, "B", 1};
        roster.teams[5] = {true, "C", 2};
        RosterRemovals queue;
        check(queue.add(*remove(roster, 4, true)) && queue.add(*remove(roster, 1, true)),
            "queue distinct stable team targets");
        check(!queue.add(*remove(roster, 4, true)) && queue.contains(4, roster) &&
                  queue.contains(1, roster),
            "duplicate foreign removal intents suppressed without changing received teams");
        check(queue.next(roster)->command == "!remove 2",
            "first command uses received compact number");
        roster.teams[4].present = false;
        check(queue.next(roster)->slot == 1 && queue.next(roster)->command == "!remove 1",
            "received removal advances queue and recomputes next compact number");
        roster.teams[1].owner = 2;
        check(!queue.next(roster) && !queue.contains(1, roster),
            "same-name slot recycled by another owner cannot inherit queued removal");
        queue.add(*remove(roster, 5, true));
        queue.clear();
        check(!queue.contains(5, roster) && roster.teams[5].present,
            "rejection/timeout clears intent without changing received state");
    }
    check(host(s, 0, true) && !host(s, 4, true) && !host(s, 0, false),
        "native host slot plus creator gate, independent of nickname aliases");
    s.players[0].nickname = "GuestNamedHost";
    check(start(s, true)->command == "!start",
        "host identity does not require HostingBuddy/WormNet caption");
    s.players[4].nickname = "HostingBuddy";
    check(kick(s, 4, true)->command == "!kick HostingBuddy",
        "matching display name in another slot cannot steal host lamp");
    check(!kick(s, 0, true) && !kick(s, 1, true) && !kick(s, 4, false) && !kick(s, 13, true),
        "protect server/self and disable guest moderation");
    s.players[4].nickname = std::string("\x80\x81\x82\x83\x84", 5);
    auto a = kick(s, 4, true);
    check(a && a->command == std::string("!kick ") + s.players[4].nickname,
        "synthetic WA glyph nickname bytes preserved verbatim");
    for (unsigned byte = 1; byte < 256; ++byte)
    {
        s.players[4].nickname = std::string(1, static_cast<char>(byte));
        auto raw = kick(s, 4, true);
        check(byte == 10 || byte == 13
                  ? !raw
                  : raw && raw->command == std::string("!kick ") + s.players[4].nickname,
            "network nickname bytes bypass edit/glyph table restrictions except line separators");
    }
    s.players[4].nickname = "A B'\";";
    check(kick(s, 4, true)->identity == s.players[4].nickname,
        "punctuation/spaces use full nickname without UI clipping or escaping changes");
    s.players[4].nickname = "bad\r\n!start";
    check(!kick(s, 4, true), "reject command delimiters");
    s.players[4].nickname = "01234567890123456";
    check(!kick(s, 4, true), "reject unknown oversized native nickname");
    s.players[4].nickname = a->identity;
    check(targetUnchanged(*a, s) && !confirmed(*a, s), "send is not a kick acknowledgement");
    s.players[4].nickname = "Replacement";
    check(!targetUnchanged(*a, s) && confirmed(*a, s),
        "original target gone; recycled row does not preserve old identity");
    s.teams[1] = {true, "First"};
    s.teams[4] = {true, "Second"};
    auto team = remove(s, 4, true);
    check(team && team->command == "!remove 2",
        "HB uses compact active-team numbers despite native holes");
    s.teams[1].present = false;
    check(remove(s, 4, true)->command == "!remove 1",
        "number recomputed from current confirmed roster before every click");
    check(!remove(s, 0, true) && !remove(s, 4, false) && !remove(s, 6, true),
        "only present teams and creator may remove");
    check(!confirmed(*team, s), "changed neighbour is not confirmation of team removal");
    s.teams[4].present = false;
    check(confirmed(*team, s), "received team disappearance confirms removal");
    auto go = start(s, true);
    check(go && !confirmed(*go, s), "start waits for native session/game transition");
    check(toggleStart(s, true)->command == "!start",
        "unlit confirmed host requests arming, independent of hover sprite");
    s.players[0].ready = true;
    auto stop = toggleStart(s, true);
    check(stop && stop->command == "!stop" && stop->kind == Kind::Stop && !confirmed(*stop, s) &&
              confirmed(*go, s),
        "lit confirmed host cancels instead of sending dangerous repeated start");
    s.players[0].ready = false;
    check(confirmed(*stop, s) && !confirmed(*go, s),
        "received off state confirms stop, not sending or another player's readiness");
    const auto waiting =
        "Not all players have lit up. The game will start once every player lights up, use !stop or turn your light off to cancel.";
    check(startQueued(std::string("SYS::ALL:") + waiting) &&
              !startQueued(std::string("GLB:Fake:ALL:") + waiting) &&
              !startQueued("SYS::ALL:Error: This game has no teams."),
        "trusted queued-start acknowledgement is separate from game start and cannot be spoofed by player chat");
    s.players[0].present = false;
    check(!start(s, true), "missing current host disables lamp");
    s.players[0].present = true;
    check(rowFrame(0, true, false) == 9 && rowFrame(1, true, false) == 9,
        "round clock takes priority over both ready lamp states until phase ACK");
    check(rowFrame(0, true, true) == 0 && rowFrame(1, true, true) == 1 &&
              rowFrame(1, false, false) == 1,
        "ACK restores received lamp; ordinary lobby has no round-clock gate");
    check(!lampVisible(true, false, 0) && !lampVisible(true, true, 9) &&
              lampVisible(true, true, 0) && lampVisible(false, false, 0),
        "mini-button waits for both phase acknowledgement and native clock-to-lamp presentation; ordinary lobby unaffected");
    check(!again(s, true, true), "again waits for all present players' phase acknowledgement");
    for (auto& p : s.players)
        p.synchronized = true;
    auto replay = again(s, true, true);
    check(replay && replay->command == "!again" && !confirmed(*replay, s),
        "Again is a request; ready state cannot acknowledge a screen transition");
    check(!again(s, false, true) && !again(s, true, false),
        "again UI restricted to verified creator on results screen");
    s.local = 1;
    s.teams[2] = {true, "Own", 1};
    s.players[1].ready = true;
    check(unlightOwnRemoval(s, 2),
        "lit own removal requests native ready-off before native team removal");
    s.players[1].ready = false;
    check(!unlightOwnRemoval(s, 2), "unlit own removal does not toggle the lamp on");
    s.players[1].ready = true;
    s.teams[2].owner = 4;
    check(!unlightOwnRemoval(s, 2), "foreign moderation cannot change our lamp");
    s.local = 13;
    check(!unlightOwnRemoval(s, 2), "invalid local slot cannot toggle readiness");
    return fails ? 1 : 0;
}
