#pragma once
#include "MapPolicy.h"
#include <deque>
#include <vector>
#include <functional>

namespace MapQueue
{
    using namespace MapPolicy;
    enum class Phase
    {
        Idle,
        Setting,
        SeedQueued,
        Seed,
        Map,
        Clear
    };
    enum class Event
    {
        None,
        Sent,
        Confirmed,
        Rejected,
        Timeout,
        SendFailed,
        Incompatible,
        Cancelled
    };

    inline void project(State& s, const Request& r)
    {
        const auto n = static_cast<unsigned>(r.desired);
        switch (r.kind)
        {
        case Kind::Style:
            s.cavern = n / 4;
            s.subtype = n % 4;
            if (r.landSeed)
                s.landSeed = *r.landSeed;
            break;
        case Kind::Texture:
            s.texture = n;
            break;
        case Kind::Water:
            s.water = r.desired == waterDrops ? dropPercent(s).value_or(s.water) : n;
            break;
        case Kind::Border:
            s.border = n;
            break;
        case Kind::Type:
            s.cavern = n;
            break;
        case Kind::Objects:
            s.objects = n;
            break;
        case Kind::Bridges:
            s.bridges = n;
            break;
        case Kind::Holes:
            s.holes = n;
            break;
        case Kind::ReseedObject:
            if (r.placementSeed)
                s.objectSeed = *r.placementSeed;
            break;
        case Kind::ReseedHole:
            if (r.placementSeed)
                s.landSeed = *r.placementSeed;
            break;
        default:
            break;
        }
    }

    // No game memory or transport lives here. Setting ACKs only describe the bot's
    // next-map configuration; a whole received map must confirm the accumulated diff.
    class Queue
    {
      public:
        static constexpr uint64_t interval = 500, quiet = 300, timeout = 15000;
        using Send = std::function<bool(const std::string&)>;

        bool enqueue(Kind kind, int value, const State& confirmed, uint64_t now,
            std::optional<unsigned> seed = {}, std::optional<unsigned> placement = {})
        {
            if (draining_ || (kind == Kind::Random && busy()))
                return false;
            auto r = request(kind, value, inputState(confirmed));
            if (!r)
                return false;
            r->landSeed = seed;
            if (placement)
            {
                if (kind != Kind::ReseedObject && kind != Kind::ReseedHole)
                    return false;
                r->placementSeed = placement;
                r->command = std::string("!seed ") +
                             (kind == Kind::ReseedObject ? "object " : "hole ") +
                             std::to_string(*placement);
            }
            for (auto& pending : waiting_)
                if (pending.kind == kind)
                {
                    pending = *r;
                    lastInput_ = now;
                    return true;
                }
            if (waiting_.size() >= 16)
                return false;
            waiting_.push_back(*r);
            lastInput_ = now;
            return true;
        }

        bool busy() const
        {
            return phase_ != Phase::Idle || !waiting_.empty() || !batch_.empty() || cleanup_;
        }

        bool draining() const
        {
            return draining_;
        }

        Phase phase() const
        {
            return phase_;
        }

        bool randomMapPending() const
        {
            return phase_ == Phase::Map && active_ && active_->kind == Kind::Random && !draining_;
        }

        // A bot announcement releases command transport, not map confirmation.
        bool awaitingReply() const
        {
            return phase_ == Phase::Setting || phase_ == Phase::Seed || phase_ == Phase::Clear ||
                   (phase_ == Phase::Map && !announced_);
        }

        bool blocksCommands() const
        {
            return busy() && !(phase_ == Phase::Map && announced_);
        }

        // Native transfer progress releases transport but does not confirm a map.
        // Waiting for the user's acceptance has no deadline; a stalled download does.
        void transferProgress(uint64_t now, unsigned received, bool awaitingAcceptance)
        {
            if (phase_ != Phase::Map)
                return;
            if (!transferReceived_ || *transferReceived_ != received || awaitingAcceptance)
                sentAt_ = now;
            transferReceived_ = received;
            announced_ = true;
        }

