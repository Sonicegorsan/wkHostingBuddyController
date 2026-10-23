#pragma once
#include <optional>
#include <string>
#include <algorithm>

namespace SchemePath
{
    // Native picker can enter subdirectories below its fixed source root.
    inline std::optional<std::string> relative(const std::string& name)
    {
        if (name.empty() || name.size() > 240 || name.front() == '/' || name.front() == '\\' ||
            name.find(':') != std::string::npos)
            return std::nullopt;
        for (unsigned char c : name)
            if (c < 32 || c == '<' || c == '>' || c == '"' || c == '|' || c == '?' || c == '*')
                return std::nullopt;
        std::string out = name;
        std::replace(out.begin(), out.end(), '/', '\\');
        size_t first = 0;
        while (first < out.size())
        {
            const auto end = out.find('\\', first),
                       length = (end == std::string::npos ? out.size() : end) - first;
            const auto part = out.substr(first, length);
            if (part.empty() || part == "." || part == ".." || part.back() == '.' ||
                part.back() == ' ')
                return std::nullopt;
            if (end == std::string::npos)
                break;
            first = end + 1;
        }
        if (out.back() == '\\' || out.size() < 5)
            return std::nullopt;
        auto ext = out.substr(out.size() - 4);
        for (auto& c : ext)
            if (c >= 'A' && c <= 'Z')
                c += 32;
        if (ext != ".wsc")
            return std::nullopt;
        return out;
    }
}
