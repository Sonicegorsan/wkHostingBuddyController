#pragma once
#include <array>
#include <optional>
#include <string>

namespace WeaponPolicy
{
    struct Spec
    {
        unsigned offset, id, scheme;
        const char* name;
        int view;
    };

    // Scheme byte order, independently established from the native editor:
    // ammo, power (zero-based), turn delay, crate weight.
    inline constexpr std::array<int, 4> maximum{10, 4, 9, 5};
    inline constexpr std::array<const char*, 4> verbs{"ammo", "power", "delay", "crate"};

    inline bool nativeGridAdjustable(const Spec& s, int tab)
    {
        if (tab < 0 || tab > 3)
            return false;
        // Native 4F2450: superweapon columns power/crates hidden; teleport,
        // parachute and bungee power hidden too. Presence of bytes in WSC does not
        // establish a supported named HB command.
        if (s.scheme >= 0x48dbb8 && (tab == 1 || tab == 3))
            return false;
        if (tab == 1 && (s.scheme == 0x48db70 || s.scheme == 0x48db68 || s.scheme == 0x48db6c))
            return false;
        return s.view != 1 || (tab != 1 && tab != 3);
    }

    inline std::optional<int> choose(int tab, int raw, int direction, bool wrap)
    {
        if (tab < 0 || tab > 3 || raw < 0 || raw > maximum[tab] ||
            (direction != 1 && direction != -1))
            return std::nullopt;
        int next = raw + direction;
        if (next < 0)
            next = wrap ? maximum[tab] : 0;
        if (next > maximum[tab])
            next = wrap ? 0 : maximum[tab];
        return next;
    }

    inline std::optional<std::string> command(const char* name, int tab, int raw)
    {
        if (!name || !*name || tab < 0 || tab > 3 || raw < 0 || raw > maximum[tab])
            return std::nullopt;
        auto value =
            tab == 0 && raw == 10 ? std::string("inf") : std::to_string(raw + (tab == 1 ? 1 : 0));
        return std::string("!") + verbs[tab] + " " + name + " " + value;
    }
}
