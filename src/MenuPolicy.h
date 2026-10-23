#pragma once
#include "Settings.h"

namespace MenuPolicy
{
    enum class Rule
    {
        Common,
        Boolean,
        Number,
        Percent,
        Stockpile,
        SuddenDeath,
        WaterRise,
        Fuse,
        Objects,
        NoCratesToggle
    };

    struct Spec
    {
        const char* name;
        unsigned offset, id, scheme, table, count;
        Rule rule;
        Settings::Kind kind;
        int minimum, maximum, frames;
    };

    using K = Settings::Kind;
    using R = Rule;

    inline bool waterRiseVisible(int suddenDeath)
    {
        return suddenDeath >= 1 && suddenDeath <= 3;
    }

    inline constexpr std::array<Spec, 26> specs{{{"energy", 0x34e8, 0x504, 0x48daf5, 0x2a96e0, 9,
                                                     R::Common, K::Energy, 1, 255, 0},
        {"rounds", 0x37e4, 0x502, 0x48daf8, 0, 0, R::Common, K::Wins, 0, 9, 7},
        {"turntime", 0x3a98, 0x501, 0x48daf6, 0x2a965c, 9, R::Common, K::TurnTime, -1, 127, 0},
        {"roundtime", 0x3d94, 0x500, 0x48daf7, 0x2a96a8, 14, R::Common, K::RoundTime, -128, 127, 0},
        {"wormselect", 0x4344, 0x4d1, 0x48dae9, 0, 0, R::Common, K::WormSelect, 0, 2, 3},
        {"teleport", 0x4090, 0x4d7, 0x48daf4, 0, 0, R::Common, K::Teleport, 0, 1, 2},
        {"artillery", 0x537c, 0x4d2, 0x48dae6, 0, 0, R::Boolean, K::Teleport, 0, 1, 2},
        {"falldamage", 0x3234, 0x505, 0x48dae5, 0, 0, R::Boolean, K::Teleport, 0, 1, 2},
        {"stockpiling", 0x29d0, 0x4db, 0x48dae8, 0, 0, R::Stockpile, K::Teleport, 0, 2, 3},
        {"donorcards", 0x105c, 0x52c, 0x48daed, 0, 0, R::Boolean, K::Teleport, 0, 1, 2},
        {"showtime", 0x50c8, 0x4d5, 0x48dae3, 0, 0, R::Boolean, K::Teleport, 0, 1, 2},
        {"weaponretreat", 0x1bbc, 0x526, 0x48dae1, 0x2a9694, 5, R::Number, K::Teleport, 0, 127, 0},
        // TODO: Recheck HB's rope-retreat limit: native editor allows 255; HB rejects >127.
        {"roperetreat", 0x18c0, 0x527, 0x48dae2, 0x2a9694, 5, R::Number, K::Teleport, 0, 127, 0},
        {"turndelay", 0x15c4, 0x525, 0x48dae0, 0x2a9680, 5, R::Number, K::Teleport, 0, 127, 0},
        {"crateenergy", 0x1eb8, 0x52b, 0x48daef, 0x2a9704, 8, R::Number, K::Teleport, 0, 255, 0},
        {"weaponcrates", 0x2468, 0x528, 0x48daec, 0, 0, R::Percent, K::Teleport, 0, 100, 11},
        {"healthcrates", 0x21b4, 0x52a, 0x48daee, 0, 0, R::Percent, K::Teleport, 0, 100, 11},
        {"utilitycrates", 0x1310, 0x529, 0x48daf0, 0, 0, R::Percent, K::Teleport, 0, 100, 11},
        {"suddendeath", 0x48ac, 0x4d4, 0x48daea, 0, 0, R::SuddenDeath, K::Teleport, 0, 3, 4},
        {"waterrise", 0x45f8, 0x4d0, 0x48daeb, 0, 0, R::WaterRise, K::Teleport, 0, 3, 4},
        {"dud", 0x4e14, 0x4d6, 0x48daf3, 0, 0, R::Boolean, K::Teleport, 0, 1, 2},
        {"fuse", 0x2f80, 0x4dd, 0x48daf2, 0, 0, R::Fuse, K::Teleport, 0, 4, 5},
        {"replay", 0x4b60, 0x4d9, 0x48dae4, 0, 0, R::Boolean, K::Teleport, 0, 1, 2},
        {"objects", 0x2c84, 0x4dc, 0x48daf1, 0, 0, R::Objects, K::Teleport, 1, 59, 4},
        {"nocrates", 0x271c, 0x52d, 0x48dc18, 0, 0, R::Percent, K::Teleport, 0, 100, 11},
        {"nocrates-enable", 0x468, 0x691, 0x48dc18, 0, 0, R::NoCratesToggle, K::Teleport, 0, 255,
            2}}};

    inline int objectMode(int raw)
    {
        if (raw == 3 || raw == 4)
            return 1;
        if (raw == 6 || raw == 7)
            return 0;
        return raw == 5 ? 3 : raw & 3;
    }

