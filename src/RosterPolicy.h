#pragma once
#include <array>
#include <optional>
#include <string>
#include <cstdint>
#include <string_view>

namespace RosterPolicy
{
    struct Player
    {
        bool present = false;
        std::string nickname;
        bool ready = false;
        bool synchronized = false;
    };

    struct Team
    {
        bool present = false;
        std::string name;
        unsigned owner = 0;
    };

    struct State
    {
        unsigned local = 13;
        std::array<Player, 13> players;
        std::array<Team, 6> teams;
    };
    enum class Kind
    {
        Kick,
        Remove,
        Start,
        Stop,
        Again
    };

    inline unsigned rowFrame(unsigned ready, bool end, bool synchronized)
    {
        return end && !synchronized ? 9 : ready;
    }

    inline bool lampVisible(bool end, bool synchronized, unsigned nativeImage)
    {
        return !end || (synchronized && nativeImage != 9);
    }

    inline bool allSynchronized(const State& s)
    {
        for (const auto& p : s.players)
            if (p.present && !p.synchronized)
                return false;
        return true;
    }

    inline bool startQueued(std::string_view message)
    {
        return message ==
               "SYS::ALL:Not all players have lit up. The game will start once every player lights up, use !stop or turn your light off to cancel.";
    }

    struct Action
    {
        Kind kind;
        unsigned slot;
        std::string identity, command;
        unsigned owner = 0;
    };

    inline bool nameValid(const std::string& s)
    {
        // W:A's native glyph bytes are opaque, not UTF-8/CP1251. Keep all high bytes.
        if (s.empty() || s.size() > 16)
            return false;
        // Alternative clients can supply bytes the nickname edit refuses. Reserved
        // glyphs/DEL/inline controls are not a reason to reject an existing identity.
        // NUL cannot be embedded in native C strings; CR/LF split a text command.
        for (unsigned char c : s)
            if (c == 0 || c == '\r' || c == '\n')
                return false;
        return true;
    }

    inline bool host(const State& s, unsigned slot, bool creator)
    {
        return creator && s.local > 0 && s.local < 13 && slot == 0 && s.players[0].present &&
               nameValid(s.players[0].nickname);
    }

    inline std::optional<Action> kick(const State& s, unsigned slot, bool creator)
    {
        if (!creator || slot == 0 || slot >= 13 || slot == s.local || !s.players[slot].present ||
            !nameValid(s.players[slot].nickname))
            return {};
        // Full byte-exact nickname; never a clipped UI caption or guessed row number.
        return Action{
            Kind::Kick, slot, s.players[slot].nickname, "!kick " + s.players[slot].nickname};
    }
    enum class RemovalRoute
    {
        Unavailable,
        NativeOwn,
        BotOther
    };

    inline RemovalRoute removalRoute(const State& s, unsigned slot, bool creator)
    {
        if (slot >= 6 || !s.teams[slot].present)
            return RemovalRoute::Unavailable;
        if (s.local > 0 && s.local < 13 && s.teams[slot].owner == s.local)
            return RemovalRoute::NativeOwn;
        return creator ? RemovalRoute::BotOther : RemovalRoute::Unavailable;
    }

    inline bool unlightOwnRemoval(const State& s, unsigned slot)
    {
        return removalRoute(s, slot, false) == RemovalRoute::NativeOwn && s.players[s.local].ready;
    }

    inline std::optional<Action> remove(const State& s, unsigned slot, bool creator)
    {
        if (removalRoute(s, slot, creator) != RemovalRoute::BotOther)
            return {};
        unsigned number = 0;
        for (unsigned i = 0; i <= slot; ++i)
            number += s.teams[i].present;
        return Action{Kind::Remove, slot, s.teams[slot].name, "!remove " + std::to_string(number),
            s.teams[slot].owner};
    }

    inline std::optional<Action> start(const State& s, bool creator)
    {
        if (!host(s, 0, creator))
            return {};
        return Action{Kind::Start, 0, s.players[0].nickname, "!start"};
    }

    inline std::optional<Action> toggleStart(const State& s, bool creator)
    {
        auto action = start(s, creator);
        if (action && s.players[0].ready)
        {
            action->kind = Kind::Stop;
            action->command = "!stop";
        }
        return action;
    }

    inline std::optional<Action> again(const State& s, bool creator, bool end)
    {
        if (!end || !host(s, 0, creator) || !allSynchronized(s))
            return {};
        return Action{Kind::Again, 0, s.players[0].nickname, "!again"};
    }

    inline bool targetUnchanged(const Action& a, const State& s)
    {
        if (a.kind == Kind::Remove)
            return a.slot < 6 && s.teams[a.slot].present && s.teams[a.slot].name == a.identity &&
                   s.teams[a.slot].owner == a.owner;
        return a.slot < 13 && s.players[a.slot].present && s.players[a.slot].nickname == a.identity;
    }

    inline bool confirmed(const Action& a, const State& s)
    {
        if (a.kind == Kind::Again)
            return false; // Requires native result-screen return packet, never a lamp ACK.
        // Confirm the bot's received lamp state, not a hover/prediction or actual game
        // start. Repeated !start can force readiness; a lit host lamp must send !stop.
        if (a.kind == Kind::Start || a.kind == Kind::Stop)
            return targetUnchanged(a, s) && s.players[0].ready == (a.kind == Kind::Start);
        return !targetUnchanged(a, s);
    }
}
