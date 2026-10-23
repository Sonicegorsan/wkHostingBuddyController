#include "CommandQueue.h"
#include "MapQueue.h"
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
    for (bool reject : {false, true})
    {
        CommandQueue::Queue scheme;
        MapQueue::Queue map;
        State received;
        received.kind = 2;
        received.water = 10;
        uint32_t first = 0, second = 0;
        uint64_t wireAt = 0;
        bool wireUsed = false;
        std::vector<std::string> wire;
        const CommandQueue::Request a{"turn time", "!turntime 15", 0x1000, 15},
            b{"round time", "!roundtime 20", 0x1001, 20};
        scheme.replace({a, b});
        auto read = [&](const auto& r) { return r.address == a.address ? first : second; };
        auto notify = [](auto, const auto&) {};
        auto tick = [&](uint64_t now) {
            auto ready = [&]() { return !wireUsed || now - wireAt >= 500; };
            auto send = [&](const std::string& c) {
                wire.push_back(c);
                wireAt = now;
                wireUsed = true;
                return true;
            };
            scheme.tick(
                now, read, [&](const auto& r) { return send(r.command); }, notify,
                map.busy() || !ready());
            map.tick(now, received, send, scheme.active().has_value() || !ready());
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
            map.chat("SYS::ALL:Reloaded current map [island]");
            tick(1501);
            check(wire.size() == 3 && !scheme.active(),
                "import waits for the received map after the bot announcement");
            received.water = 20;
            check(map.received(received) == MapQueue::Event::Confirmed,
                "received map confirms the priority batch");
            tick(1502);
            check(wire.size() == 4 && wire.back() == b.command,
                "import resumes in order after map confirmation");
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
