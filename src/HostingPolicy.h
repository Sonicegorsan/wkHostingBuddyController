#pragma once
#include "HostingSchemes.h"
#include <algorithm>
#include <optional>
#include <string>
#include <string_view>

namespace HostingPolicy
{
    inline unsigned dropdownRows(int bottom, int availableBottom, int lineHeight)
    {
        if (lineHeight <= 0)
            return 1;
        return static_cast<unsigned>(std::clamp((availableBottom - bottom - 4) / lineHeight, 1, 8));
    }

    inline std::optional<std::string> command(
        std::string_view scheme, std::string_view name, bool privateGame)
    {
        if (std::find(HostingSchemes::names.begin(), HostingSchemes::names.end(), scheme) ==
                HostingSchemes::names.end() ||
            name.size() > 64)
            return {};
        // Do not let a title terminate the quoted argument or add another IRC line.
        for (unsigned char ch : name)
            if (ch < 32 || ch == 127 || ch == '"' || ch == '\\')
                return {};
        // Native WormNet 474040 expands /hb into /msg HostingBuddy. No channel echo.
        std::string result = privateGame ? "/hb phost " : "/hb host ";
        result += scheme;
        if (!name.empty())
        {
            result += " \"";
            result += name;
            result += '"';
        }
        return result;
    }
}
