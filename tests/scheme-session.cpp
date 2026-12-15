// Run the real import selection and event handlers with a simulated lobby.
#include "../src/Schemes.cpp"
#include "SchemeFixtures.h"
#include <cstdio>
#include <cstdlib>

namespace Fixture
{
    SchemeImport::Bytes live{};
    SchemeImport::RoundBaseline baseline;
    CommandQueue::Queue queue;
    bool mapBusy = false;
}

BYTE* Hooks::address(DWORD)
{
    std::abort(); // No native UI calls are expected without a picker.
}

bool Lobby::menuAllowed(void*)
{
    return true;
}

bool Lobby::schemeSettled()
{
    return !Fixture::queue.busy() && !Schemes::importing();
}

void Lobby::refreshDisplay() {}

void Lobby::menuNotice(const char*) {}

const BYTE* Lobby::confirmedScheme()
{
    return Fixture::baseline.confirmed(Fixture::live.data());
}

bool Lobby::replaceCommands(const std::vector<CommandQueue::Request>& commands)
{
    return !Fixture::mapBusy && Fixture::queue.replace(commands);
}

int main()
{
    using namespace Fixture;
    using namespace SchemeImport;
    unsigned failures = 0;
    auto check = [&](bool ok, const char* message) {
        if (!ok)
        {
            ++failures;
            std::printf("FAIL %s\n", message);
        }
    };
    auto readField = [](const CommandQueue::Request& r) {
        return normalize(r.address, read(Lobby::confirmedScheme(), r.address - base, r.width));
    };
    std::vector<unsigned> sent;
    auto tick = [&](uint64_t now) {
        queue.tick(
            now, readField,
            [&](const auto& r) {
                sent.push_back(r.address - base);
                return true;
            },
            Schemes::event);
    };
    auto lobby = parse(SchemeFixtures::corpus().back().file).bytes;
    lobby[163] = 2;
    live = lobby;
    baseline.entering(live);
    live[162] = live[163] = 1;
    auto a = lobby;
    a[162] = 1;
    check(startImport(a, "A.wsc", false), "begin import immediately after returning");
    tick(0);
    check(sent == std::vector<unsigned>{162},
        "match-only values cannot skip the first changed field");
    live = a;
    baseline.reset();
    queue.received(CommandQueue::Domain::Scheme, readField, Schemes::event);
    tick(500);
    check(Lobby::schemeSettled() && sent.size() == 1, "server reply supersedes the round snapshot");

    live = lobby;
    a[166] = 1;
    check(startImport(a, "A.wsc", false), "start multi-field import");
    tick(1000);
    mapBusy = true;
    check(!startImport(lobby, "B.wsc", false), "busy map rejects replacement");
    check(queue.active() && Schemes::owns(*queue.active()) && selectedFile == "A.wsc",
        "rejected replacement preserves ownership of the outstanding field");
    if (queue.active() && Schemes::owns(*queue.active()))
        queue.skipUnsupported(Schemes::event);
    mapBusy = false;
    tick(1500);
    check(sent == std::vector<unsigned>{162, 162, 166} && refused.size() == 1,
        "unsupported field leaves the remaining import intact");
    check(startImport(lobby, "B.wsc", false) && queue.active() && !Schemes::owns(*queue.active()),
        "accepted replacement drains the old field under its original generation");
    return failures ? 1 : 0;
}
