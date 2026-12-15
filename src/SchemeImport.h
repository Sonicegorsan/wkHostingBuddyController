#pragma once
#include "CommandQueue.h"
#include "SchemeDefaults.h"
#include "MenuPolicy.h"
#include "WeaponSpecs.h"
#include "WeaponStarPolicy.h"
#include "ExtendedPolicy.h"
#include <cstring>
#include <set>

namespace SchemeImport
{
    constexpr uint32_t base = 0x48dae0, extended = 0x48dc04;
    constexpr size_t payloadSize = 402;
    using Bytes = std::array<uint8_t, payloadSize>;

    // Match setup rewrites team-weapon delay/crate fields in the shared buffer.
    // Retain the lobby state until a server settings packet replaces it.
    class RoundBaseline
    {
        std::optional<Bytes> lobby;

      public:
        void entering(const Bytes& current)
        {
            if (!lobby)
                lobby = current;
        }

        const uint8_t* confirmed(const uint8_t* current) const
        {
            return lobby ? lobby->data() : current;
        }

        void reset()
        {
            lobby.reset();
        }
    };

    struct Parsed
    {
        Bytes bytes{};
        unsigned version = 0;
        std::string error;

        explicit operator bool() const
        {
            return error.empty() && version != 0;
        }
    };

    inline uint32_t read(const uint8_t* bytes, unsigned offset, unsigned width = 1)
    {
        uint32_t value = 0;
        if (width > sizeof(value) || offset > payloadSize - width)
            return 0;
        memcpy(&value, bytes + offset, width);
        return value;
    }

    inline uint32_t read(const Bytes& b, unsigned offset, unsigned width = 1)
    {
        return read(b.data(), offset, width);
    }

    inline Parsed parse(const std::vector<uint8_t>& file)
    {
        Parsed out;
        if (file.size() < 5 || memcmp(file.data(), "SCHM", 4))
        {
            out.error = "Invalid SCHM header";
            return out;
        }
        out.version = file[4];
        if (out.version < 1 || out.version > 3)
        {
            out.error = "Unsupported WSC version";
            return out;
        }
        if ((out.version == 1 && file.size() != 221) || (out.version == 2 && file.size() != 297) ||
            (out.version == 3 && (file.size() < 297 || file.size() > 407)))
        {
            out.error = "Truncated or oversized WSC payload";
            return out;
        }
        // V1's absent 19 superweapon entries are zero (OpenWA legacy loader).
        // V1/V2 and shortened V3 use exact native ROM extended defaults.
        std::copy(extendedDefaults.begin(), extendedDefaults.end(), out.bytes.begin() + 292);
        std::copy(file.begin() + 5, file.end(), out.bytes.begin());
        if (read(out.bytes, 292, 4) != 0)
        {
            out.error = "Unsupported extended-data version";
            return out;
        }
        return out;
    }

    inline uint32_t normalize(uint32_t address, uint32_t raw)
    {
        // Semantically equivalent encodings, not a mutation of the incoming scheme.
        for (const auto& w : WeaponPolicy::specs)
        {
            if (address == w.scheme)
                return raw > 9 ? 10 : raw;
            if (address == w.scheme + 1 && std::string(w.name) == "jet pack")
                return WeaponStarPolicy::fuelWire(WeaponStarPolicy::fuelDisplay(raw));
        }
        if (address == 0x48daf1 && raw < 256)
        {
            const int mode = MenuPolicy::objectMode(raw), index = MenuPolicy::objectIndex(raw);
            return mode ? MenuPolicy::objectByte(mode, index) : 0;
        }
        return raw;
    }

    inline bool changedOutside(
        const Bytes& sent, const uint8_t* received, const CommandQueue::Request& pending)
    {
        for (unsigned i = 0; i < sent.size(); ++i)
        {
            const auto address = base + i;
            if (address >= pending.address && address < pending.address + pending.width)
                continue;
            if (normalize(address, sent[i]) != normalize(address, received[i]))
                return true;
        }
        return false;
    }

    struct Plan
    {
        std::vector<CommandQueue::Request> changes;
        std::vector<std::string> limitations;
        unsigned compared = 0;
    };

    inline Plan withRefusals(Plan plan, const std::vector<CommandQueue::Request>& refused)
    {
        for (const auto& r : refused)
        {
            const auto found = std::find_if(plan.changes.begin(), plan.changes.end(),
                [&](const auto& c) { return c.sameField(r) && c.wanted == r.wanted; });
            if (found != plan.changes.end())
            {
                plan.limitations.push_back(found->name + ": raw " + std::to_string(found->wanted) +
                                           " rejected by HB as not adjustable");
                plan.changes.erase(found);
            }
        }
        return plan;
    }

