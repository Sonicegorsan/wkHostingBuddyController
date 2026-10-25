#include "MapQueue.h"
#include <cstdio>
#include <vector>

int main()
{
    using namespace MapPolicy;
    using MapQueue::Event;
    using MapQueue::Phase;
    unsigned failures = 0;
    auto check = [&](bool yes, const char* name) {
        if (!yes)
        {
            std::printf("FAILED %s\n", name);
            ++failures;
        }
    };
    State s;
    s.kind = 2;
    s.water = 10;
    s.objects = 25;
    s.bridges = 50;
    MapQueue::Queue q;
    std::vector<std::string> sent;
    auto send = [&](const std::string& c) {
        sent.push_back(c);
        return true;
    };
    auto ack = [&](Kind k, int n) { return q.chat("SYS::ALL:" + request(k, n, s)->ack); };
    {
        MapQueue::Queue download;
        download.enqueue(Kind::Random, 0, s, 0);
        check(download.blocksCommands(), "pending map takes priority before dispatch");
        download.tick(0, s, send);
        for (const auto* text : {"GLB:Guest:ALL:Sending race.png [7400x5000]",
                 "SYS::ALL:Sending race.png", "SYS::ALL:Sending [7400x5000]"})
            download.chat(text);
        check(download.awaitingReply() && download.blocksCommands(),
            "player or incomplete announcements do not release transport");
        download.chat("SYS::ALL:Sending race [custom].png [7400x5000, 64 colours]");
        check(!download.awaitingReply() && !download.blocksCommands() && download.busy(),
            "named PNG announcement frees commands without confirming the map");
        download.transferProgress(14000, 1000, false);
        check(download.tick(15000, s, send) == Event::None,
            "received bytes extend the download deadline");
        download.transferProgress(20000, 1000, false);
        check(download.tick(29000, s, send) == Event::Timeout && !download.busy(),
            "unchanged byte count cannot keep a stalled download alive");

        download.enqueue(Kind::Random, 0, s, 30000);
        download.tick(30000, s, send);
        download.transferProgress(31000, ~0u, true);
        download.transferProgress(90000, ~0u, true);
        check(download.tick(90000, s, send) == Event::None && download.busy() &&
                  !download.blocksCommands() && !download.enqueue(Kind::Random, 0, s, 90000),
            "local acceptance can wait indefinitely without queuing a replacement map");
        check(download.received(s) == Event::Confirmed && !download.busy(),
            "only the native map load completes the pending acceptance");

        download.enqueue(Kind::Random, 0, s, 91000);
        download.tick(91000, s, send);
        check(download.awaitingReply(), "a new request does not inherit old transfer progress");
        download.transferProgress(92000, ~0u, true);
        download.cancel();
        download.transferProgress(120000, ~0u, true);
        check(download.tick(120000, s, send) == Event::None && download.draining(),
            "cancelled map still permits native acceptance without a false timeout");
        check(download.received(s) == Event::Cancelled && !download.busy(),
            "acceptance drains a cancelled request without confirming it");
        sent.clear();
    }
    {
        MapQueue::Queue priority;
        std::vector<std::string> wire;
        auto transmit = [&](const std::string& c) {
            wire.push_back(c);
            return true;
        };
        priority.enqueue(Kind::Water, 20, s, 0);
        priority.tick(0, s, transmit);
        priority.enqueue(Kind::Objects, 80, s, 10);
        check(priority.awaitingReply(), "sent setting owns reply until its acknowledgement");
        priority.chat("SYS::ALL:" + request(Kind::Water, 20, s)->ack);
        check(!priority.awaitingReply() && priority.busy(),
            "priority may interrupt a batch at an acknowledged setting boundary");
        priority.tick(500, s, transmit, true);
        check(wire.size() == 1 && priority.requested(s).objects == 80,
            "priority pauses dispatch without dropping remaining map intentions");
        priority.tick(1000, s, transmit);
        check(wire.back() == "!objects 80", "map batch resumes after priority completes");
        priority.chat("SYS::ALL:" + request(Kind::Objects, 80, s)->ack);
        priority.tick(1500, s, transmit);
        check(priority.awaitingReply(), "reload first waits for bot reply");
        priority.chat("GLB:Guest:ALL:Reloaded current map [island]");
        check(priority.awaitingReply(), "player announcement cannot release map transport");
        priority.chat("SYS::ALL:Reloaded current map [island]");
        check(!priority.awaitingReply() && priority.busy() && priority.phase() == Phase::Map,
            "trusted announcement releases transport while received map is still outstanding");
        check(
            priority.chat("SYS::ALL:Error: team removal denied") == Event::None && priority.busy(),
            "another domain's rejection does not discard an announced download");
        auto map = s;
        map.water = 20;
        map.objects = 80;
        check(priority.received(map) == Event::Confirmed && !priority.busy(),
            "priority work does not replace authoritative map confirmation");
        priority.enqueue(Kind::Random, 0, map, 2000);
        priority.tick(2000, map, transmit);
        priority.chat("SYS::ALL:Sending random map [two islands]");
        check(!priority.awaitingReply() && priority.busy(),
            "generation announcement also releases transport");
        check(priority.tick(17000, map, transmit, true) == Event::Timeout && !priority.busy(),
            "download deadline remains active while priority dispatch pauses map sends");
    }
    check(q.enqueue(Kind::Water, 20, s, 100) && q.tick(100, s, send) == Event::Sent,
        "first input sent");
    check(q.enqueue(Kind::Water, 30, s, 120) && q.enqueue(Kind::Water, 40, s, 130) &&
              q.enqueue(Kind::Objects, 75, s, 140),
        "busy input retained");
    check(q.requested(s).water == 40 && q.requested(s).objects == 75 && s.water == 10,
        "prediction separate from received state");
    check(q.chat("GLB:Guest:ALL:" + request(Kind::Water, 20, s)->ack) == Event::None &&
              q.phase() == Phase::Setting,
        "spoofed ACK ignored");
    check(q.received(s) == Event::None && q.phase() == Phase::Setting,
        "map before setting ACK cannot confirm");
    check(q.chat("SYS::ALL:Map style will be island for the next map loaded.") == Event::None &&
              q.phase() == Phase::Setting,
        "unrelated server reply cannot acknowledge a pending setting");
    ack(Kind::Water, 20);
    q.tick(599, s, send);
    check(sent.size() == 1, "pacing before second send");
    q.tick(600, s, send);
    check(sent.back() == "!water 40", "unsent intermediate coalesced");
    ack(Kind::Water, 40);
    q.tick(1100, s, send);
    check(sent.back() == "!objects 75", "another parameter before reload");
    ack(Kind::Objects, 75);
    auto premature = s;
    premature.water = 40;
    premature.objects = 75;
    check(q.received(premature) == Event::None && q.busy(),
        "matching map before reload dispatch cannot confirm the batch");
    q.tick(1600, s, send);
    check(sent.back() == "!reload" && sent.size() == 4, "one reload for accumulated parameters");
    auto partial = s;
    partial.water = 40;
    check(q.received(partial) == Event::None && q.busy(), "partial map cannot confirm batch");
    auto received = partial;
    received.objects = 75;
    check(
        q.received(received) == Event::Confirmed && !q.busy(), "whole batch confirmed only by map");
    check(q.requested(received).water == 40, "converged presentation");

    q.reset();
    sent.clear();
    q.enqueue(Kind::Water, 20, s, 0);
    q.tick(0, s, send);
    ack(Kind::Water, 20);
    q.enqueue(Kind::Water, 10, s, 100);
    q.tick(500, s, send);
    check(sent.back() == "!water 10",
        "return to original value compensates acknowledged pending setting");
    ack(Kind::Water, 10);
    q.tick(1000, s, send);
    check(sent.back() == "!reload", "compensation materialized");
    q.received(s);

    q.reset();
    sent.clear();
    q.enqueue(Kind::Style, 1, s, 0, 0x80000001u);
    q.tick(0, s, send);
    ack(Kind::Style, 1);
    check(q.phase() == Phase::SeedQueued, "sample style waits for seed stage");
    q.tick(500, s, send);
    check(sent.back() == "!seed land 2147483649", "exact unsigned preview seed");
    q.chat("SYS::ALL:The land seed will be set to 0x2 for the next random map generated.");
    check(q.phase() == Phase::Seed, "wrong seed ACK ignored");
    q.chat("SYS::ALL:The land seed will be set to 0x80000001 for the next random map generated.");
    q.enqueue(Kind::Water, 80, s, 550);
    q.tick(1000, s, send);
    ack(Kind::Water, 80);
    q.tick(1500, s, send);
    auto chosen = s;
    chosen.subtype = 1;
    chosen.water = 80;
    check(q.received(chosen) == Event::None, "matching style with wrong seed rejected");
    chosen.landSeed = 0x80000001u;
    check(q.received(chosen) == Event::Confirmed && q.busy(),
        "sample received, cleanup still owns transport");
    q.tick(2000, chosen, send);
    check(sent.back() == "!seed land default", "temporary seed cleanup");
    q.chat(
        "SYS::ALL:The land seed will be left at the default value for the next random map generated.");
    check(!q.busy(), "seed cleanup ACK finishes");

    q.reset();
    sent.clear();
    q.enqueue(Kind::Water, 20, s, 0);
    q.tick(0, s, send);
    q.enqueue(Kind::Bridges, 100, s, 20);
    check(q.chat("SYS::ALL:Error: invalid value") == Event::Rejected && !q.busy() &&
              q.requested(s).water == s.water,
        "refusal drops tail and predictions");
    q.tick(20000, s, send);
    check(sent.size() == 1, "no retry after refusal");
    q.enqueue(Kind::Water, 30, s, 20001);
    q.tick(20001, s, send);
    check(q.tick(35000, s, send) == Event::None && q.tick(35001, s, send) == Event::Timeout &&
              !q.busy(),
        "per-command timeout clears predictions");

    q.reset();
    sent.clear();
    q.enqueue(Kind::Water, 20, s, 0);
    q.tick(0, s, send);
    q.enqueue(Kind::Objects, 50, s, 20);
    q.cancel();
    check(q.busy() && q.draining() && q.requested(s).water == s.water &&
              !q.enqueue(Kind::Water, 30, s, 100),
        "cancel hides forecast and drains outstanding reply");
    check(ack(Kind::Water, 20) == Event::Cancelled && !q.busy(),
        "cancelled ACK never schedules reload");
    q.tick(1000, s, send);
    check(sent.size() == 1, "cancel sends no tail");
    q.enqueue(Kind::Water, 30, s, 1001);
    check(q.tick(1001, s, [](const auto&) { return false; }) == Event::SendFailed && !q.busy(),
        "sender failure clears queue");

    q.reset();
    sent.clear();
    q.enqueue(Kind::Style, 2, s, 0, 0x999u);
    q.tick(0, s, send);
    ack(Kind::Style, 2);
    q.tick(500, s, send);
    q.cancel();
    check(
        q.chat("SYS::ALL:The land seed will be set to 0x999 for the next random map generated.") ==
            Event::Cancelled,
        "cancel drains sent seed ACK");
    q.tick(1000, s, send);
    check(sent.back() == "!seed land default" && sent.size() == 3,
        "cancel only releases acknowledged seed, no reload");
    q.chat(
        "SYS::ALL:The land seed will be left at the default value for the next random map generated.");
    check(!q.busy(), "cancelled seed does not freeze future maps");

    q.reset();
    sent.clear();
    q.enqueue(Kind::Style, 2, s, 0, 0x999u);
    q.tick(0, s, send);
    ack(Kind::Style, 2);
    q.tick(500, s, send);
    q.chat("SYS::ALL:The land seed will be set to 0x999 for the next random map generated.");
    q.tick(1000, s, send);
    check(q.tick(16000, s, send) == Event::Timeout && q.requested(s).subtype == s.subtype,
        "map timeout rolls back style prediction");
    q.tick(16001, s, send);
    check(sent.back() == "!seed land default",
        "map timeout releases confirmed seed without retrying reload");
    check(q.tick(31001, s, send) == Event::Timeout && !q.busy(),
        "cleanup timeout stops, no retry loop");

    q.reset();
    sent.clear();
    check(q.enqueue(Kind::Random, 0, s, 0), "first random click accepted");
    check(!q.enqueue(Kind::Random, 0, s, 0), "repeat before dispatch cannot queue another map");
    q.tick(0, s, send);
    check(!q.enqueue(Kind::Random, 0, s, 10) && !q.enqueue(Kind::Random, 0, s, 20),
        "clicks while awaiting a map cannot queue its replacement");
    q.chat("SYS::ALL:Sending random map [two islands]");
    check(!q.awaitingReply() && !q.enqueue(Kind::Random, 0, s, 30),
        "bot announcement does not unlock cycling before the actual map arrives");
    check(q.randomMapPending(), "random completion feedback waits for active map data");
    q.received(s);
    q.tick(500, s, send);
    check(!q.randomMapPending(), "completion feedback cannot replay after convergence");
    check(sent.size() == 1 && sent[0] == "!map" && !q.busy(),
        "received map stays visible without an automatic queued replacement");
    check(q.enqueue(Kind::Random, 0, s, 600) && q.tick(600, s, send) == Event::Sent,
        "a fresh click after map receipt can request another map");
    q.received(s);
    q.reset();
    sent.clear();
    q.enqueue(Kind::Water, 20, s, 0);
    q.tick(0, s, send);
    ack(Kind::Water, 20);
    check(!q.enqueue(Kind::Random, 0, s, 100),
        "random generation waits for the current settings batch to finish");
    q.tick(500, s, send);
    check(q.phase() == Phase::Map && !q.randomMapPending(),
        "settings reload cannot add random completion feedback");
    auto wetter = s;
    wetter.water = 20;
    q.received(wetter);
    q.enqueue(Kind::Random, 0, wetter, 600);
    q.tick(1000, wetter, send);
    check(q.randomMapPending(), "feedback belongs to the active random request");
    q.cancel();
    check(!q.randomMapPending(), "cancelled map drains without completion feedback");

    q.reset();
    sent.clear();
    q.enqueue(Kind::ReseedObject, 0, s, 0);
    q.tick(0, s, send);
    q.chat("SYS::ALL:The object seed will be set to 0x123 for the next random map generated.");
    q.enqueue(Kind::Water, 90, s, 100);
    q.tick(500, s, send);
    check(sent.back() == "!reload", "redistribution is isolated before later parameters");
    check(q.received(s) == Event::None, "redistribution requires acknowledged placement seed");
    auto placed = s;
    placed.objectSeed = 0x123;
    check(q.received(placed) == Event::Confirmed, "exact redistributed map accepted");
    q.tick(1000, placed, send);
    check(sent.back() == "!seed object default", "object seed cleanup before queued input");
    q.chat(
        "SYS::ALL:The object seed will be left at the default value for the next random map generated.");
    q.tick(1500, placed, send);
    check(sent.back() == "!water 90", "later intention survives redistribution barrier");

    q.reset();
    sent.clear();
    q.enqueue(Kind::ReseedObject, 0, s, 0, {}, 0x81234567u);
    check(q.requested(s).objectSeed == 0x81234567u,
        "redistribution forecast knows its seed before any HB reply");
    q.tick(0, s, send);
    check(sent.back() == "!seed object 2166572391",
        "unsigned explicit redistribution seed sent exactly");
    q.chat("SYS::ALL:The object seed will be set to 0x123 for the next random map generated.");
    check(
        q.phase() == Phase::Setting, "another seed announcement cannot confirm our explicit seed");
    q.chat("SYS::ALL:The object seed will be set to 0x81234567 for the next random map generated.");
    q.tick(500, s, send);
    check(sent.back() == "!reload" && q.received(s) == Event::None,
        "forecast never substitutes for authoritative map confirmation");
    auto seeded = s;
    seeded.objectSeed = 0x81234567u;
    check(
        q.received(seeded) == Event::Confirmed, "exact locally predicted redistribution confirmed");
    q.tick(1000, seeded, send);
    check(sent.back() == "!seed object default",
        "explicit redistribution releases its temporary seed");
    q.reset();
    q.enqueue(Kind::ReseedObject, 0, s, 0, {}, 0u);
    check(q.requested(s).objectSeed == 0, "seed zero is known, not missing");
    q.cancel();
    check(q.requested(s).objectSeed == s.objectSeed,
        "cancelled seed forecast restores the received map");

    q.reset();
    sent.clear();
    q.enqueue(Kind::Random, 0, s, 0);
    q.tick(0, s, send);
    q.enqueue(Kind::Objects, 100, s, 30);
    State png = s;
    png.kind = 3;
    png.palette = 97;
    q.received(png);
    check(q.tick(500, png, send) == Event::Incompatible && sent.size() == 1 && !q.busy(),
        "changed map type revokes invalid queued operations");

    q.reset();
    sent.clear();
    q.enqueue(Kind::Water, 20, s, 0);
    q.tick(0, s, send);
    ack(Kind::Water, 20);
    q.tick(500, s, send);
    q.enqueue(Kind::Water, 70, s, 550);
    auto old = s;
    old.water = 20;
    q.received(old);
    check(q.requested(old).water == 70, "new input survives older map arrival");
    q.tick(1000, old, send);
    check(sent.back() == "!water 70", "new input sent after received old map");

    q.reset();
    sent.clear();
    q.enqueue(Kind::Water, s.water, s, 0);
    q.tick(0, s, send);
    check(sent.empty() && !q.busy(), "already received value skipped");
    q.reset();
    sent.clear();
    png.kind = 3;
    png.holes = 18;
    png.palette = 65;
    q.enqueue(Kind::Holes, 0, png, 0);
    q.tick(0, png, send);
    check(sent.back() == "!holes 0" && q.intention(Kind::Holes) &&
              q.intention(Kind::Holes)->desired == 0 && q.requested(png).holes == 0,
        "zero placements remain an explicit pending intention");
    q.chat("SYS::ALL:" + request(Kind::Holes, 0, png)->ack);
    q.tick(500, png, send);
    check(q.requested(png).holes == 0, "setting ACK retains zero until map confirmation");
    q.enqueue(Kind::Holes, 255, png, 600);
    auto zeroPlacements = png;
    zeroPlacements.holes = 0;
    check(
        q.received(zeroPlacements) == Event::Confirmed && q.requested(zeroPlacements).holes == 255,
        "older zero map cannot erase a newer wrap-to-maximum intention");
    q.cancel();
    check(!q.intention(Kind::Holes) && q.requested(zeroPlacements).holes == 0,
        "cancellation restores the confirmed zero placement count");
    q.reset();
    sent.clear();
    q.enqueue(Kind::Style, 1, png, 0, 0x1234u);
    check(q.intention(Kind::Style) && q.intention(Kind::Style)->landSeed == 0x1234u &&
              q.intention(Kind::Style)->desired == 1 && q.requested(png).kind == 3 &&
              png.kind == 3 && png.holes == 18,
        "PNG sample preview is available before sending without changing the received map kind");
    q.tick(0, png, send);
    q.chat("SYS::ALL:" + request(Kind::Style, 1, png)->ack);
    check(q.intention(Kind::Style) && q.intention(Kind::Style)->landSeed == 0x1234u,
        "style ACK retains the exact local sample preview until the map arrives");
    q.tick(500, png, send);
    q.chat("SYS::ALL:The land seed will be set to 0x1234 for the next random map generated.");
    q.tick(1000, png, send);
    check(sent.back() == "!map", "applying a sample to PNG generates rather than reloading PNG");
    auto disguised = png;
    disguised.landSeed = 0x1234u;
    disguised.cavern = 0;
    disguised.subtype = 1;
    check(q.received(disguised) == Event::None && q.intention(Kind::Style),
        "PNG with matching seed/style still cannot confirm generated sample");
    disguised.kind = 2;
    check(q.received(disguised) == Event::Confirmed && !q.intention(Kind::Style),
        "generated sample confirms kind plus exact seed/style");
    q.tick(1500, disguised, send);
    check(sent.back() == "!seed land default", "PNG transition releases selected sample seed");

    {
        MapQueue::Queue preview;
        preview.enqueue(Kind::Style, 6, png, 0, 0u);
        check(preview.intention(Kind::Style) && preview.intention(Kind::Style)->landSeed == 0u,
            "zero is an exact preview seed, not an unknown seed");
        preview.cancel();
        check(!preview.intention(Kind::Style) && preview.requested(png).kind == 3,
            "cancel before dispatch removes the sample preview and retains the received PNG");
        preview.enqueue(Kind::Style, 6, png, 0, 0x1234u);
        preview.tick(0, png, send);
        check(preview.chat("SYS::ALL:Error: invalid value") == Event::Rejected &&
                  !preview.intention(Kind::Style) && preview.requested(png).kind == 3,
            "HB refusal removes the sample preview without converting the received PNG");
    }

    {
        MapQueue::Queue transition;
        std::vector<std::string> wire;
        auto transmit = [&](const std::string& command) {
            wire.push_back(command);
            return true;
        };
        auto source = png;
        source.height = 1200;
        transition.enqueue(Kind::Style, 1, source, 0, 0x1234u);
        const auto view = transition.inputState(source);
        check(view.kind == 2 && view.height == 696 && source.kind == 3 &&
                  available(Kind::Objects, view) && !available(Kind::Holes, view),
            "controls follow the selected sample without replacing the received PNG");
        check(transition.enqueue(Kind::Objects, 80, source, 10) &&
                  transition.enqueue(Kind::Texture, 2, source, 20) &&
                  transition.enqueue(Kind::Water, waterDrops, source, 30) &&
                  !transition.enqueue(Kind::Holes, 20, source, 40),
            "generated edits queue during transition; obsolete PNG-only edits do not");
        check(
            transition.inputState(source).objects == 80 && transition.inputState(source).water == 2,
            "queued values and water drops use generated map dimensions immediately");
        transition.tick(0, source, transmit);
        transition.chat("SYS::ALL:" + request(Kind::Style, 1, source)->ack);
        transition.tick(500, source, transmit);
        transition.chat(
            "SYS::ALL:The land seed will be set to 0x1234 for the next random map generated.");
        transition.tick(1000, source, transmit);
        check(wire.size() == 3 && wire.back() == "!map",
            "type transition materializes before queued generated-only edits");
        check(transition.tick(1500, source, transmit) == Event::None && wire.size() == 3,
            "follow-up edits cannot dispatch while PNG remains authoritative");
        auto generated = source;
        generated.kind = 2;
        generated.height = 696;
        generated.cavern = 0;
        generated.subtype = 1;
        generated.landSeed = 0x1234u;
        check(transition.received(generated) == Event::Confirmed &&
                  transition.inputState(generated).objects == 80,
            "map receipt preserves edits entered during the optimistic transition");
        transition.tick(1500, generated, transmit);
        transition.chat(
            "SYS::ALL:The land seed will be left at the default value for the next random map generated.");
        transition.tick(2000, generated, transmit);
        check(
            wire.back() == "!objects 80", "follow-up edit dispatches after transition and cleanup");
        transition.cancel();
        check(transition.inputState(source).kind == 3 && !transition.intention(Kind::Texture),
            "cancellation removes the predicted controls and queued tail");
        transition.reset();
        transition.enqueue(Kind::Style, 1, source, 0, 0x1234u);
        transition.enqueue(Kind::Objects, 80, source, 10);
        transition.tick(0, source, transmit);
        transition.chat("SYS::ALL:Error: invalid value");
        check(transition.inputState(source).kind == 3 && !transition.busy(),
            "rejected transition discards generated-only edits and restores PNG controls");
    }

    q.reset();
    sent.clear();
    q.enqueue(Kind::Holes, 20, png, 0);
    q.tick(0, png, send);
    q.chat("SYS::ALL:" + request(Kind::Holes, 20, png)->ack);
    q.enqueue(Kind::Style, 1, png, 100, 0x1234u);
    q.tick(500, png, send);
    check(sent.back() == "!reload", "PNG-only mutation confirms before changing map kind");
    png.holes = 20;
    check(q.received(png) == Event::Confirmed, "PNG count batch confirms separately");
    q.tick(1000, png, send);
    check(sent.back() == "!style two islands", "sample follows confirmed PNG-only batch");
    q.reset();
    sent.clear();
    s.border = 0;
    s.water = 20;
    check(q.enqueue(Kind::Water, waterDrops, s, 0), "enqueue supported water drops");
    q.tick(0, s, send);
    check(sent.back() == "!water drop" && q.requested(s).water == 2,
        "drop forecast is native percentage, never request marker");
    q.chat("GLB:Guest:ALL:" + request(Kind::Water, waterDrops, s)->ack);
    check(q.phase() == Phase::Setting, "guest cannot acknowledge drops");
    q.chat("SYS::ALL:" + request(Kind::Water, waterDrops, s)->ack);
    q.tick(500, s, send);
    check(sent.back() == "!reload", "drop acknowledgement schedules one reload");
    auto dropMap = s;
    dropMap.water = 2;
    dropMap.border = 1;
    check(q.received(dropMap) == Event::Confirmed && !q.busy(),
        "native drop level confirms independently of border mode");
    q.reset();
    sent.clear();
    q.enqueue(Kind::Water, waterDrops, s, 0);
    q.tick(0, s, send);
    q.cancel();
    q.chat("SYS::ALL:" + request(Kind::Water, waterDrops, s)->ack);
    q.tick(500, s, send);
    check(sent.size() == 1 && !q.busy(), "cancelled drops do not reload");
    if (failures)
        return 1;
    std::puts("map queue batching, prediction, barriers, cancellation and failures passed");
    return 0;
}
