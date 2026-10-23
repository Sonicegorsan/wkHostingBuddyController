#pragma once
#include "Hooks.h"
#include "Config.h"
#include "Translation.h"
#include "EmbeddedText.h"
#include <fstream>
#include <cstring>
#include <string>

namespace NativeText
{
    inline std::string get(unsigned id)
    {
        if (id >= 0x600)
            return {};
        const char* text = nullptr;
        // 4A39F0: game-selected override, base language, then builtin key table.
        for (unsigned rva : {0x3a0ee0u, 0x3a0edcu})
        {
            auto language = *reinterpret_cast<BYTE**>(Hooks::address(rva));
            if (!language)
                continue;
            const auto offsets = *reinterpret_cast<unsigned**>(language + 8);
            if (offsets && offsets[id])
            {
                text = *reinterpret_cast<const char**>(language + 4) + offsets[id];
                break;
            }
        }
        if (!text)
            text = *reinterpret_cast<const char**>(Hooks::address(0x297708) + id * 4);
        return text && strnlen(text, 1025) <= 1024 ? text : "";
    }

    inline std::string privateGame(bool compact = false)
    {
        // 4CA531/4CA53A: the runtime language switch loads 592F00 and assigns
        // its selected LanguageName to the CString at 88E448, also used at startup.
        const auto selected = *reinterpret_cast<const char**>(Hooks::address(0x48e448));
        const std::string language = selected && strnlen(selected, 81) <= 80 ? selected : "English";
        std::ifstream input(Config::dir + "\\wkHostingBuddyController.lang.ini", std::ios::binary);
        std::string bytes(65537, 0);
        input.read(bytes.data(), bytes.size());
        bytes.resize(input.gcount());
        const auto bundled = Translation::parse(EmbeddedText::languages);
        return Translation::privateGame(
            Translation::withOverrides(bundled, Translation::parse(bytes)), language, compact);
    }
}
