#pragma once
#include <array>
#include <optional>
#include <string>
#include <sstream>
#include <locale>
#include <iomanip>
#include <cmath>
#include <cstdint>
#include <limits>

namespace ExtendedPolicy
{
    enum class Kind
    {
        Integer,
        Signed,
        Fixed,
        SignedFixed,
        Toggle,
        BiasedToggle,
        TriState,
        Phased,
        SkipWalking,
        Roofing,
        GravityType,
        Kaos,
        RopeDrops,
        Skimming,
        HealthCure,
        SheepGate
    };
    enum class InputEvent
    {
        None,
        Changed,
        FocusLost
    };

    inline InputEvent inputEvent(unsigned code)
    {
        // Native 412C40 sends 200 on WM_KILLFOCUS; 413150 sends 300 after edits.
        return code == 0x300   ? InputEvent::Changed
               : code == 0x200 ? InputEvent::FocusLost
                               : InputEvent::None;
    }

    struct Spec
    {
        unsigned index, offset, width, vtable, input, reset;
        Kind kind;
        int64_t minimum, maximum;
        const char* name;
        unsigned page = 1;
    };

    // 44CBE0 factories, descriptor DDX and read-only render virtuals.
    inline constexpr std::array<Spec, 71> specs{{{0, 4, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0,
                                                     1, "constantwind"},
        {1, 5, 2, 0x250614, 0x140, 0x3c8, Kind::Signed, -32768, 32767, "wind"},
        {2, 7, 1, 0x2505a8, 0x140, 0x3c8, Kind::Integer, 0, 255, "windbias"},
        {3, 8, 4, 0x250560, 0x140, 0x3c8, Kind::Fixed, 1, 0xc80000, "gravity"},
        {4, 12, 4, 0x250560, 0x140, 0x3c8, Kind::Fixed, 0, 0x28ccc, "terrainfriction"},
        {5, 16, 1, 0x2505a8, 0x140, 0x3c8, Kind::Integer, 0, 255, "ropeknocking"},
        {12, 25, 1, 0x2505f0, 0x140, 0x570, Kind::Phased, 0, 3, "phasedwormsallied"},
        {13, 26, 1, 0x2505f0, 0x140, 0x570, Kind::Phased, 0, 3, "phasedwormsenemy"},
        {25, 38, 1, 0x2505cc, 0x13c, 0x28c, Kind::TriState, 0, 128, "explosionspushallobjects"},
        {32, 45, 1, 0x2505cc, 0x13c, 0x28c, Kind::TriState, 0, 128,
            "pneumaticdrillimpartsvelocity"},
        {34, 47, 2, 0x250680, 0x140, 0x3c8, Kind::Fixed, 0, 65535, "petrolturndecay"},
        {35, 49, 1, 0x2505a8, 0x140, 0x3c8, Kind::Integer, 1, 255, "petroltouchdecay"},
        {36, 50, 2, 0x250680, 0x140, 0x3c8, Kind::Integer, 1, 65535, "maximumflameletcount"},
        {37, 52, 4, 0x250560, 0x140, 0x3c8, Kind::Fixed, 0, 0x7fffffff, "maximumprojectilespeed"},
        {38, 56, 4, 0x250560, 0x140, 0x3c8, Kind::Fixed, 0, 0x7fffffff, "maximumropespeed"},
        {39, 60, 4, 0x250560, 0x140, 0x3c8, Kind::Fixed, 0, 0x7fffffff, "maximumjetpackspeed"},
        {6, 17, 1, 0x2505a8, 0x140, 0x3c8, Kind::Integer, 0, 255, "bloodlevel", 6},
        {8, 19, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1, "autoplacewormsbyally", 5},
        {14, 27, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1, "circularaim", 5},
        {15, 28, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1, "antilockaim", 5},
        {16, 29, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1, "antilockpower", 5},
        {17, 30, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1, "wormselectiondoesntendhotseat", 5},
        {18, 31, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1, "wormselectionisnevercancelled", 5},
        {33, 46, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1, "girderradiusassist", 5},
        {41, 68, 1, 0x2505cc, 0x13c, 0x28c, Kind::TriState, 0, 128, "indianropeglitch", 4},
        {42, 69, 1, 0x2505cc, 0x13c, 0x28c, Kind::TriState, 0, 128, "herddoublingglitch", 4},
        {43, 70, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1, "jetpackbungeeglitch", 4},
        {44, 71, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1, "anglecheatglitch", 4},
        {45, 72, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1, "glideglitch", 4},
        {46, 73, 1, 0x250734, 0x140, 0x570, Kind::SkipWalking, 0, 255, "skipwalking", 4},
        {47, 74, 1, 0x2505f0, 0x140, 0x570, Kind::Roofing, 0, 2, "blockroofing", 4},
        {48, 75, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1, "floatingweaponglitch", 4},
        {62, 101, 1, 0x2505cc, 0x13c, 0x28c, Kind::TriState, 0, 128, "terrainoverlapphasingglitch",
            4},
        {49, 76, 4, 0x250560, 0x140, 0x3c8, Kind::Fixed, 0, 65536, "rubberwormbounciness", 7},
        {50, 80, 4, 0x250560, 0x140, 0x3c8, Kind::Fixed, 0, 16384, "rubberwormairviscosity", 7},
        {51, 84, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1,
            "rubberwormairviscosityappliestoworms", 7},
        {52, 85, 4, 0x250560, 0x140, 0x3c8, Kind::Fixed, 0, 65536, "rubberwormwindinfluence", 7},
        {53, 89, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1,
            "rubberwormwindinfluenceappliestoworms", 7},
        {54, 90, 1, 0x2505f0, 0x140, 0x570, Kind::GravityType, 0, 3, "rubberwormgravitytype", 7},
        {55, 91, 4, 0x250758, 0x140, 0x3c8, Kind::SignedFixed, -0x40000000, 0x40000000,
            "rubberwormgravitystrength", 7},
        {56, 95, 1, 0x2505a8, 0x140, 0x3c8, Kind::Integer, 0, 255, "rubberwormcraterate", 7},
        {57, 96, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1, "rubberwormcrateshower", 7},
        {58, 97, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1, "rubberwormantisink", 7},
        {59, 98, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1, "rubberwormrememberweapons", 7},
        {60, 99, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1, "rubberwormextendedfusesherds", 7},
        {61, 100, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1, "rubberwormantilockaim", 7},
        {66, 105, 1, 0x2505f0, 0x140, 0x570, Kind::Kaos, 0, 5, "rubberwormkaosmod", 7},
        {7, 18, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1, "unrestrictrope", 2},
        {9, 21, 2, 0x250680, 0x140, 0x3c8, Kind::Integer, 0, 65535, "maximumcratecountonmapatonce",
            2},
        {10, 23, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1, "suddendeathdisableswormselect", 2},
        {11, 24, 1, 0x2505a8, 0x140, 0x3c8, Kind::Integer, 0, 255, "suddendeathwormdamageperturn",
            2},
        {19, 32, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1, "battyrope", 2},
        {20, 33, 1, 0x2505f0, 0x140, 0x570, Kind::RopeDrops, 0, 2, "roperolldrops", 2},
        {21, 34, 1, 0x250710, 0x13c, 0x28c, Kind::BiasedToggle, 0, 255, "ximpactlossofcontrol", 2},
        {22, 35, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1, "keepcontrolafterbumpinghead", 2},
        {23, 36, 1, 0x2505f0, 0x140, 0x570, Kind::Skimming, 0, 2, "keepcontrolafterskimming", 2},
        {24, 37, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1, "falldamageistriggeredbyexplosions",
            2},
        {26, 39, 1, 0x2505cc, 0x13c, 0x28c, Kind::TriState, 0, 128, "undeterminedcrates", 2},
        {27, 40, 1, 0x2505cc, 0x13c, 0x28c, Kind::TriState, 0, 128, "undeterminedfuses", 2},
        {28, 41, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1, "pausetimerwhilefiring", 2},
        {29, 42, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1, "lossofcontroldoesntendturn", 2},
        {30, 43, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1, "weaponusedoesntendturn", 2},
        {31, 44, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1, "wudetdoesntblockanyweapons", 2},
        {40, 64, 4, 0x250560, 0x140, 0x3c8, Kind::Fixed, 4096, 8388608, "gameenginespeed", 2},
        {63, 102, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1, "fractionalroundtimer", 3},
        {64, 103, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1, "automaticendofturnretreat", 3},
        {65, 104, 1, 0x250734, 0x140, 0x570, Kind::HealthCure, 0, 255, "healthcratescurepoison", 3},
        {67, 106, 1, 0x2505f0, 0x140, 0x570, Kind::SheepGate, 1, 7, "sheepheavensgate", 3},
        {68, 107, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1, "conserveinstantutilities", 3},
        {69, 108, 1, 0x2505cc, 0x13c, 0x28c, Kind::Toggle, 0, 1, "expediteinstantutilities", 3},
        {70, 109, 1, 0x2505a8, 0x140, 0x3c8, Kind::Integer, 0, 255, "doubletimestacklimit", 3}}};

