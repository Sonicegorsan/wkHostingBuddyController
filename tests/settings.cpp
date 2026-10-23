#include "Settings.h"
#include <cstdio>

int main()
{
    using Settings::Kind;
    const std::array<int, 9> energy{15, 30, 50, 75, 100, 150, 200, 250, 15};
    const std::array<int, 14> round{-120, -90, -60, -30, 0, 5, 10, 15, 20, 25, 30, 60, 120, -120};
    unsigned failures = 0;
    auto check = [&](Kind kind, int current, const int* table, size_t count, int direction,
                     bool fine, bool wrap, int expected, const char* cmd) {
        const auto next = Settings::choose(kind, current, table, count, direction, fine, wrap);
        const auto text = next ? Settings::command(kind, *next) : std::nullopt;
        if (!next || *next != expected || !text || *text != cmd)
        {
            std::printf("FAILED setting=%d current=%d expected=%d command=%s\n",
                static_cast<int>(kind), current, expected, cmd);
            ++failures;
        }
    };
    check(Kind::Energy, 100, energy.data(), 9, 1, false, true, 150, "!energy 150");
    check(Kind::Energy, 255, energy.data(), 9, -1, false, true, 250, "!energy 250");
    check(Kind::Energy, 255, energy.data(), 9, 1, false, true, 15, "!energy 15");
    check(Kind::Energy, 1, energy.data(), 9, 1, false, true, 15, "!energy 15");
    check(Kind::Energy, 1, energy.data(), 9, -1, true, true, 255, "!energy 255");
    check(Kind::Energy, 255, energy.data(), 9, 1, true, false, 255, "!energy 255");
    check(Kind::RoundTime, 45, round.data(), 14, 1, false, true, 60, "!roundtime 60");
    check(Kind::RoundTime, 120, round.data(), 14, 1, false, true, -120, "!roundtime 120s");
    check(Kind::RoundTime, 0, round.data(), 14, -1, false, true, -30, "!roundtime 30s");
    check(Kind::RoundTime, -30, round.data(), 14, 1, false, true, 0, "!roundtime 0");
    check(Kind::RoundTime, 0, round.data(), 14, -1, true, true, -1, "!roundtime 1s");
    check(Kind::RoundTime, -128, round.data(), 14, 1, false, true, -120, "!roundtime 120s");
    check(Kind::RoundTime, -128, round.data(), 14, -1, true, true, 127, "!roundtime 127");
    check(Kind::Wins, 2, nullptr, 0, 1, false, true, 3, "!rounds 3");
    check(Kind::Wins, 3, nullptr, 0, 1, false, true, 5, "!rounds 5");
    check(Kind::Wins, 4, nullptr, 0, -1, false, true, 2, "!rounds 2");
    check(Kind::Wins, 8, nullptr, 0, -1, true, true, 5, "!rounds 5");
    check(Kind::Wins, 9, nullptr, 0, 1, false, true, 0, "!rounds 0");
    check(Kind::Wins, 9, nullptr, 0, 1, false, false, 9, "!rounds 9");
    check(Kind::Wins, 0, nullptr, 0, -1, false, false, 0, "!rounds 0");
    check(Kind::WormSelect, 0, nullptr, 0, 1, false, true, 1, "!wormselect on");
    check(Kind::WormSelect, 1, nullptr, 0, 1, false, true, 2, "!wormselect random");
    check(Kind::WormSelect, 2, nullptr, 0, 1, true, true, 0, "!wormselect off");
    check(Kind::WormSelect, 0, nullptr, 0, -1, false, true, 2, "!wormselect random");
    check(Kind::WormSelect, 2, nullptr, 0, 1, false, false, 2, "!wormselect random");
    check(Kind::Teleport, 0, nullptr, 0, 1, false, true, 1, "!teleport on");
    check(Kind::Teleport, 1, nullptr, 0, 1, true, true, 0, "!teleport off");
    check(Kind::Teleport, 0, nullptr, 0, -1, false, false, 0, "!teleport off");
    if (Settings::command(Kind::WormSelect, 3) || Settings::command(Kind::Teleport, 2) ||
        Settings::choose(Kind::WormSelect, 3, nullptr, 0, 1, false, true) ||
        Settings::choose(Kind::Teleport, -1, nullptr, 0, 1, false, true))
        ++failures;
    if (Settings::command(Kind::Energy, 0) || Settings::command(Kind::Energy, 256) ||
        Settings::command(Kind::RoundTime, 128) || Settings::command(Kind::RoundTime, -129) ||
        Settings::command(Kind::Wins, 4) || Settings::command(Kind::TurnTime, 128))
        ++failures;
    auto bad = round;
    bad[4] = -60;
    if (Settings::choose(Kind::RoundTime, 30, bad.data(), 14, 1, false, true))
        ++failures;
    if (failures)
        return 1;
    std::puts(
        "health limits, signed round-time units, native wins frame mapping and command bounds passed");
    return 0;
}
