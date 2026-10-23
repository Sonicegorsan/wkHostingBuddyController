#pragma once
#include "Selection.h"
#include <string>

namespace WeaponStarPolicy
{
    struct Upgrade
    {
        unsigned offset, id, scheme, onSprite, offSprite;
        const char* name;
    };

    // Native 4F3850/4F4340; commands independently verified against received bytes.
    inline constexpr std::array<Upgrade, 5> upgrades{
        {{0x8238, 0x533, 0x48dafa, 0x13f, 0x140, "aquasheep"},
            {0x1888, 0x534, 0x48dafe, 0x137, 0x13e, "goldgrenade"},
            {0x7d8, 0x535, 0x48daff, 0x138, 0x13b, "goldshotgun"},
            {0x5b48, 0x536, 0x48db00, 0x13a, 0x13c, "goldbanana"},
            {0x6bf8, 0x537, 0x48db01, 0x139, 0x13d, "goldlongbow"}}};

    inline std::optional<int> toggle(int raw, bool right, bool wheel)
    {
        if (raw < 0 || raw > 1)
            return std::nullopt;
        // Left toggles; right clears; wheel selects on/off (native 4F4340).
        return right ? 0 : wheel ? 1 : 1 - raw;
    }

    inline constexpr std::array<int, 10> fuelPresets{0, 15, 30, 50, 75, 100, 150, 200, 250, 0};

    inline int fuelDisplay(int raw)
    {
        return raw < 5 ? 30 : raw - 5;
    }

    // HB canonicalizes the default 30 to legacy power 0, not extended 35.
    inline int fuelWire(int fuel)
    {
        return fuel == 30 ? 0 : fuel + 5;
    }

    inline std::optional<int> fuelNext(int raw, int direction, bool fine, bool wrap)
    {
        if (raw < 0 || raw > 255)
            return std::nullopt;
        return Selection::step(fuelDisplay(raw), fuelPresets.data(), fuelPresets.size(), 0, 250,
            direction, fine, wrap);
    }

    inline std::optional<std::string> fuelCommand(int fuel)
    {
        if (fuel < 0 || fuel > 250)
            return std::nullopt;
        return "!power jet pack " + (fuel ? std::to_string(fuel) : std::string("inf"));
    }
}
