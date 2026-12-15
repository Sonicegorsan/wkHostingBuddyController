#pragma once
#include <cstdint>
#include <optional>

class CommandPacing
{
    std::optional<uint64_t> last;

  public:
    bool ready(uint64_t now) const
    {
        return !last || (now >= *last && now - *last >= 500);
    }

    void sent(uint64_t now)
    {
        last = now;
    }
};
