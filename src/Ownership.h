#pragma once
#include <cstdint>
#include <string>
#include <string_view>

namespace Ownership
{
    // The native factory writes CL with SETZ, leaving the high three bytes dirty.
    inline bool nativeReturning(unsigned argument)
    {
        return (argument & 0xff) != 0;
    }
    enum class Verdict
    {
        Unknown,
        Creator,
        Guest
    };

    struct Session
    {
        std::uintptr_t instance = 0;
        std::string gameId, nickname;
        unsigned slot = 0;
        std::string destination;
        unsigned port = 0;

        bool operator==(const Session& other) const
        {
            return instance == other.instance && gameId == other.gameId &&
                   nickname == other.nickname && slot == other.slot &&
                   destination == other.destination && port == other.port;
        }
    };

    // The replaceable evidence source. UI code consumes Gate::canControl only.
    using Detector = Verdict (*)(std::string_view envelope, std::string_view nickname);
    Verdict welcome(std::string_view envelope, std::string_view nickname);
    std::string_view serverChat(const unsigned short* packet, unsigned size);

    class Gate
    {
      public:
        explicit Gate(Detector detector = welcome) : detector_(detector) {}

        void start(const Session& session, std::uint64_t now);
        void reset();
        void invalidate();
        bool observe(const Session& session, std::string_view envelope, std::uint64_t now);
        bool canControl(const Session& session) const;
        bool matches(const Session& session) const;
        bool resumeRound(const Session& session, bool nativeReturning, bool connected);

        Verdict verdict() const
        {
            return verdict_;
        }

      private:
        Detector detector_;
        Session session_{};
        std::uint64_t started_ = 0;
        Verdict verdict_ = Verdict::Unknown;
        bool observing_ = false;
    };
}