        const std::string& command() const
        {
            return command_;
        }

        std::optional<Request> intention(Kind kind) const
        {
            if (draining_)
                return {};
            for (auto i = waiting_.rbegin(); i != waiting_.rend(); ++i)
                if (i->kind == kind)
                    return *i;
            if (active_ && active_->kind == kind)
                return active_;
            for (auto i = batch_.rbegin(); i != batch_.rend(); ++i)
                if (i->kind == kind)
                    return *i;
            return {};
        }

        State requested(const State& confirmed) const
        {
            State s = confirmed;
            if (draining_)
                return s;
            for (const auto& r : batch_)
                project(s, r);
            if (active_)
                project(s, *active_);
            for (const auto& r : waiting_)
                project(s, r);
            return s;
        }

        // Controls may edit the selected generated sample before its map arrives.
        // This input view never replaces the received state used for confirmation.
        State inputState(State confirmed) const
        {
            if (const auto shape = intention(Kind::Style); shape && shape->landSeed)
            {
                confirmed.kind = 2;
                confirmed.height = 696;
            }
            return requested(confirmed);
        }

        void reset()
        {
            clear();
            hasSent_ = false;
            lastSent_ = lastInput_ = sentAt_ = 0;
            command_.clear();
        }

        // Drain the outstanding command, never retry/apply the cancelled tail. Only
        // already-confirmed temporary seed overrides may be released afterwards.
        void cancel()
        {
            waiting_.clear();
            batch_.clear();
            if (phase_ == Phase::Setting || phase_ == Phase::Seed || phase_ == Phase::Map ||
                phase_ == Phase::Clear)
                draining_ = true;
            else
                finishDrain();
        }

        Event tick(
            uint64_t now, const State& confirmed, const Send& send, bool transportBusy = false)
        {
            if (phase_ != Phase::Idle && phase_ != Phase::SeedQueued)
            {
                if (now >= sentAt_ && now - sentAt_ >= timeout)
                {
                    fail();
                    return Event::Timeout;
                }
                return Event::None;
            }
            if (transportBusy)
                return Event::None;
            if (hasSent_ && (now < lastSent_ || now - lastSent_ < interval))
                return Event::None;
            if (phase_ == Phase::SeedQueued)
                return transmit(
                    "!seed land " + std::to_string(*active_->landSeed), Phase::Seed, now, send);
            if (cleanup_)
            {
                clearing_ = cleanup_ & 1 ? 1 : cleanup_ & 2 ? 2 : 4;
                return transmit(
                    "!seed " + seedName(clearing_) + " default", Phase::Clear, now, send);
            }
            while (!waiting_.empty())
            {
                const auto r = waiting_.front();
                const bool batchStyle = std::any_of(batch_.begin(), batch_.end(),
                    [](const Request& b) { return b.kind == Kind::Style; });
                // Confirm the PNG-to-generated transition before dispatching edits
                // made against that sample, including generated-only controls.
                if (batchStyle && confirmed.kind != 2)
                    return transmit(materialize(confirmed), Phase::Map, now, send);
                if (!available(r.kind, confirmed))
                {
                    clear();
                    return Event::Incompatible;
                }
                const bool barrier = r.kind == Kind::Random || r.kind == Kind::ReseedObject ||
                                     r.kind == Kind::ReseedHole;
                const bool isolated =
                    !batch_.empty() && (batch_.front().kind == Kind::ReseedObject ||
                                           batch_.front().kind == Kind::ReseedHole);
                const bool batchPng = std::any_of(
                    batch_.begin(), batch_.end(), [](const Request& b) { return pngOnly(b.kind); });
                const bool typeBoundary =
                    (r.kind == Kind::Style && batchPng) || (batchStyle && pngOnly(r.kind));
                if (!batch_.empty() && (barrier || isolated || typeBoundary))
                    return transmit(materialize(confirmed), Phase::Map, now, send);
                waiting_.pop_front();
                if (!barrier && matches(r, shadow(confirmed)))
                    continue;
                active_ = r;
                placementSeed_.reset();
                return transmit(
                    r.command, r.kind == Kind::Random ? Phase::Map : Phase::Setting, now, send);
            }
            if (!batch_.empty() && now >= lastInput_ && now - lastInput_ >= quiet)
                return transmit(materialize(confirmed), Phase::Map, now, send);
            return Event::None;
        }

