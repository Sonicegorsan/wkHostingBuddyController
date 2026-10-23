#include "Ownership.h"
#include <cstring>

namespace Ownership
{
    Verdict welcome(std::string_view envelope, std::string_view nickname)
    {
        if (nickname.empty() || nickname.size() > 16)
            return Verdict::Unknown;
        const std::string owner =
            "SYS::ALL:Welcome to your game, " + std::string(nickname) +
            ". Feel free to adjust the game's settings - type !help for a list of commands.";
        if (envelope == owner)
            return Verdict::Creator;
        constexpr std::string_view prefix = "SYS::ALL:Welcome to ";
        const std::string suffix = "'s game, " + std::string(nickname) + ".";
        if (envelope.size() > prefix.size() + suffix.size() &&
            envelope.substr(0, prefix.size()) == prefix &&
            envelope.substr(envelope.size() - suffix.size()) == suffix &&
            envelope.size() - prefix.size() - suffix.size() <= 16)
            return Verdict::Guest;
        return Verdict::Unknown;
    }

    std::string_view serverChat(const unsigned short* packet, unsigned size)
    {
        // ServiceMessages receives the frame without its four-byte transport header:
        // WORD command, then a NUL-terminated envelope. Local display calls bypass it.
        if (!packet || size < 3 || size > 4096 || *packet != 0)
            return {};
        const auto text = reinterpret_cast<const char*>(packet) + 2;
        const auto end = static_cast<const char*>(memchr(text, 0, size - 2));
        if (!end)
            return {};
        // No hidden second envelope/trailing nonzero bytes.
        for (auto p = end + 1; p < text + size - 2; ++p)
            if (*p)
                return {};
        return {text, static_cast<std::size_t>(end - text)};
    }

    void Gate::start(const Session& session, std::uint64_t now)
    {
        session_ = session;
        started_ = now;
        verdict_ = Verdict::Unknown;
        observing_ = session.instance && !session.gameId.empty() && !session.nickname.empty() &&
                     session.slot > 0 && session.slot < 13;
    }

    void Gate::reset()
    {
        session_ = {};
        started_ = 0;
        verdict_ = Verdict::Unknown;
        observing_ = false;
    }

    void Gate::invalidate()
    {
        verdict_ = Verdict::Unknown;
        observing_ = false;
    }

    bool Gate::matches(const Session& session) const
    {
        return session_.instance && session_ == session;
    }

    bool Gate::canControl(const Session& session) const
    {
        return matches(session) && verdict_ == Verdict::Creator;
    }

    bool Gate::resumeRound(const Session& session, bool nativeReturning, bool connected)
    {
        if (!nativeReturning || !connected || verdict_ != Verdict::Creator || !session.instance)
            return false;
        auto prior = session_;
        prior.instance = session.instance;
        if (!(prior == session))
            return false;
        session_ = session;
        observing_ = false;
        return true;
    }

    bool Gate::observe(const Session& session, std::string_view envelope, std::uint64_t now)
    {
        if (!matches(session))
        {
            invalidate();
            return false;
        }
        const auto result = detector_(envelope, session.nickname);
        // A contrary server assertion revokes a previous grant, even after the window.
        if (result == Verdict::Guest)
        {
            const bool changed = verdict_ != result;
            verdict_ = result;
            observing_ = false;
            return changed;
        }
        if (!observing_ || now < started_ || now - started_ > 10000)
        {
            observing_ = false;
            return false;
        }
        if (result != Verdict::Creator)
            return false;
        verdict_ = result;
        observing_ = false;
        return true;
    }
}
