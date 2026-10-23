#pragma once
#include "SchemeImport.h"
#include "SchemePath.h"

namespace SchemeSave
{
    inline std::optional<std::string> filename(std::string name)
    {
        while (!name.empty() && name.front() == ' ')
            name.erase(name.begin());
        while (!name.empty() && name.back() == ' ')
            name.pop_back();
        if (name.empty() || name.find("{{") != std::string::npos)
            return {};
        auto lower = name;
        for (char& c : lower)
            if (c >= 'A' && c <= 'Z')
                c += 32;
        const bool extension = lower.size() >= 4 && lower.substr(lower.size() - 4) == ".wsc";
        // Brackets are legal filename characters. The UI's replace-on-input flag,
        // rather than a reserved spelling, distinguishes generated scheme captions.
        if (!extension)
            name += ".wsc";
        return SchemePath::relative(name);
    }

    inline std::vector<uint8_t> encode(const SchemeImport::Bytes& confirmed)
    {
        std::vector<uint8_t> file{'S', 'C', 'H', 'M', 3};
        file.insert(file.end(), confirmed.begin(), confirmed.end());
        return file;
    }
}
