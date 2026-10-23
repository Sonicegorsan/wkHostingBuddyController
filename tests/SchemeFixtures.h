#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

namespace SchemeFixtures
{
    struct Sample
    {
        const char* name;
        unsigned version;
        std::vector<uint8_t> file;
    };

    inline Sample make(
        const char* name, unsigned version, size_t length, uint8_t turnTime, uint8_t ammo)
    {
        Sample sample{name, version, std::vector<uint8_t>(length, 0)};
        auto& file = sample.file;
        std::memcpy(file.data(), "SCHM", 4);
        file[4] = static_cast<uint8_t>(version);
        // WSC bytes 0..4 are the file header; the payload starts at byte 5.
        file[5 + 17] = 1;
        file[5 + 21] = 100;
        file[5 + 22] = turnTime;
        file[5 + 23] = 15;
        file[5 + 24] = 2;
        file[5 + 0x24] = ammo;
        if (length == 407)
        {
            // Full V3 includes the extended block. Version 0 occupies bytes 297..300.
            file[301] = 1; // Constant wind.
            file[302] = 73;
            file[407 - 1] = 3; // A retained field outside the supported HB commands.
        }
        return sample;
    }

    inline std::array<Sample, 4> corpus()
    {
        return {make("legacy-v1", 1, 221, 30, 2), make("legacy-v2", 2, 297, 60, 3),
            make("short-v3", 3, 297, 90, 5), make("extended-v3", 3, 407, 255, 10)};
    }
}
