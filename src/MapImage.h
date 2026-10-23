#pragma once
#include <vector>
#include <optional>
#include <cstring>
#include <cstdint>

namespace MapImage
{
    // The received transport prefix and waLV settings are not PNG image pixels.
    // Retain every other chunk (including palette/transparency/unknown chunks),
    // in order and byte for byte: a changed image must use the native decoder.
    inline std::optional<std::vector<unsigned char>> identity(
        const std::vector<unsigned char>& file)
    {
        const unsigned char signature[]{3, 0, 0, 0, 137, 80, 78, 71, 13, 10, 26, 10};
        if (file.size() < 45 || file.size() > 64 * 1024 * 1024 ||
            std::memcmp(file.data(), signature, 12))
            return {};
        std::vector<unsigned char> result;
        bool header = false, data = false;
        for (size_t at = 12; at + 12 <= file.size();)
        {
            uint32_t n = uint32_t(file[at]) << 24 | uint32_t(file[at + 1]) << 16 |
                         uint32_t(file[at + 2]) << 8 | file[at + 3];
            if (n > file.size() - at - 12)
                return {};
            const auto type = file.data() + at + 4;
            if (at == 12)
            {
                if (n != 13 || std::memcmp(type, "IHDR", 4))
                    return {};
                header = true;
            }
            if (!std::memcmp(type, "IDAT", 4))
                data = true;
            if (std::memcmp(type, "waLV", 4))
                result.insert(result.end(), file.begin() + at, file.begin() + at + n + 12);
            if (!std::memcmp(type, "IEND", 4))
            {
                if (n || at + 12 != file.size() || !header || !data)
                    return {};
                return result;
            }
            at += n + 12;
        }
        return {};
    }
}