    inline int64_t signedValue(const Spec& s, uint32_t raw)
    {
        if (s.kind == Kind::Signed)
            return static_cast<int16_t>(raw);
        if (s.kind == Kind::SignedFixed)
            return raw >= 0x80000000u ? static_cast<int64_t>(raw) - 0x100000000LL : raw;
        return raw;
    }

    inline bool valid(const Spec& s, uint32_t raw)
    {
        if ((s.width == 1 && raw > 255) || (s.width == 2 && raw > 65535))
            return false;
        if (s.kind == Kind::TriState)
            return raw == 0 || raw == 1 || raw == 128;
        if (s.kind == Kind::SkipWalking)
            return raw == 255 || raw == 0 || raw == 1;
        if (s.kind == Kind::HealthCure)
            return raw == 255 || raw <= 2;
        if (s.kind == Kind::BiasedToggle)
            return raw == 255 || raw == 0;
        const int64_t value = signedValue(s, raw);
        return value >= s.minimum && value <= s.maximum;
    }

    inline bool fixed(const Spec& s)
    {
        return s.kind == Kind::Fixed || s.kind == Kind::SignedFixed;
    }

    inline bool numeric(const Spec& s)
    {
        return s.kind == Kind::Integer || s.kind == Kind::Signed || fixed(s);
    }

