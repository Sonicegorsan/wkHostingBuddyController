#pragma once
#include "Selection.h"
#include <string>

namespace Settings
{
    enum class Kind
    {
        TurnTime,
        RoundTime,
        Energy,
        Wins,
        WormSelect,
        Teleport
    };
    inline constexpr std::array<int, 7> wins{0, 1, 2, 3, 5, 7, 9};

    inline std::optional<std::string> command(Kind kind, int desired)
    {
        switch (kind)
        {
        case Kind::WormSelect:
            if (desired >= 0 && desired <= 2)
                return std::string("!wormselect ") + (desired == 0      ? "off"
                                                         : desired == 1 ? "on"
                                                                        : "random");
            break;
        case Kind::Teleport:
            if (desired == 0 || desired == 1)
                return std::string("!teleport ") + (desired ? "on" : "off");
            break;
        case Kind::TurnTime:
            if (desired >= -1 && desired <= 127)
                return "!turntime " + (desired < 0 ? std::string("inf") : std::to_string(desired));
            break;
        case Kind::RoundTime:
            if (desired >= -128 && desired <= 127)
                return "!roundtime " + std::to_string(desired < 0 ? -desired : desired) +
                       (desired < 0 ? "s" : "");
            break;
        case Kind::Energy:
            if (desired >= 1 && desired <= 255)
                return "!energy " + std::to_string(desired);
            break;
        case Kind::Wins:
            if (std::find(wins.begin(), wins.end(), desired) != wins.end())
                return "!rounds " + std::to_string(desired);
            break;
        }
        return std::nullopt;
    }

    inline std::optional<int> choose(
        Kind kind, int current, const int* table, size_t count, int direction, bool fine, bool wrap)
    {
        if (kind == Kind::WormSelect || kind == Kind::Teleport)
        {
            const int maximum = kind == Kind::WormSelect ? 2 : 1;
            if (current < 0 || current > maximum || !direction)
                return std::nullopt;
            const int next = current + (direction > 0 ? 1 : -1);
            if (next < 0)
                return wrap ? maximum : 0;
            if (next > maximum)
                return wrap ? 0 : maximum;
            return next;
        }
        if (kind == Kind::Wins)
        {
            if (current < 0 || current > 255 || !direction)
                return std::nullopt;
            // Native sprite mapping floors non-preset counts (e.g. 4 displays frame 3).
            auto upper = std::upper_bound(wins.begin(), wins.end(), current);
            const int index = static_cast<int>(upper - wins.begin()) - 1;
            const int next = index + (direction > 0 ? 1 : -1);
            if (next < 0)
                return wrap ? wins.back() : wins.front();
            if (next >= static_cast<int>(wins.size()))
                return wrap ? wins.front() : wins.back();
            return wins[next];
        }
        const int minimum = kind == Kind::TurnTime ? -1 : kind == Kind::RoundTime ? -128 : 1;
        const int maximum = kind == Kind::Energy ? 255 : 127;
        return Selection::step(current, table, count, minimum, maximum, direction, fine, wrap);
    }
}
