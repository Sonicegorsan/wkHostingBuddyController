#include "MenuPolicy.h"
#include <cstdio>
#include <cstring>

int main()
{
    using namespace MenuPolicy;
    unsigned failures = 0;
    auto find = [](const char* name) -> const Spec& {
        for (const auto& spec : specs)
            if (!strcmp(spec.name, name))
                return spec;
        std::abort();
    };
    auto check = [&](const char* name, int raw, int direction, bool fine, bool wrap, int expected,
                     const char* text, const int* table = nullptr) {
        const auto& spec = find(name);
        auto next = choose(spec, raw, table, direction, fine, wrap);
        auto cmd = next ? command(spec, *next) : std::nullopt;
        if (!next || *next != expected || !cmd || *cmd != text)
        {
            std::printf("FAILED %s raw=%d expected=%d\n", name, raw, expected);
            ++failures;
        }
    };
    const int round[]{-120, -90, -60, -30, 0, 5, 10, 15, 20, 25, 30, 60, 120, -120};
    const int retreat[]{0, 3, 5, 10, 0};
    check("roundtime", 226, -1, false, true, -60, "!roundtime 60s", round);
    check("turntime", 255, 1, true, true, 0, "!turntime 0");
    check("wormselect", 2, 1, false, true, 0, "!wormselect off");
    check("rounds", 4, -1, false, true, 2, "!rounds 2");
    check("artillery", 255, 1, false, true, 0, "!artillery off");
    check("stockpiling", 1, 1, false, true, 2, "!stockpiling anti");
    check("weaponcrates", 25, 1, true, true, 30, "!weaponcrates 30");
    check("weaponcrates", 100, 1, false, false, 100, "!weaponcrates 100");
    check("utilitycrates", 0, -1, false, true, 100, "!utilitycrates 100");
    check("suddendeath", 1, 1, false, true, 2, "!suddendeath classic");
    check("suddendeath", 3, 1, false, true, 0, "!suddendeath end");
    check("waterrise", 2, 1, false, true, 3, "!waterrise 3");
    check("fuse", 3, 1, false, true, 4, "!fuse ?");
    check("weaponretreat", 3, 1, false, true, 5, "!weaponretreat 5", retreat);
    check("weaponretreat", 127, 1, true, true, 0, "!weaponretreat 0", retreat);
    check("roperetreat", 0, -1, true, true, 127, "!roperetreat 127", retreat);
    const int hotseat[]{0, 5, 10, 15, 0};
    check("turndelay", 0, -1, true, true, 127, "!turndelay 127", hotseat);
    check("objects", 1, 1, false, true, 2, "!drums 8");
    check("objects", 2, 1, false, true, 5, "!hazards 8");
    check("objects", 5, 1, false, true, 0, "!hazards 0");
    check("objects", 1, 1, true, true, 45, "!mines 9");
    check("objects", 245, 1, true, true, 13, "!mines 1");
    check("nocrates-enable", 255, 1, false, true, 0, "!nocrates 0");
    check("nocrates-enable", 50, -1, false, true, 255, "!nocrates 255");
    check("nocrates", 20, 1, false, true, 30, "!nocrates 30");
    if (find("healthcrates").scheme != 0x48daee || find("utilitycrates").scheme != 0x48daf0 ||
        find("replay").scheme != 0x48dae4 || find("replay").id != 0x4d9 ||
        find("dud").scheme != 0x48daf3 || find("dud").id != 0x4d6 || objectCount(29) != 29 ||
        objectCount(30) != 30 || objectCount(44) != 100 || objectCount(59) != 250)
        ++failures;
    for (size_t i = 0; i < specs.size(); i++)
    {
        if (specs[i].scheme != 0x48dc18 &&
            (specs[i].scheme < 0x48dae0 || specs[i].scheme > 0x48daf8))
            ++failures;
        for (size_t j = i + 1; j < specs.size(); j++)
            if (specs[i].id == specs[j].id || specs[i].offset == specs[j].offset)
                ++failures;
    }
    if (command(find("healthcrates"), 15) || choose(find("fuse"), 255, nullptr, 1, false, true) ||
        expectedByte(-128) != 128 || expectedByte(-1) != 255)
        ++failures;
    if (waterRiseVisible(0) || !waterRiseVisible(1) || !waterRiseVisible(2) ||
        !waterRiseVisible(3) || waterRiseVisible(-1) || waterRiseVisible(4))
        ++failures;
    if (failures)
        return 1;
    std::puts("menu signed bytes, percentages, named enums and selection limits passed");
    return 0;
}