    inline bool combo(const Spec& s)
    {
        return s.kind == Kind::Phased || s.kind == Kind::SkipWalking || s.kind == Kind::Roofing ||
               s.kind == Kind::GravityType || s.kind == Kind::Kaos || s.kind == Kind::RopeDrops ||
               s.kind == Kind::Skimming || s.kind == Kind::HealthCure || s.kind == Kind::SheepGate;
    }

    inline std::optional<uint32_t> selectionRaw(const Spec& s, int selected)
    {
        if (!combo(s) || selected < 0)
            return std::nullopt;
        // Native type 7 applies selected-1 in BYTE arithmetic (4514B0).
        if (s.kind == Kind::SkipWalking)
            return selected < 3 ? std::optional<uint32_t>{static_cast<uint8_t>(selected - 1)}
                                : std::nullopt;
        if (s.kind == Kind::HealthCure)
            return selected < 4 ? std::optional<uint32_t>{static_cast<uint8_t>(selected - 1)}
                                : std::nullopt;
        // Native type 8 applies selected+1; Sheep Heaven carries bit combinations 1..7.
        if (s.kind == Kind::SheepGate)
            return selected < 7 ? std::optional<uint32_t>{static_cast<uint32_t>(selected + 1)}
                                : std::nullopt;
        return valid(s, selected) ? std::optional<uint32_t>{static_cast<uint32_t>(selected)}
                                  : std::nullopt;
    }

    inline std::optional<unsigned> selectionIndex(const Spec& s, uint32_t raw)
    {
        if (!combo(s) || !valid(s, raw))
            return std::nullopt;
        if (s.kind == Kind::SkipWalking || s.kind == Kind::HealthCure)
            return static_cast<uint8_t>(raw + 1);
        return s.kind == Kind::SheepGate ? raw - 1 : raw;
    }