        Event chat(std::string_view envelope)
        {
            constexpr std::string_view prefix = "SYS::ALL:";
            if (!busy() || envelope.substr(0, prefix.size()) != prefix)
                return Event::None;
            auto text = envelope.substr(prefix.size());
            const auto metadata = text.rfind(" [");
            if (phase_ == Phase::Map && !announced_ && metadata != std::string_view::npos &&
                metadata + 2 < text.size() - 1 && text.back() == ']' &&
                ((text.substr(0, 8) == "Sending " && metadata > 8) ||
                    text.substr(0, 22) == "Reloaded current map ["))
            {
                announced_ = true;
                return Event::None;
            }
            if (awaitingReply() &&
                (text.substr(0, 6) == "Error:" || text.substr(0, 16) == "Unknown command."))
            {
                fail();
                return Event::Rejected;
            }
            if (phase_ == Phase::Clear)
            {
                const std::string ack =
                    "The " + seedName(clearing_) +
                    " seed will be left at the default value for the next " +
                    (clearing_ == 4 ? "PNG map loaded." : "random map generated.");
                if (text != ack)
                    return Event::None;
                if (draining_)
                {
                    cleanup_ &= ~clearing_;
                    finishDrain();
                    return Event::Cancelled;
                }
                cleanup_ &= ~clearing_;
                phase_ = Phase::Idle;
                return Event::None;
            }
            if (!active_)
                return Event::None;
            if (phase_ == Phase::Seed)
            {
                const auto seed = parseSeed(
                    text, "The land seed will be set to 0x", " for the next random map generated.");
                if (!seed || seed != active_->landSeed)
                    return Event::None;
                cleanupAfterMap_ |= 1;
                if (draining_)
                {
                    finishDrain();
                    return Event::Cancelled;
                }
                stage(*active_);
                active_.reset();
                phase_ = Phase::Idle;
                return Event::None;
            }
            if (phase_ != Phase::Setting)
                return Event::None;
            if (active_->prefix)
            {
                const auto tail = active_->kind == Kind::ReseedHole
                                      ? " for the next PNG map loaded."
                                      : " for the next random map generated.";
                const auto seed = parseSeed(text, active_->ack + "0x", tail);
                if (!seed || (active_->placementSeed && seed != active_->placementSeed))
                    return Event::None;
                placementSeed_ = seed;
            }
            else if (!settingReply(*active_, text))
                return Event::None;
            if (active_->kind == Kind::ReseedObject || active_->kind == Kind::ReseedHole)
                cleanupAfterMap_ |= active_->kind == Kind::ReseedObject ? 2 : 4;
            if (draining_)
            {
                finishDrain();
                return Event::Cancelled;
            }
            if (active_->landSeed)
            {
                phase_ = Phase::SeedQueued;
                return Event::None;
            }
            if (active_->kind == Kind::ReseedObject || active_->kind == Kind::ReseedHole)
            {
                stage(*active_);
                active_.reset();
                phase_ = Phase::Idle;
                return Event::None;
            }
            stage(*active_);
            active_.reset();
            phase_ = Phase::Idle;
            return Event::None;
        }