    inline Plan diff(const Bytes& target, const Bytes& confirmed, bool includeEqual = false)
    {
        Plan plan;
        std::array<bool, payloadSize> mapped{};
        auto add = [&](std::string name, unsigned address, unsigned width, uint32_t wanted,
                       std::optional<std::string> command) {
            if (address < base || address - base + width > payloadSize)
            {
                plan.limitations.push_back(name + ": mapping outside scheme payload");
                return;
            }
            const auto off = address - base;
            for (unsigned i = 0; i < width; ++i)
                mapped[off + i] = true;
            ++plan.compared;
            wanted = normalize(address, wanted);
            const auto before = normalize(address, read(confirmed, off, width));
            if (wanted == before && !includeEqual)
                return;
            if (!command)
            {
                if (wanted != before)
                    plan.limitations.push_back(name + ": raw " + std::to_string(wanted) +
                                               " has no verified exact HB command");
                return;
            }
            plan.changes.push_back({std::move(name), *command, address, wanted, width});
        };
        // Apply team-selection and superweapon flags before individual weapons.
        // Each command is rechecked against the received scheme before sending.
        for (const auto pair :
            {std::pair<unsigned, const char*>{0x48db02, "teamweapons"}, {0x48db03, "superweapons"}})
        {
            const auto raw = read(target, pair.first - base);
            add(pair.second, pair.first, 1, raw,
                raw <= 1 ? std::optional<std::string>{std::string("!") + pair.second +
                                                      (raw ? " on" : " off")}
                         : std::nullopt);
        }
        for (const auto& s : MenuPolicy::specs)
        {
            if (s.rule == MenuPolicy::R::NoCratesToggle)
                continue;
            auto raw = read(target, s.scheme - base);
            int desired = static_cast<int>(raw);
            if (s.rule == MenuPolicy::R::Objects)
                desired = normalize(s.scheme, raw);
            if (s.rule == MenuPolicy::R::Common)
                desired = MenuPolicy::displayed(s, raw);
            auto cmd = MenuPolicy::command(s, desired);
            if (s.scheme == 0x48dc18 && raw == 255)
                cmd = "!nocrates 255";
            add(s.name, s.scheme, 1, raw, cmd);
        }
        for (const auto& u : WeaponStarPolicy::upgrades)
        {
            auto raw = read(target, u.scheme - base);
            add(u.name, u.scheme, 1, raw,
                raw <= 1
                    ? std::optional<std::string>{std::string("!") + u.name + (raw ? " on" : " off")}
                    : std::nullopt);
        }
        constexpr std::pair<unsigned, const char*> cheats[]{{0x48daf9, "blood"},
            {0x48dafb, "sheepheaven"}, {0x48dafc, "godmode"}, {0x48dafd, "indland"}};
        for (auto c : cheats)
        {
            auto raw = read(target, c.first - base);
            add(c.second, c.first, 1, raw,
                raw <= 1 ? std::optional<std::string>{std::string("!") + c.second +
                                                      (raw ? " on" : " off")}
                         : std::nullopt);
        }
        for (const auto& w : WeaponPolicy::specs)
            for (int tab = 0; tab < 4; ++tab)
            {
                const auto address = w.scheme + tab, raw = read(target, address - base);
                auto wanted = normalize(address, raw);
                auto cmd = WeaponPolicy::command(w.name, tab, wanted);
                if (!WeaponPolicy::nativeGridAdjustable(w, tab))
                    cmd = std::nullopt;
                if (w.scheme == 0x48dba0 && tab == 1)
                    cmd = WeaponStarPolicy::fuelCommand(WeaponStarPolicy::fuelDisplay(raw));
                add(std::string(w.name) + " " + WeaponPolicy::verbs[tab], address, 1, wanted, cmd);
            }
        for (const auto& s : ExtendedPolicy::specs)
        {
            const auto address = extended + s.offset, raw = read(target, address - base, s.width);
            add(s.name, address, s.width, raw, ExtendedPolicy::command(s, raw));
        }
        // Header data version must be zero; bounty byte is unused by the game.
        for (unsigned i = 292; i < 296; ++i)
            mapped[i] = true;
        for (unsigned i = 0; i < payloadSize; ++i)
            if (!mapped[i] && target[i] != confirmed[i])
                plan.limitations.push_back("Unmapped payload byte " + std::to_string(i) + ": " +
                                           std::to_string(confirmed[i]) + " -> " +
                                           std::to_string(target[i]));
        // Follow the WSC layout: settings, weapon flags, each weapon's four
        // values, then extended options. Group flags still precede weapons.
        std::stable_sort(plan.changes.begin(), plan.changes.end(),
            [](const auto& a, const auto& b) { return a.address < b.address; });
        return plan;
    }
}
