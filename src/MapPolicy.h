#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <charconv>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>

namespace MapPolicy
{
    enum class Kind
    {
        Random,
        Style,
        Texture,
        Water,
        Border,
        Type,
        Objects,
        Bridges,
        Holes,
        ReseedObject,
        ReseedHole
    };

    struct State
    {
        unsigned kind = 0, landSeed = 0, objectSeed = 0, cavern = 0, subtype = 0, texture = 0;
        int variant = 0;
        unsigned water = 0, border = 1, objects = 0, bridges = 0, holes = 18, palette = 0,
                 height = 696;
    };

    // A request-only marker. Received files store an ordinary percentage; native
    // 4EF110 chooses the first percentage yielding 11..14 pixels of water.
    constexpr int waterDrops = 101;

    inline std::optional<unsigned> dropPercent(const State& s)
    {
        const auto height = s.kind == 3 ? s.height : 696u;
        if (!height || height > 32768)
            return {};
        for (unsigned n = 1; n <= 100; ++n)
        {
            const auto pixels = height * n / 100;
            if (pixels >= 11 && pixels <= 14)
                return n;
        }
        return {};
    }

    inline bool drops(const State& s)
    {
        const auto height = s.kind == 3 ? s.height : 696u;
        return height && height <= 32768 && s.water <= 100 && height * s.water / 100 >= 11 &&
               height * s.water / 100 <= 14;
    }

    constexpr std::array<const char*, 8> styles{{"island", "two islands", "low island",
        "joined islands", "cavern", "twin tunnel", "lake cavern", "tunnel"}};
    constexpr std::array<const char*, 29> textures{
        {"Beach (Retro)", "Desert (Retro)", "Farm (Retro)", "Forest (Retro)", "Hell (Retro)", "Art",
            "Cheese", "Construction", "Desert", "Dungeon", "Easter", "Forest", "Fruit", "Gulf",
            "Hell", "Hospital", "Jungle", "Manhattan", "Medieval", "Music", "Pirate", "Snow",
            "Space", "Sports", "Tentacle", "Time", "Tools", "Tribal", "Urban"}};

    struct Request
    {
        Kind kind;
        int desired;
        std::string command, ack;
        bool prefix = false;
        std::optional<unsigned> landSeed, placementSeed;
    };

    inline int textureFrame(const State& s)
    {
        return s.texture + (s.kind == 3 && ((s.variant == 0 && s.texture >= 26) ||
                                               (s.variant == -1 && s.texture == 26))
                                   ? 1
                                   : 0);
    }

    inline int textureIndex(int frame, const State& s)
    {
        if (s.kind == 3 && frame == 26)
            return -1; // Native special texture variant: no verified HB command.
        return frame - (s.kind == 3 && frame > 26 ? 1 : 0);
    }

    inline bool available(Kind k, const State& s)
    {
        switch (k)
        {
        case Kind::Random:
            return true;
        case Kind::Style:
            return s.kind >= 1 && s.kind <= 3;
        case Kind::Objects:
        case Kind::Bridges:
        case Kind::ReseedObject:
            return s.kind == 2;
        case Kind::Holes:
        case Kind::ReseedHole:
            return s.kind == 3 && s.palette <= 97;
        case Kind::Type:
            return s.kind == 3;
        default:
            return s.kind >= 1 && s.kind <= 3;
        }
    }