        Event received(const State& confirmed)
        {
            if (phase_ != Phase::Map)
                return Event::None;
            if (draining_)
            {
                finishDrain();
                return Event::Cancelled;
            }
            if (active_ && active_->kind == Kind::Random)
            {
                active_.reset();
                phase_ = Phase::Idle;
                return Event::Confirmed;
            }
            if (batch_.empty())
                return Event::None;
            for (const auto& r : batch_)
                if (!matches(r, confirmed))
                    return Event::None;
            if (placementSeed_)
            {
                const auto kind = batch_.back().kind;
                if ((kind == Kind::ReseedHole ? confirmed.landSeed : confirmed.objectSeed) !=
                    *placementSeed_)
                    return Event::None;
            }
            batch_.clear();
            placementSeed_.reset();
            phase_ = Phase::Idle;
            cleanup_ = cleanupAfterMap_;
            cleanupAfterMap_ = 0;
            return Event::Confirmed;
        }

      private:
        static bool pngOnly(Kind kind)
        {
            return kind == Kind::Type || kind == Kind::Holes || kind == Kind::ReseedHole;
        }

        std::string materialize(const State& confirmed) const
        {
            // Reloading a PNG retains that PNG. A selected native generated sample
            // requires generation after its style/land-seed ACKs, then exact map match.
            const bool generated = std::any_of(batch_.begin(), batch_.end(),
                [](const Request& r) { return r.kind == Kind::Style; });
            return generated && confirmed.kind != 2 ? "!map" : "!reload";
        }

        static std::optional<unsigned> parseSeed(
            std::string_view text, std::string_view first, std::string_view last)
        {
            if (text.size() <= first.size() + last.size() ||
                text.substr(0, first.size()) != first ||
                text.substr(text.size() - last.size()) != last)
                return {};
            auto digits = text.substr(first.size(), text.size() - first.size() - last.size());
            unsigned seed = 0;
            auto parsed = std::from_chars(digits.data(), digits.data() + digits.size(), seed, 16);
            return digits.size() <= 8 && parsed.ec == std::errc{} &&
                           parsed.ptr == digits.data() + digits.size()
                       ? std::optional<unsigned>(seed)
                       : std::nullopt;
        }

        static std::string seedName(unsigned bit)
        {
            return bit == 1 ? "land" : bit == 2 ? "object" : "hole";
        }

        State shadow(State s) const
        {
            for (const auto& r : batch_)
                project(s, r);
            return s;
        }

        void stage(const Request& r)
        {
            for (auto& b : batch_)
                if (b.kind == r.kind)
                {
                    b = r;
                    return;
                }
            batch_.push_back(r);
        }

        Event transmit(const std::string& command, Phase phase, uint64_t now, const Send& send)
        {
            command_ = command;
            phase_ = phase;
            announced_ = false;
            transferReceived_.reset();
            sentAt_ = lastSent_ = now;
            hasSent_ = true;
            if (!send(command))
            {
                fail();
                return Event::SendFailed;
            }
            return Event::Sent;
        }

        void clear()
        {
            waiting_.clear();
            batch_.clear();
            active_.reset();
            placementSeed_.reset();
            phase_ = Phase::Idle;
            draining_ = false;
            announced_ = false;
            transferReceived_.reset();
            cleanup_ = cleanupAfterMap_ = clearing_ = 0;
        }

        void finishDrain()
        {
            const auto seeds = cleanup_ | cleanupAfterMap_;
            clear();
            cleanup_ = seeds;
        }

        void fail()
        {
            // Roll back predictions/tail, release only seed overrides whose ACK was
            // seen. Cleanup failure stops completely: never retry a default command.
            if (phase_ == Phase::Clear)
                clear();
            else
                finishDrain();
        }

        std::deque<Request> waiting_;
        std::vector<Request> batch_;
        std::optional<Request> active_;
        std::optional<unsigned> placementSeed_;
        std::optional<unsigned> transferReceived_;
        Phase phase_ = Phase::Idle;
        uint64_t lastSent_ = 0, lastInput_ = 0, sentAt_ = 0;
        unsigned cleanup_ = 0, cleanupAfterMap_ = 0, clearing_ = 0;
        bool hasSent_ = false, draining_ = false, announced_ = false;
        std::string command_;
    };
}
