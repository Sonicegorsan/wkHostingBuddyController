#include "Ownership.h"
#include <cstdio>
#include <vector>
#include <cstring>
using namespace Ownership;

namespace
{
    int failures = 0;

    void check(bool ok, const char* name)
    {
        if (!ok)
        {
            std::printf("FAILED: %s\n", name);
            ++failures;
        }
    }

    std::vector<unsigned short> packet(const std::string& chat, unsigned& size)
    {
        size = static_cast<unsigned>(chat.size() + 3);
        std::vector<unsigned short> data((size + 1) / 2, 0);
        memcpy(reinterpret_cast<char*>(data.data()) + 2, chat.c_str(), chat.size() + 1);
        return data;
    }

    Verdict replacement(std::string_view event, std::string_view)
    {
        return event == "future authoritative event" ? Verdict::Creator : Verdict::Unknown;
    }
}

int main()
{
    check(!nativeReturning(259328) && nativeReturning(259329),
        "factory flag uses CL rather than dirty high bits");
    // Representative chat envelopes with synthetic player and game identities.
    const std::string owner =
        "SYS::ALL:Welcome to your game, HostPlayer. Feel free to adjust the game's settings - type !help for a list of commands.";
    const std::string guest = "SYS::ALL:Welcome to OtherHost's game, GuestOne.";
    Session creator{123, "1001001", "HostPlayer", 1};
    Session visitor{456, "1001002", "GuestOne", 2};
    Gate gate;
    check(!gate.canControl(creator), "no grant before observed entry");
    gate.start(creator, 100);
    check(!gate.observe(creator, "GLB:Other:ALL:" + owner, 101), "player chat cannot grant");
    check(!gate.observe(creator, "SYS:HBC:ALL:" + owner, 101), "local HBC display cannot grant");
    check(!gate.observe(creator, owner + "extra", 101), "substring match cannot grant");
    auto changed = creator;
    changed.nickname = "Other";
    check(welcome(owner, changed.nickname) == Verdict::Unknown, "greeting must name local player");
    check(gate.observe(creator, owner, 200) && gate.canControl(creator), "creator greeting grants");
    check(!gate.observe(creator, owner, 201), "duplicate greeting cannot re-arm");
    changed = creator;
    changed.gameId = "1001002";
    check(!gate.canControl(changed), "room change invalidates permission");
    changed = creator;
    changed.instance++;
    check(!gate.canControl(changed), "new dialog cannot inherit permission");
    changed = creator;
    changed.slot = 2;
    check(!gate.canControl(changed), "different local slot cannot inherit permission");
    changed = creator;
    changed.destination = "other-server";
    check(!gate.canControl(changed), "different server cannot inherit permission");
    changed = creator;
    changed.port = 47074;
    check(!gate.canControl(changed), "different port cannot inherit permission");
    changed = creator;
    changed.instance++;
    Gate round = gate;
    check(!round.resumeRound(changed, false, true), "ordinary entry cannot reuse a round ticket");
    check(!round.resumeRound(changed, true, false), "disconnected round cannot reuse a grant");
    auto foreign = changed;
    foreign.gameId = "999";
    check(!round.resumeRound(foreign, true, true), "different game cannot resume");
    foreign = changed;
    foreign.destination = "different-server";
    check(!round.resumeRound(foreign, true, true), "different server cannot resume");
    foreign = changed;
    foreign.slot = 2;
    check(!round.resumeRound(foreign, true, true), "different slot cannot resume");
    foreign = changed;
    foreign.nickname = "Other";
    check(!round.resumeRound(foreign, true, true), "different player cannot resume");
    foreign = changed;
    foreign.port = 47074;
    check(!round.resumeRound(foreign, true, true), "different port cannot resume");
    check(round.resumeRound(changed, true, true) && round.canControl(changed),
        "explicit native round return rebinds prior verified grant");
    auto endAgain = changed;
    endAgain.instance += 100;
    check(round.resumeRound(endAgain, true, true) && round.canControl(endAgain) &&
              !round.canControl(changed),
        "next result dialog replaces the prior instance without losing verified identity");
    auto lobbyAgain = endAgain;
    lobbyAgain.instance += 100;
    check(round.resumeRound(lobbyAgain, true, true) && round.canControl(lobbyAgain) &&
              !round.canControl(endAgain),
        "again from result screen returns the same creator grant to a new main lobby");
    round.invalidate();
    check(!round.resumeRound(creator, true, true), "revoked round ticket cannot resume");
    gate.reset();
    check(!gate.canControl(creator), "disconnect clears evidence");
    gate.start(visitor, 300);
    check(gate.observe(visitor, guest, 301) && !gate.canControl(visitor), "guest greeting denies");
    const std::string visitorOwner =
        "SYS::ALL:Welcome to your game, GuestOne. Feel free to adjust the game's settings - type !help for a list of commands.";
    check(!gate.observe(visitor, visitorOwner, 302) && !gate.canControl(visitor),
        "guest cannot gain from a later replay");
    gate.start(creator, 1000);
    check(gate.observe(creator, owner, 1001),
        "entry grant does not require a roster packet in lobby handler");
    gate.start(creator, 1000);
    check(!gate.observe(creator, owner, 11001) && !gate.canControl(creator),
        "late greeting cannot grant");
    gate.start(creator, 1000);
    gate.observe(creator, owner, 1001);
    check(gate.observe(creator, "SYS::ALL:Welcome to Other's game, HostPlayer.", 20000) &&
              !gate.canControl(creator),
        "contrary assertion revokes even after entry window");
    gate.start(creator, 1000);
    gate.invalidate();
    check(!gate.observe(creator, owner, 1001), "invalidated session cannot replay grant");
    Gate future(replacement);
    future.start(creator, 1000);
    check(future.observe(creator, "future authoritative event", 1001) && future.canControl(creator),
        "provider replacement leaves gate contract intact");
    unsigned size = 0;
    auto data = packet(owner, size);
    check(serverChat(data.data(), size) == owner, "native receive payload is parsed at byte 2");
    check(serverChat(data.data(), size - 1).empty(), "unterminated payload rejected");
    check(serverChat(nullptr, size).empty() && serverChat(data.data(), 2).empty(),
        "short or null payload rejected");
    data[0] = 13;
    check(serverChat(data.data(), size).empty(), "scheme packet cannot supply chat evidence");
    data = packet(owner, size);
    data.push_back(0x4141);
    check(serverChat(data.data(), static_cast<unsigned>(data.size() * 2)).empty(),
        "hidden trailing envelope rejected");
    check(serverChat(data.data(), 4097).empty(), "oversized payload rejected before reading");
    if (failures)
        return 1;
    std::puts(
        "owner/guest envelopes, provenance, lifecycle, expiry and replaceable evidence provider passed");
    return 0;
}