    inline std::optional<Request> request(Kind k, int value, const State& s)
    {
        if (!available(k, s))
            return std::nullopt;
        Request r{k, value, {}, {}, false};
        const auto n = std::to_string(value);
        switch (k)
        {
        case Kind::Random:
            r.command = "!map";
            break;
        case Kind::Style:
            if (value < 0 || value >= 8)
                return std::nullopt;
            r.command = std::string("!style ") + styles[value];
            r.ack = std::string("Map style will be ") + styles[value] + " for the next map loaded.";
            break;
        case Kind::Texture:
            if (value < 0 || value >= static_cast<int>(textures.size()))
                return std::nullopt;
            r.command = std::string("!texture ") + textures[value];
            r.ack =
                std::string("Map texture will be ") + textures[value] + " for the next map loaded.";
            break;
        case Kind::Water:
            if (value == waterDrops)
            {
                if (!dropPercent(s))
                    return std::nullopt;
                r.command = "!water drop";
                r.ack = "Initial water level will enable water drops for the next map loaded.";
                break;
            }
            if (value < 0 || value > 100)
                return std::nullopt;
            r.command = "!water " + n;
            r.ack = "Initial water level will be " + n + "% for the next map loaded.";
            break;
        case Kind::Border:
            if (value != 0 && value != 1)
                return std::nullopt;
            // Native checked frame 1 means NO border. Verified by HB reload + metadata.
            r.command = value ? "!border no" : "!border yes";
            r.ack = std::string("Borders will be ") + (value ? "disabled" : "enabled") +
                    " for the next map loaded.";
            break;
        case Kind::Type:
            if (value != 0 && value != 1)
                return std::nullopt;
            r.command = value ? "!type cavern" : "!type island";
            r.ack = std::string("Map type will be ") + (value ? "cavern" : "island") +
                    " for the next map loaded.";
            break;
        case Kind::Objects:
        case Kind::Bridges:
            if (value < 0 || value > 100)
                return std::nullopt;
            r.command = std::string(k == Kind::Objects ? "!objects " : "!bridges ") + n;
            r.ack = std::string(k == Kind::Objects ? "Map object density will be "
                                                   : "Map bridge density will be ") +
                    n + "% for the next random map generated.";
            break;
        case Kind::Holes:
            if (value < 0 || value > 255)
                return std::nullopt;
            r.command = "!holes " + n;
            r.ack = "Hole count will be " + n + " for the next PNG map loaded.";
            break;
        case Kind::ReseedObject:
        case Kind::ReseedHole:
            r.command = k == Kind::ReseedObject ? "!seed object random" : "!seed hole random";
            r.ack = k == Kind::ReseedObject ? "The object seed will be set to "
                                            : "The hole seed will be set to ";
            r.prefix = true;
            break;
        }
        return r;
    }

    inline bool matches(const Request& r, const State& s)
    {
        if (!available(r.kind, s))
            return false;
        if (r.landSeed && s.landSeed != *r.landSeed)
            return false;
        if (r.placementSeed &&
            (r.kind == Kind::ReseedObject ? s.objectSeed : s.landSeed) != *r.placementSeed)
            return false;
        const auto n = static_cast<unsigned>(r.desired);
        switch (r.kind)
        {
        case Kind::Style:
            return s.kind == 2 && s.cavern == n / 4 && s.subtype == n % 4;
        case Kind::Texture:
            return s.texture == n;
        case Kind::Water:
            return r.desired == waterDrops ? drops(s) : s.water == n;
        case Kind::Border:
            return s.border == n;
        case Kind::Type:
            return s.cavern == n;
        case Kind::Objects:
            return s.objects == n;
        case Kind::Bridges:
            return s.bridges == n;
        case Kind::Holes:
            return s.holes == n;
        default:
            return true;
        }
    }

    inline bool settingReply(const Request& r, std::string_view text)
    {
        if (r.kind == Kind::Water && r.desired == waterDrops)
        {
            // Match water-drop announcements, not ordinary percentage replies.
            // The setting reply is not completion: the received map must also
            // contain the native drop water level.
            constexpr std::string_view first = "Initial water level will ",
                                       last = " for the next map loaded.";
            return text.size() > first.size() + last.size() &&
                   text.substr(0, first.size()) == first &&
                   text.substr(text.size() - last.size()) == last &&
                   text.find("water drop") != std::string_view::npos;
        }
        return (!r.prefix && text == r.ack) || (r.prefix && text.substr(0, r.ack.size()) == r.ack);
    }

    // Native density controls advance an image frame; the file preserves exact %.
    inline std::optional<int> densityStep(int percent, unsigned frames, int direction, bool wrap)
    {
        if (percent < 0 || percent > 100 || frames < 2 || frames > 256 || !direction)
            return std::nullopt;
        int frame = (percent * static_cast<int>(frames - 1) + 50) / 100 + (direction > 0 ? 1 : -1);
        if (wrap)
        {
            if (frame < 0)
                frame = frames - 1;
            if (frame >= static_cast<int>(frames))
                frame = 0;
        }
        else
            frame = std::clamp(frame, 0, static_cast<int>(frames) - 1);
        return frame * 100 / static_cast<int>(frames - 1);
    }
}
