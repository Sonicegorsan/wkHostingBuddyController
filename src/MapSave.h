#pragma once
#include "MapPolicy.h"
#include <vector>
#include <cstring>

namespace MapSave
{
    inline const char* extension(unsigned kind)
    {
        return kind == 2 ? ".LEV" : kind == 1 ? ".BIT" : kind == 3 ? ".PNG" : nullptr;
    }

    inline bool component(std::string_view name)
    {
        if (name.empty() || name == "." || name == ".." || name.back() == '.' || name.back() == ' ')
            return false;
        for (unsigned char c : name)
            if (c < 32 || std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos)
                return false;
        auto stem = std::string(name.substr(0, name.find('.')));
        for (char& c : stem)
            if (c >= 'a' && c <= 'z')
                c -= 32;
        return stem != "CON" && stem != "PRN" && stem != "AUX" && stem != "NUL" &&
               !(stem.size() == 4 && (stem.substr(0, 3) == "COM" || stem.substr(0, 3) == "LPT") &&
                   stem[3] >= '1' && stem[3] <= '9');
    }

    inline std::optional<std::string> filename(std::string name, unsigned kind)
    {
        const auto ext = extension(kind);
        if (!ext)
            return {};
        while (!name.empty() && name.front() == ' ')
            name.erase(name.begin());
        while (!name.empty() && name.back() == ' ')
            name.pop_back();
        if (name.size() > 200 || !component(name))
            return {};
        if (name.size() >= 4)
        {
            auto suffix = name.substr(name.size() - 4);
            for (char& c : suffix)
                if (c >= 'a' && c <= 'z')
                    c -= 32;
            if (suffix == ".LEV" || suffix == ".BIT" || suffix == ".PNG" || suffix == ".CUS" ||
                suffix == ".IMG")
                name.resize(name.size() - 4);
        }
        if (!component(name))
            return {};
        return name + ext;
    }

    inline bool subdirectory(std::string_view path)
    {
        while (!path.empty())
        {
            const auto end = path.find('\\');
            const auto part = path.substr(0, end);
            if (!component(part))
                return false;
            if (end == std::string_view::npos)
                return true;
            path.remove_prefix(end + 1);
        }
        return true;
    }

    inline unsigned word(const std::vector<unsigned char>& b, size_t at)
    {
        return b[at] | unsigned(b[at + 1]) << 8 | unsigned(b[at + 2]) << 16 |
               unsigned(b[at + 3]) << 24;
    }

    inline std::optional<std::vector<unsigned char>> received(
        const std::vector<unsigned char>& b, const MapPolicy::State& s)
    {
        if (b.size() < 44 || b.size() > 64 * 1024 * 1024 || word(b, 0) != s.kind ||
            !extension(s.kind))
            return {};
        if (s.kind == 3)
        {
            const unsigned char signature[]{137, 80, 78, 71, 13, 10, 26, 10};
            if (std::memcmp(b.data() + 4, signature, 8) != 0)
                return {};
            // Require a complete PNG chunk stream through IEND, not a truncated file.
            size_t at = 12;
            bool header = false, end = false;
            while (at + 12 <= b.size())
            {
                const auto n = unsigned(b[at]) << 24 | unsigned(b[at + 1]) << 16 |
                               unsigned(b[at + 2]) << 8 | b[at + 3];
                if (n > b.size() - at - 12)
                    return {};
                if (at == 12)
                {
                    if (n != 13 || std::memcmp(b.data() + at + 4, "IHDR", 4))
                        return {};
                    header = true;
                }
                if (std::memcmp(b.data() + at + 4, "IEND", 4) == 0)
                {
                    if (n || at + 12 != b.size())
                        return {};
                    end = true;
                    break;
                }
                at += n + 12;
            }
            if (!header || !end)
                return {};
        }
        else
        {
            const unsigned expected[]{s.landSeed, s.objectSeed, s.cavern, s.subtype, s.border,
                s.objects, s.bridges, s.water};
            for (unsigned i = 0; i < 8; ++i)
                if (word(b, 4 + i * 4) != expected[i])
                    return {};
            const auto texture = word(b, 36);
            if ((texture & 0xffff) != s.texture || static_cast<short>(texture >> 16) != s.variant)
                return {};
            if (s.kind == 2)
            {
                // Generated maps: 4-byte type + 40-byte LEV header, optionally followed
                // by a one- or two-byte placement count.
                if (b.size() > 46)
                    return {};
                if (b.size() > 44 &&
                    (unsigned(b[44]) | (b.size() == 46 ? unsigned(b[45]) << 8 : 0)) != s.holes)
                    return {};
            }
        }
        // current.thm alone has the four-byte transport type prefix. Its remainder
        // is already the native SavedLevels format; preserve every byte/PNG chunk.
        return std::vector<unsigned char>(b.begin() + 4, b.end());
    }
}
