#include "LobbyDispatch.h"
#include "Settings.h"
#include <cstdio>
#include <vector>

int main()
{
    using namespace MapPolicy;
    unsigned bad = 0;
    auto check = [&](bool yes, const char* name) {
        if (!yes)
        {
            ++bad;
            std::printf("FAILED %s\n", name);
        }
    };
    for (bool sample : {false, true})
    {
        CommandQueue::Queue settings;
        MapQueue::Queue map;
        LobbyDispatch transport;
        State received;
        received.kind = 3;
        received.height = sample ? 696 : 5000;
        uint32_t turnTime = 25;
        std::vector<std::string> wire;
        auto send = [&](uint64_t now, const std::string& command) {
            transport.chat.sent(now);
            wire.push_back(command);
            return true;
        };
        auto advance = [&](uint64_t now) {
            return map.tick(
                now, received, [&](const auto& command) { return send(now, command); },
                !transport.mapReady(now, settings, false));
        };
        auto read = [&](const auto&) { return turnTime; };
        auto notify = [](auto, const auto&) {};
        auto dispatch = [&](uint64_t now) {
            settings.tick(
                now, read, [&](const auto& r) { return send(now, r.command); }, notify,
                !transport.settingsReady(now, map, false));
        };
        if (sample)
        {
            map.enqueue(Kind::Style, 0, received, 0, 0x483ade79u);
            advance(0);
            map.chat("SYS::ALL:" + request(Kind::Style, 0, received)->ack);
            advance(500);
            map.chat(
                "SYS::ALL:The land seed will be set to 0x483ADE79 for the next random map generated.");
            advance(1000);
        }
        else
        {
            map.enqueue(Kind::Random, 0, received, 1000);
            advance(1000);
        }
        const auto mapCommands = wire.size();
        auto choose = [&](int value) {
            settings.enqueue({"turn time", *Settings::command(Settings::Kind::TurnTime, value),
                0x1000, static_cast<unsigned char>(value)});
        };
        choose(30);
        check(!transport.rosterReady(1500, settings, map), "map reply precedes roster actions");
        dispatch(1200);
        check(wire.size() == mapCommands && settings.requested(0x1000, 1) == 30,
            "setting waits for the map command reply");
        map.chat("SYS::ALL:Sending race.png [7400x5000, 64 colours]");
        if (sample)
            check(map.received(received) == MapQueue::Event::None && map.busy(),
                "WMDB PNG cannot confirm a requested generated sample");
        dispatch(1499);
        check(wire.size() == mapCommands, "announcement does not bypass shared chat pacing");
        check(transport.rosterReady(1500, settings, map) &&
                  !transport.settingsReady(1500, map, true) &&
                  !transport.mapReady(1500, settings, true),
            "roster actions have priority while a map awaits acceptance");
        dispatch(1500);
        check(wire.size() == mapCommands + 1 && wire.back() == "!turntime 30" && settings.active(),
            "setting sends despite an unaccepted or mismatched PNG");
        for (int value : {45, 60, 90, 120, -1})
            choose(value);
        settings.received(CommandQueue::Domain::Scheme, read, notify);
        check(settings.active() && settings.requested(0x1000, 1) == 255,
            "rapid clicks retain infinity without acknowledging the earlier setting");
        turnTime = 30;
        settings.received(CommandQueue::Domain::Scheme, read, notify);
        dispatch(2000);
        check(wire.back() == "!turntime inf" && settings.active(),
            "latest infinity sends after the earlier server acknowledgement");
        turnTime = 255;
        settings.received(CommandQueue::Domain::Scheme, read, notify);
        check(!settings.busy() && map.busy(),
            "server-confirmed infinity is independent of map confirmation");
        if (sample)
        {
            check(advance(16000) == MapQueue::Event::Timeout && turnTime == 255,
                "sample mismatch timeout does not roll back confirmed turn time");
            advance(16500);
            check(wire.back() == "!seed land default", "failed sample releases its seed override");
        }
        else
        {
            map.transferProgress(3000, ~0u, true);
            map.transferProgress(20000, ~0u, true);
            check(advance(20000) == MapQueue::Event::None && map.busy(),
                "local map acceptance can outlast the command deadline");
            check(map.received(received) == MapQueue::Event::Confirmed && turnTime == 255,
                "accepting the map does not restore the previous turn time");
        }
    }
    for (bool reject : {false, true})
    {
        CommandQueue::Queue scheme;
        MapQueue::Queue map;
        State received;
        received.kind = 2;
        received.water = 10;
        uint32_t first = 0, second = 0;
        LobbyDispatch transport;
        std::vector<std::string> wire;
        const CommandQueue::Request a{"turn time", "!turntime 15", 0x1000, 15},
            b{"round time", "!roundtime 20", 0x1001, 20};
        scheme.replace({a, b});
        auto read = [&](const auto& r) { return r.address == a.address ? first : second; };
        auto notify = [](auto, const auto&) {};
        auto tick = [&](uint64_t now) {
            auto send = [&](const std::string& c) {
                wire.push_back(c);
                transport.chat.sent(now);
                return true;
            };
            scheme.tick(
                now, read, [&](const auto& r) { return send(r.command); }, notify,
                !transport.settingsReady(now, map, false));
            map.tick(now, received, send, !transport.mapReady(now, scheme, false));
        };
        tick(0);
        check(wire.size() == 1 && wire.front() == a.command, "import starts with one setting");
        map.enqueue(Kind::Water, 20, received, 10);
        tick(500);
        check(wire.size() == 1 && scheme.remaining() == 2,
            "map intent waits for the sent scheme field without dropping the import");
        first = 15;
        scheme.received(CommandQueue::Domain::Scheme, read, notify);
        tick(501);
        check(wire.size() == 2 && wire.back() == "!water 20" && !scheme.active(),
            "map takes priority at a confirmed scheme boundary");
        tick(800);
        check(wire.size() == 2, "shared transport pacing survives queue switching");
        if (reject)
        {
            check(map.chat("SYS::ALL:Error: invalid water") == MapQueue::Event::Rejected,
                "map rejection belongs to the map queue");
            tick(1001);
            check(wire.size() == 3 && wire.back() == b.command,
                "rejected map resumes the remaining import");
        }
        else
        {
            map.chat("SYS::ALL:" + request(Kind::Water, 20, received)->ack);
            tick(1001);
            check(wire.size() == 3 && wire.back() == "!reload",
                "map reload follows its setting acknowledgement");
            tick(1501);
            check(
                wire.size() == 3 && !scheme.active(), "map command owns transport until its reply");
            map.chat("SYS::ALL:Reloaded current map [island]");
            tick(1501);
            check(wire.size() == 4 && wire.back() == b.command && scheme.active() && map.busy(),
                "independent scheme field resumes while the announced map is still loading");
            second = 20;
            scheme.received(CommandQueue::Domain::Scheme, read, notify);
            received.water = 20;
            check(map.received(received) == MapQueue::Event::Confirmed,
                "received map confirms the priority batch");
        }
        second = 20;
        scheme.received(CommandQueue::Domain::Scheme, read, notify);
        tick(2100);
        check(!scheme.busy() && !scheme.failed() && !map.busy(),
            "both queues finish without cancelling the import");
    }
    // A worm-count/colour edit interrupts the WAITING order, not the import.
    // No extra packet is sent until the in-flight scheme field is acknowledged.
    for (int outcome = 0; outcome < 5; ++outcome)
    {
        CommandQueue::Queue queue;
        std::vector<CommandQueue::Request> sent;
        uint32_t first = 0, second = 0, team = 4;
        const CommandQueue::Request a{
            "turn time", "!turntime 15", 0x1000, 15, 1, CommandQueue::Domain::Scheme, 71},
            b{"round time", "!roundtime 20", 0x1001, 20, 1, CommandQueue::Domain::Scheme, 71};
        CommandQueue::Request t{"worms", "!worms 1 3", 0x2000, 3, 1, CommandQueue::Domain::Team};
        auto read = [&](const auto& r) {
            return r.address == a.address ? first : r.address == b.address ? second : team;
        };
        auto notify = [](auto, const auto&) {};
        auto dispatch = [&](uint64_t now, bool failure = false) {
            queue.tick(
                now, read,
                [&](const auto& r) {
                    sent.push_back(r);
                    return !failure;
                },
                notify);
        };
        queue.replace({a, b});
        dispatch(0);
        queue.enqueue(t);
        t.wanted = 2;
        t.command = "!worms 1 2";
        queue.enqueue(t);
        dispatch(500);
        check(sent.size() == 1 && queue.remaining() == 3,
            "rapid team edits coalesce without cancelling or bypassing the outstanding import field");
        first = 15;
        queue.received(CommandQueue::Domain::Scheme, read, notify);
        dispatch(501, outcome == 3);
        check(sent.size() == 2 && sent.back().domain == CommandQueue::Domain::Team &&
                  sent.back().wanted == 2,
            "latest worm-count intent takes the next paced slot ahead of unsent scheme fields");
        if (outcome == 0)
        {
            team = 2;
            queue.received(CommandQueue::Domain::Team, read, notify);
        }
        if (outcome == 1)
            queue.reject(notify);
        if (outcome == 2)
            dispatch(8501);
        if (outcome == 4)
            queue.invalidate(CommandQueue::Domain::Team);
        dispatch(outcome == 2 ? 8502 : 1001);
        check(sent.size() == 3 && sent.back().address == b.address &&
                  sent.back().generation == 71 && !queue.failed(),
            "team success, rejection, timeout, send failure or roster replacement preserves the remaining import generation");
        second = 20;
        queue.received(CommandQueue::Domain::Scheme, read, notify);
        dispatch(9500);
        check(!queue.busy(), "independent action finishes without preventing import completion");
    }
    return bad ? 1 : 0;
}
