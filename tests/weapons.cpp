#include "WeaponSpecs.h"
#include "WeaponStarPolicy.h"
#include <cstring>
#include <cstdio>

int main()
{
    using namespace WeaponPolicy;
    unsigned failures = 0;
    auto check = [&](bool yes, const char* name) {
        if (!yes)
        {
            ++failures;
            std::printf("FAILED %s\n", name);
        }
    };
    // Native 4F4270/4F4C40 distinguish wheel modes 2/3 from click modes 0/1:
    // every tab clamps wheels but permits clicks across both endpoints.
    for (int tab = 0; tab < 4; ++tab)
    {
        const int top = maximum[tab];
        check(choose(tab, top, 1, false) == top && choose(tab, 0, -1, false) == 0,
            "weapon wheel clamps at both endpoints on every tab");
        check(choose(tab, top, 1, true) == 0 && choose(tab, 0, -1, true) == top,
            "weapon clicks wrap at both endpoints on every tab");
    }
    if (choose(0, 10, 1, true) != 0 || choose(0, 0, -1, true) != 10 ||
        choose(0, 10, 1, false) != 10 || choose(1, 0, -1, true) != 4 ||
        choose(3, 5, 1, true) != 0 || choose(2, 9, 1, false) != 9 || choose(1, 5, 1, true) ||
        choose(4, 0, 1, true))
        check(false, "native ammo, power, delay and crate ranges reject invalid values");
    if (command("bazooka", 0, 10) != "!ammo bazooka inf" ||
        command("bazooka", 1, 0) != "!power bazooka 1" ||
        command("bazooka", 1, 4) != "!power bazooka 5" ||
        command("bazooka", 2, 9) != "!delay bazooka 9" ||
        command("bazooka", 3, 5) != "!crate bazooka 5" || command("bazooka", 1, 5))
        check(false, "HB commands encode infinity and one-based weapon power");
    bool bazooka = false, uzi = false, freeze = false, jetpack = false, mine = false, holy = false,
         girderPack = false;
    for (size_t i = 0; i < specs.size(); i++)
    {
        const auto& s = specs[i];
        if (!std::strcmp(s.name, "bazooka"))
            bazooka = s.scheme == 0x48db04 && s.offset == 0xc4f8;
        if (!std::strcmp(s.name, "uzi"))
            uzi = s.scheme == 0x48db2c && s.offset == 0x7d8;
        if (!std::strcmp(s.name, "land mine"))
            mine = s.scheme == 0x48db40;
        if (!std::strcmp(s.name, "holy"))
            holy = s.scheme == 0x48db8c;
        if (!std::strcmp(s.name, "girder starter-pack"))
            girderPack = s.scheme == 0x48dbc4;
        if (!std::strcmp(s.name, "freeze"))
            freeze = s.scheme == 0x48dbb8;
        if (!std::strcmp(s.name, "jet pack"))
            jetpack = s.scheme == 0x48dba0;
        check(
            s.scheme >= 0x48db04 && s.scheme <= 0x48dc00 && (s.scheme - 0x48db04) % 4 == 0, s.name);
        for (size_t j = i + 1; j < specs.size(); j++)
            if (((s.offset == specs[j].offset || s.id == specs[j].id) &&
                    (s.view == specs[j].view || s.view == -1 || specs[j].view == -1)) ||
                s.scheme == specs[j].scheme)
                check(false, s.name);
    }
    if (!bazooka || !uzi || !freeze || !jetpack || !mine || !holy || !girderPack)
        check(false, "known native weapon controls map to their scheme fields");
    using namespace WeaponStarPolicy;
    if (toggle(0, false, false) != 1 || toggle(1, false, false) != 0 ||
        toggle(1, true, false) != 0 || toggle(0, true, false) != 0 || toggle(0, false, true) != 1 ||
        toggle(1, true, true) != 0 || toggle(2, false, false))
        check(false, "weapon upgrade toggles preserve native click and wheel semantics");
    if (fuelDisplay(0) != 30 || fuelDisplay(5) != 0 || fuelDisplay(20) != 15 ||
        fuelDisplay(255) != 250 || fuelNext(5, 1, false, true) != 15 ||
        fuelNext(255, 1, false, true) != 0 || fuelNext(5, -1, false, true) != 250 ||
        fuelNext(5, -1, false, false) != 0 || fuelNext(20, 1, true, true) != 16 ||
        fuelNext(255, 1, true, false) != 250 || fuelNext(256, 1, false, true) || fuelWire(0) != 5 ||
        fuelWire(30) != 0 || fuelWire(250) != 255 || fuelCommand(0) != "!power jet pack inf" ||
        fuelCommand(250) != "!power jet pack 250" || fuelCommand(251))
        check(false, "jetpack fuel sentinel, display units, presets and HB command agree");
    const unsigned expectedRvas[]{0x48dafa, 0x48dafe, 0x48daff, 0x48db00, 0x48db01};
    for (size_t i = 0; i < upgrades.size(); ++i)
        check(upgrades[i].scheme == expectedRvas[i], upgrades[i].name);
    std::printf(
        "weapon protocol units, cycles and 64 unique native mappings: %u failures\n", failures);
    return failures ? 1 : 0;
}