    inline int objectIndex(int raw)
    {
        return raw < 8 ? 8 : (raw >> 2) - 2;
    }

    inline int objectCount(int index)
    {
        return index < 30 ? index : index < 44 ? 5 * index - 120 : 10 * index - 340;
    }

    inline int objectByte(int mode, int index)
    {
        if (index == 8)
        {
            constexpr int defaults[]{0, 1, 2, 5};
            return defaults[mode];
        }
        return mode | (4 * (index + 2));
    }

    inline int displayed(const Spec& spec, int raw)
    {
        if (spec.rule == R::Common && (spec.kind == K::TurnTime || spec.kind == K::RoundTime))
            return raw >= 128 ? raw - 256 : raw;
        if (spec.rule == R::Boolean)
            return raw != 0;
        if (spec.rule == R::Percent)
            return raw / 10 * 10;
        return raw;
    }

    inline std::optional<int> choose(
        const Spec& spec, int raw, const int* table, int direction, bool fine, bool wrap)
    {
        const int current = displayed(spec, raw);
        if (spec.rule == R::NoCratesToggle)
        {
            if (raw < 0 || raw > 255 || !direction)
                return std::nullopt;
            const bool enabled = raw != 255;
            if (!wrap && ((direction > 0 && enabled) || (direction < 0 && !enabled)))
                return raw;
            return enabled ? 255 : 0;
        }
        if (spec.rule == R::Objects)
        {
            if (raw < 0 || raw > 255 || !direction)
                return std::nullopt;
            int mode = objectMode(raw), index = objectIndex(raw);
            if (index < 1 || index > 59)
                return std::nullopt;
            if (fine)
            {
                // A zero-object count is not an independent HB setting.
                if (mode == 0)
                    return raw;
                index += direction > 0 ? 1 : -1;
                if (index < 1)
                    index = wrap ? 59 : 1;
                if (index > 59)
                    index = wrap ? 1 : 59;
            }
            else
            {
                mode += direction > 0 ? 1 : -1;
                if (mode < 0)
                    mode = wrap ? 3 : 0;
                if (mode > 3)
                    mode = wrap ? 0 : 3;
                if (mode == 0)
                    return 0;
            }
            return objectByte(mode, index);
        }
        if (spec.rule == R::Common)
            return Settings::choose(spec.kind, current, table, spec.count, direction, fine, wrap);
        if (spec.rule == R::Number)
            return Selection::step(
                current, table, spec.count, spec.minimum, spec.maximum, direction, fine, wrap);
        if (current < spec.minimum || current > spec.maximum || !direction)
            return std::nullopt;
        const int step = spec.rule == R::Percent ? 10 : 1;
        int next = current + (direction > 0 ? step : -step);
        if (next < spec.minimum)
            return wrap ? spec.maximum : spec.minimum;
        if (next > spec.maximum)
            return wrap ? spec.minimum : spec.maximum;
        return next;
    }

    inline std::optional<std::string> command(const Spec& spec, int desired)
    {
        if (spec.rule == R::Objects)
        {
            if (desired < 0 || desired > 255)
                return std::nullopt;
            int mode = objectMode(desired), index = objectIndex(desired);
            if (index < 1 || index > 59)
                return std::nullopt;
            // Current in-room help names !hazards; !objects is map decoration density.
            const char* name = mode == 1 ? "mines" : mode == 2 ? "drums" : "hazards";
            return "!" + std::string(name) + " " + std::to_string(mode ? objectCount(index) : 0);
        }
        if (spec.rule == R::NoCratesToggle)
        {
            if (desired != 0 && desired != 255)
                return std::nullopt;
            return "!nocrates " + std::to_string(desired);
        }
        if (spec.rule == R::Common)
            return Settings::command(spec.kind, desired);
        if (desired < spec.minimum || desired > spec.maximum)
            return std::nullopt;
        std::string parameter;
        switch (spec.rule)
        {
        case R::Boolean:
            parameter = desired ? "on" : "off";
            break;
        case R::Stockpile:
            parameter = desired == 0 ? "off" : desired == 1 ? "on" : "anti";
            break;
        case R::SuddenDeath:
            parameter = desired == 0   ? "end"
                        : desired == 1 ? "nuke"
                        : desired == 2 ? "classic"
                                       : "none";
            break;
        case R::WaterRise:
            parameter = std::to_string(desired);
            break;
        case R::Fuse:
            parameter = desired == 4 ? "?" : std::to_string(desired);
            break;
        case R::Percent:
            if (desired % 10)
                return std::nullopt;
            [[fallthrough]];
        default:
            parameter = std::to_string(desired);
            break;
        }
        return "!" + std::string(spec.name) + " " + parameter;
    }

    inline int expectedByte(int desired)
    {
        return desired & 255;
    }
}
