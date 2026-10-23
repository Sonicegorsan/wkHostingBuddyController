#pragma once

class TeardownGuard
{
    bool& active;
    bool entered;

  public:
    explicit TeardownGuard(bool& flag) : active(flag), entered(!flag)
    {
        if (entered)
            active = true;
    }

    ~TeardownGuard()
    {
        if (entered)
            active = false;
    }

    explicit operator bool() const
    {
        return entered;
    }

    TeardownGuard(const TeardownGuard&) = delete;
    TeardownGuard& operator=(const TeardownGuard&) = delete;
};