    inline std::optional<uint32_t> parse(const Spec& s, const std::string& text)
    {
        if (!numeric(s) || text.empty() || text.size() > 63)
            return std::nullopt;
        std::istringstream input(text);
        input.imbue(std::locale::classic());
        long double value = 0;
        input >> std::noskipws >> value;
        if (input.fail() || !input.eof() || !std::isfinite(value))
            return std::nullopt;
        // Native 4546D0/4555F0: round fixed point with floor(x*65536+0.5).
        const long double raw = fixed(s) ? std::floor(value * 65536.0L + 0.5L) : value;
        if (raw < s.minimum || raw > s.maximum || std::floor(raw) != raw)
            return std::nullopt;
        if (s.kind == Kind::Signed)
            return static_cast<uint16_t>(static_cast<int16_t>(raw));
        if (s.kind == Kind::SignedFixed)
            return static_cast<uint32_t>(static_cast<int32_t>(raw));
        return static_cast<uint32_t>(raw);
    }

    inline std::optional<std::string> argument(const Spec& s, uint32_t raw)
    {
        if (!valid(s, raw))
            return std::nullopt;
        if (s.kind == Kind::Toggle || s.kind == Kind::TriState)
            return raw == 128 ? "default" : raw ? "on" : "off";
        if (s.kind == Kind::BiasedToggle)
            return raw == 0 ? "on" : "off";
        if (s.kind == Kind::Phased)
        {
            const char* values[]{"off", "worms", "worms+weapons", "worms+weapons+damage"};
            return values[raw];
        }
        if (s.kind == Kind::SkipWalking)
            return raw == 255 ? "disabled" : raw == 0 ? "possible" : "facilitated";
        if (s.kind == Kind::Roofing)
        {
            const char* values[]{"allow", "above", "everywhere"};
            return values[raw];
        }
        if (s.kind == Kind::GravityType)
        {
            const char* values[]{"unmodified", "standard", "blackholeconstant", "blackholelinear"};
            return values[raw];
        }
        if (s.kind == Kind::RopeDrops)
        {
            const char* values[]{"disabled", "ropeonly", "ropeorjump"};
            return values[raw];
        }
        if (s.kind == Kind::Skimming)
        {
            const char* values[]{"losecontrol", "keepcontrol", "keepcontrolandrope"};
            return values[raw];
        }
        if (s.kind == Kind::HealthCure)
        {
            const char* values[]{"dontcure", "collectingworm", "allwormsinteam", "allalliedworms"};
            return values[static_cast<uint8_t>(raw + 1)];
        }
        if (s.kind == Kind::SheepGate)
        {
            const char* values[]{"explode", "fuse", "explode+fuse", "odds", "explode+odds",
                "fuse+odds", "explode+fuse+odds"};
            return values[raw - 1];
        }
        if (s.kind == Kind::Signed)
            return std::to_string(static_cast<int16_t>(raw));
        if (!fixed(s))
            return std::to_string(raw);
        // Exact binary fraction -> finite decimal; 16 decimal places preserve all 16.16 bits.
        std::ostringstream output;
        output.imbue(std::locale::classic());
        output << std::fixed << std::setprecision(16)
               << static_cast<double>(signedValue(s, raw)) / 65536.0;
        std::string text = output.str();
        while (text.back() == '0')
            text.pop_back();
        if (text.back() == '.')
            text.pop_back();
        return text;
    }

    inline std::optional<std::string> command(const Spec& s, uint32_t raw)
    {
        auto value = argument(s, raw);
        if (!value)
            return std::nullopt;
        return "!" + std::string(s.name) + " " + *value;
    }

    inline std::optional<uint32_t> cycle(const Spec& s, uint32_t raw)
    {
        if (!valid(s, raw))
            return std::nullopt;
        if (s.kind == Kind::Toggle)
            return 1 - raw;
        if (s.kind == Kind::BiasedToggle)
            return raw == 255 ? 0 : 255;
        if (s.kind == Kind::TriState)
            return raw == 0 ? 1 : raw == 1 ? 128 : 0;
        return std::nullopt;
    }
}
