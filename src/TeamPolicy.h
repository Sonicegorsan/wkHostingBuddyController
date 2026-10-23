#pragma once
#include <optional>
#include <string>
#include <array>

namespace TeamPolicy
{
    enum class Kind
    {
        Worms,
        Handicap,
        Colour
    };

    struct Target
    {
        unsigned slot, number;
    };

    inline std::optional<Target> target(unsigned row, const std::array<bool, 6>& active)
    {
        if (row >= 6)
            return std::nullopt;
        const unsigned number = row + 1;
        for (unsigned i = 0; i < 6; ++i)
            if (active[i])
            {
                if (!row)
                    return Target{i, number};
                --row;
            }
        return std::nullopt;
    }

    inline std::optional<int> choose(Kind kind, int raw, int direction, bool wrap = true)
    {
        if (direction != 1 && direction != -1)
            return std::nullopt;
        if (kind == Kind::Worms)
        {
            if (raw < 1 || raw > 8)
                return std::nullopt;
            const int next = raw + direction;
            return next < 1 ? 1 : next > 8 ? 8 : next;
        }
        if (kind == Kind::Colour)
        {
            if (raw < 0 || raw > 5)
                return std::nullopt;
            if (!wrap)
            {
                const int next = raw + direction;
                return next < 0 ? 0 : next > 5 ? 5 : next;
            }
            return (raw + direction + 6) % 6;
        }
        if (raw != 0 && raw != 1 && raw != 255)
            return std::nullopt;
        int next = (raw == 255 ? -1 : raw) + direction;
        if (next > 1)
            next = wrap ? -1 : 1;
        if (next < -1)
            next = wrap ? 1 : -1;
        return next < 0 ? 255 : next;
    }

    inline std::optional<std::string> command(Kind kind, unsigned number, int raw)
    {
        if (number < 1 || number > 6)
            return std::nullopt;
        const auto prefix = std::to_string(number) + " ";
        if (kind == Kind::Worms && raw >= 1 && raw <= 8)
            return "!worms " + prefix + std::to_string(raw);
        if (kind == Kind::Colour && raw >= 0 && raw <= 5)
        {
            const char* colours[] = {"R", "B", "G", "Y", "M", "C"};
            return "!colour " + prefix + colours[raw];
        }
        if (kind == Kind::Handicap && (raw == 0 || raw == 1 || raw == 255))
            return "!handicap " + prefix + (raw == 0 ? "x" : raw == 1 ? "+" : "-");
        return std::nullopt;
    }
}
