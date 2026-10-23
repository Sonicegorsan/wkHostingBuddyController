#include "ExtendedPolicy.h"
#include <cstdio>

int main()
{
    using namespace ExtendedPolicy;
    unsigned failures = 0;
    const auto& gravity = specs[3];
    const auto& wind = specs[1];
    const auto& decay = specs[10];
    if (inputEvent(0x200) != InputEvent::FocusLost || inputEvent(0x300) != InputEvent::Changed ||
        inputEvent(0x100) != InputEvent::None ||
        inputEvent(static_cast<unsigned>(-2)) != InputEvent::None)
        ++failures;
    // Rope knocking's byte range is independent from the fixed-point rope speed.
    if (parse(specs[5], "255") != 255 || parse(specs[5], "256") ||
        parse(specs[14], "255") != 16711680 || parse(specs[14], "32768"))
        ++failures;
    if (parse(gravity, "0.25") != 16384 || parse(gravity, "0.239990234375") != 15728 ||
        parse(gravity, "0") || parse(gravity, "200.1") || parse(gravity, "NaN") ||
        parse(gravity, "0.25 trailing") || parse(gravity, "0,25") || parse(gravity, "inf"))
        ++failures;
    if (parse(wind, "-32768") != 32768 || parse(wind, "32767") != 32767 || parse(wind, "32768") ||
        parse(wind, "-32769") || parse(wind, "1.5") || command(wind, 65535) != "!wind -1")
        ++failures;
    if (parse(decay, "0.199981689453125") != 13106 || parse(decay, "1") ||
        command(decay, 13106) != "!petrolturndecay 0.199981689453125")
        ++failures;
    for (const auto& s : specs)
        if (numeric(s))
        {
            for (uint32_t raw : {0u, 1u, 255u, 256u, 13106u, 15728u, 65535u, 2097152u, 0x7fffffffu})
                if (valid(s, raw))
                {
                    auto text = argument(s, raw);
                    if (!text || parse(s, *text) != raw)
                        ++failures;
                }
        }
    if (command(specs[6], 3) != "!phasedwormsallied worms+weapons+damage" ||
        command(specs[7], 1) != "!phasedwormsenemy worms" || command(specs[6], 4) ||
        command(specs[8], 128) != "!explosionspushallobjects default" || command(specs[8], 2) ||
        cycle(specs[8], 128) != 0 || cycle(specs[8], 1) != 128 || cycle(specs[0], 1) != 0)
        ++failures;
    const auto& blood = specs[16];
    if (blood.page != 6 || blood.index != 6 || blood.offset != 17 || blood.width != 1 ||
        parse(blood, "255") != 255 || parse(blood, "256") || parse(blood, "-1") ||
        command(blood, 255) != "!bloodlevel 255")
        ++failures;
    const char* inputNames[]{"autoplacewormsbyally", "circularaim", "antilockaim", "antilockpower",
        "wormselectiondoesntendhotseat", "wormselectionisnevercancelled", "girderradiusassist"};
    const unsigned inputIndices[]{8, 14, 15, 16, 17, 18, 33},
        inputOffsets[]{19, 27, 28, 29, 30, 31, 46};
    for (size_t n = 0; n < 7; ++n)
    {
        const auto& s = specs[17 + n];
        if (s.page != 5 || s.index != inputIndices[n] || s.offset != inputOffsets[n] ||
            s.width != 1 || s.kind != Kind::Toggle || cycle(s, 0) != 1 || cycle(s, 1) != 0 ||
            valid(s, 2) || command(s, 1) != "!" + std::string(inputNames[n]) + " on" ||
            command(s, 0) != "!" + std::string(inputNames[n]) + " off")
            ++failures;
    }
    unsigned glitches = 0, rubberworm = 0, gameplay1 = 0, gameplay2 = 0;
    std::array<bool, 71> indices{};
    std::array<bool, 110> bytes{};
    for (const auto& s : specs)
    {
        if (s.index < indices.size())
            indices[s.index] = true;
        for (unsigned offset = s.offset; offset < s.offset + s.width && offset < bytes.size();
            ++offset)
            bytes[offset] = true;
        if (s.page == 4)
            ++glitches;
        if (s.page == 7)
            ++rubberworm;
        if (s.page == 2)
            ++gameplay1;
        if (s.page == 3)
            ++gameplay2;
        if (combo(s))
        {
            for (uint32_t raw = 0; raw < 256; ++raw)
                if (valid(s, raw))
                {
                    auto selected = selectionIndex(s, raw);
                    if (!selected || selectionRaw(s, *selected) != raw)
                        ++failures;
                }
            if (selectionRaw(s, -1) || selectionRaw(s, 256))
                ++failures;
        }
        if (s.kind == Kind::SignedFixed)
        {
            if (parse(s, "-16384") != 0xc0000000u || parse(s, "16384") != 0x40000000u ||
                parse(s, "-16384.001") || parse(s, "16384.001") ||
                parse(s, "-0.25") != 0xffffc000u ||
                command(s, 0xffffc000u) != "!rubberwormgravitystrength -0.25" ||
                parse(s, "-0.00000762939453125") != 0 ||
                parse(s, "-0.00002288818359375") != 0xffffffffu)
                ++failures;
            for (uint32_t raw : {0xc0000000u, 0xfffffffeu, 0xffffffffu, 0u, 1u, 0x40000000u})
            {
                auto number = argument(s, raw);
                if (!number || parse(s, *number) != raw)
                    ++failures;
            }
        }
    }
    if (glitches != 9 || rubberworm != 14 || gameplay1 != 17 || gameplay2 != 7 ||
        specs.size() != 71)
        ++failures;
    for (bool covered : indices)
        if (!covered)
            ++failures;
    // Native editor has no descriptor for the 4-byte header or byte 20.
    for (size_t offset = 0; offset < bytes.size(); ++offset)
        if (bytes[offset] != (offset >= 4 && offset != 20))
            ++failures;
    const auto& skip = specs[29];
    if (command(skip, 255) != "!skipwalking disabled" ||
        command(skip, 0) != "!skipwalking possible" ||
        command(skip, 1) != "!skipwalking facilitated" || command(skip, 2) ||
        selectionRaw(skip, 0) != 255 || selectionRaw(skip, 1) != 0 || selectionRaw(skip, 2) != 1 ||
        selectionRaw(skip, 3))
        ++failures;
    if (command(specs[30], 2) != "!blockroofing everywhere" ||
        command(specs[38], 3) != "!rubberwormgravitytype blackholelinear" ||
        command(specs[46], 5) != "!rubberwormkaosmod 5" || command(specs[46], 6) ||
        command(specs[36], 32768) != "!rubberwormwindinfluence 0.5" || parse(specs[33], "1.001") ||
        parse(specs[34], "0.2501") || parse(specs[36], "1.001") || parse(specs[40], "256"))
        ++failures;
    const auto& impact = specs[53];
    const auto& cure = specs[66];
    const auto& sheep = specs[67];
    if (command(impact, 255) != "!ximpactlossofcontrol off" ||
        command(impact, 0) != "!ximpactlossofcontrol on" || valid(impact, 1) ||
        cycle(impact, 255) != 0 || cycle(impact, 0) != 255)
        ++failures;
    if (command(specs[52], 2) != "!roperolldrops ropeorjump" ||
        command(specs[55], 2) != "!keepcontrolafterskimming keepcontrolandrope" ||
        command(cure, 255) != "!healthcratescurepoison dontcure" ||
        command(cure, 2) != "!healthcratescurepoison allalliedworms" ||
        selectionRaw(cure, 0) != 255 || selectionRaw(cure, 3) != 2 || selectionRaw(cure, 4) ||
        command(sheep, 3) != "!sheepheavensgate explode+fuse" ||
        command(sheep, 4) != "!sheepheavensgate odds" ||
        command(sheep, 7) != "!sheepheavensgate explode+fuse+odds" || selectionRaw(sheep, 0) != 1 ||
        selectionRaw(sheep, 6) != 7 || selectionRaw(sheep, 7))
        ++failures;
    if (parse(specs[48], "65535") != 65535 || parse(specs[48], "65536") ||
        parse(specs[50], "255") != 255 || parse(specs[50], "256") ||
        parse(specs[63], "0.0625") != 4096 || parse(specs[63], "128") != 8388608 ||
        parse(specs[63], "0.01") || parse(specs[63], "128.001") || parse(specs[70], "255") != 255 ||
        parse(specs[70], "256"))
        ++failures;
    for (size_t i = 0; i < specs.size(); ++i)
    {
        const auto& s = specs[i];
        if (s.offset + s.width > 110 || s.index >= 71)
            ++failures;
        for (size_t j = i + 1; j < specs.size(); ++j)
        {
            const auto& b = specs[j];
            if (s.index == b.index ||
                (s.offset < b.offset + b.width && b.offset < s.offset + s.width))
                ++failures;
        }
    }
    std::printf("extended exact fixed encoding, signed words, validation and modes: %u failures\n",
        failures);
    return failures ? 1 : 0;
}
