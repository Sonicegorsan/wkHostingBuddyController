#pragma once
#include <string>
#include <string_view>
#include <map>
#include <windows.h>
#include "GameCharset.h"

namespace Translation
{
    struct Entry
    {
        std::string text, compact;
    };

    inline std::string trim(std::string_view value)
    {
        const auto first = value.find_first_not_of(" \t\r");
        if (first == value.npos)
            return {};
        return std::string(value.substr(first, value.find_last_not_of(" \t\r") - first + 1));
    }

    inline std::string key(std::string value)
    {
        for (char& c : value)
            if (c >= 'A' && c <= 'Z')
                c += 32;
        return value;
    }

    using Catalog = std::map<std::string, Entry>;

    inline Catalog parse(std::string_view file)
    {
        Catalog result;
        if (file.size() > 65536)
            return result;
        if (file.substr(0, 3) == "\xef\xbb\xbf")
            file.remove_prefix(3);
        std::string section;
        while (!file.empty())
        {
            auto end = file.find('\n');
            auto line = trim(file.substr(0, end));
            if (end == file.npos)
                file = {};
            else
                file.remove_prefix(end + 1);
            if (line.empty() || line[0] == ';' || line[0] == '#')
                continue;
            if (line.front() == '[' && line.back() == ']')
            {
                section = key(trim(std::string_view(line).substr(1, line.size() - 2)));
                continue;
            }
            const auto equal = line.find('=');
            if (section.empty() || equal == line.npos)
                continue;
            auto name = key(trim(std::string_view(line).substr(0, equal))),
                 value = trim(std::string_view(line).substr(equal + 1));
            if (name == "privategame" && value.size() <= 240)
                result[section].text = value;
            else if (name == "privategamecompact" && value.size() <= 240)
                result[section].compact = value;
        }
        return result;
    }

    inline std::string encode(const Entry& entry)
    {
        if (entry.text.empty())
            return {};
        for (unsigned char c : entry.text)
            if (c < 32 || c == 127)
                return {};
        const int n = MultiByteToWideChar(
            CP_UTF8, MB_ERR_INVALID_CHARS, entry.text.data(), entry.text.size(), nullptr, 0);
        if (n <= 0)
            return {};
        std::wstring wide(n, 0);
        if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, entry.text.data(),
                entry.text.size(), wide.data(), n))
            return {};
        if (n > 240)
            return {};
        std::string result;
        result.reserve(n);
        for (wchar_t c : wide)
        {
            const auto byte = GameCharset::glyph(c);
            if (byte == 0x7f)
                return {};
            result.push_back(byte);
        }
        return result;
    }

    inline Catalog withOverrides(const Catalog& bundled, const Catalog& overrides)
    {
        Catalog result = bundled;
        for (const auto& [language, entry] : overrides)
        {
            if (!encode(entry).empty())
                result[language].text = entry.text;
            if (!encode({entry.compact}).empty())
                result[language].compact = entry.compact;
        }
        return result;
    }

    inline std::string privateGame(
        const Catalog& file, const std::string& language, bool compact = false)
    {
        for (auto name : {key(language), std::string("english")})
        {
            auto found = file.find(name);
            if (found != file.end())
            {
                if (compact && !found->second.compact.empty())
                    if (auto label = encode({found->second.compact}); !label.empty())
                        return label;
                if (auto label = encode(found->second); !label.empty())
                    return label;
            }
        }
        return compact ? "Private" : "Private game";
    }
}
