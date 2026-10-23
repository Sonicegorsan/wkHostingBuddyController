#pragma once
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <vector>
#include <algorithm>

namespace CommandQueue
{
    enum class Domain
    {
        Scheme,
        Team
    };

    struct Request
    {
        std::string name, command;
        uint32_t address = 0, wanted = 0;
        unsigned width = 1;
        Domain domain = Domain::Scheme;
        uint64_t generation = 0;

        bool sameField(const Request& b) const
        {
            return address == b.address && width == b.width && domain == b.domain;
        }
    };
    enum class Event
    {
        Sent,
        Confirmed,
        Skipped,
        Finished,
        Cancelled,
        Rejected,
        Timeout,
        SendFailed,
        Unsupported
    };

    inline bool unadjustable(const std::string& envelope)
    {
        return envelope.rfind("SYS::ALL:Error: This weapon setting is not adjustable.", 0) == 0;
    }

    inline bool rejection(const std::string& envelope)
    {
        constexpr const char* prefix = "SYS::ALL:";
        if (envelope.rfind(prefix, 0) != 0)
            return false;
        const auto text = envelope.substr(9);
        return text.rfind("Error:", 0) == 0 || text.rfind("Unknown command.", 0) == 0;
    }

    // Pure transaction engine: the reader returns normalized CONFIRMED state only.
    // No worker thread, sleeps, packet writes, or scheme storage belongs here.
    class Queue
    {
      public:
        using Read = std::function<uint32_t(const Request&)>;
        using Send = std::function<bool(const Request&)>;
        using Notify = std::function<void(Event, const Request&)>;
        static constexpr unsigned capacity = 512;
        static constexpr uint64_t timeout = 8000, minimumInterval = 500;

        bool enqueue(Request request)
        {
            if (!valid(request))
                return false;
            // Failure cancels that transaction. A new explicit UI intent starts a new
            // one; tick alone must never retry or revive the cancelled waiting list.
            failed_ = false;
            for (auto& queued : waiting_)
                if (queued.sameField(request))
                {
                    queued = std::move(request);
                    return true;
                }
            if (waiting_.size() >= capacity)
                return false;
            // Roster parameters are independent of a bulk scheme import. Service them
            // at the next received boundary, preserving the import and its generation.
            if (request.domain == Domain::Team)
            {
                const auto next = std::find_if(waiting_.begin(), waiting_.end(),
                    [](const Request& r) { return r.domain == Domain::Scheme; });
                waiting_.insert(next, std::move(request));
            }
            else
                waiting_.push_back(std::move(request));
            finished_ = false;
            return true;
        }

        bool replace(const std::vector<Request>& requests)
        {
            if (requests.size() > capacity ||
                std::any_of(requests.begin(), requests.end(), [](auto& r) { return !valid(r); }))
                return false;
            // An already-sent command cannot be cancelled on the wire. Drain it before
            // sending the new selection. Its target is excluded from visual prediction.
            waiting_.assign(requests.begin(), requests.end());
            draining_ = active_.has_value();
            failed_ = false;
            finished_ = false;
            return true;
        }

        void cancel(const Notify& notify = {})
        {
            waiting_.clear();
            draining_ = active_.has_value();
            finished_ = true;
            failed_ = false;
            if (notify)
                notify(Event::Cancelled, active_.value_or(Request{}));
        }

        void reset()
        {
            waiting_.clear();
            active_.reset();
            failed_ = false;
            draining_ = false;
            finished_ = true;
            sentAt_ = lastSent_ = 0;
            hasSent_ = false;
        }

        void reject(const Notify& notify)
        {
            if (!active_)
                return;
            if (active_->domain == Domain::Team)
            {
                const auto rejected = *active_;
                active_.reset();
                discardWaiting(Domain::Team);
                draining_ = false;
                if (notify)
                    notify(Event::Rejected, rejected);
                return;
            }
            auto rejected = *active_;
            waiting_.clear();
            active_.reset();
            failed_ = true;
            draining_ = false;
            finished_ = true;
            if (notify)
                notify(Event::Rejected, rejected);
        }

        void skipUnsupported(const Notify& notify)
        {
            if (!active_)
                return;
            auto rejected = *active_;
            active_.reset();
            draining_ = false;
            // Only the importer may use this after a specific server setting refusal.
            // Keep pacing and the unsent independent fields; never retry this field.
            if (notify)
                notify(Event::Unsupported, rejected);
        }

        void received(Domain domain, const Read& read, const Notify& notify)
        {
            if (!active_ || active_->domain != domain || read(*active_) != active_->wanted)
                return;
            auto confirmed = *active_;
            active_.reset();
            draining_ = false;
            if (notify)
                notify(Event::Confirmed, confirmed);
        }

        void tick(uint64_t now, const Read& read, const Send& send, const Notify& notify,
            bool transportBusy = false)
        {
            if (active_)
            {
                if (now >= sentAt_ && now - sentAt_ >= timeout)
                {
                    auto expired = *active_;
                    active_.reset();
                    draining_ = false;
                    if (expired.domain == Domain::Team)
                        discardWaiting(Domain::Team);
                    else
                    {
                        waiting_.clear();
                        failed_ = true;
                        finished_ = true;
                    }
                    if (notify)
                        notify(Event::Timeout, expired);
                }
                return;
            }
            if (failed_ || transportBusy)
                return;
            if (hasSent_ && (now < lastSent_ || now - lastSent_ < minimumInterval))
                return;
            while (!waiting_.empty())
            {
                auto request = waiting_.front();
                waiting_.pop_front();
                if (read(request) == request.wanted)
                {
                    if (notify)
                        notify(Event::Skipped, request);
                    continue;
                }
                active_ = request;
                sentAt_ = lastSent_ = now;
                hasSent_ = true;
                if (!send(request))
                {
                    active_.reset();
                    if (request.domain == Domain::Team)
                        discardWaiting(Domain::Team);
                    else
                    {
                        waiting_.clear();
                        failed_ = true;
                        finished_ = true;
                    }
                    if (notify)
                        notify(Event::SendFailed, request);
                }
                else if (notify)
                    notify(Event::Sent, request);
                return; // exactly one native SendChat per dispatch
            }
            if (!finished_)
            {
                finished_ = true;
                if (notify)
                    notify(Event::Finished, Request{});
            }
        }

        std::optional<uint32_t> requested(uint32_t address, unsigned width) const
        {
            for (auto it = waiting_.rbegin(); it != waiting_.rend(); ++it)
                if (it->address == address && it->width == width)
                    return it->wanted;
            if (active_ && !draining_ && active_->address == address && active_->width == width)
                return active_->wanted;
            return std::nullopt;
        }

        bool busy() const
        {
            return active_.has_value() || !waiting_.empty();
        }

        unsigned discardWaiting(Domain domain)
        {
            const auto count = waiting_.size();
            waiting_.erase(std::remove_if(waiting_.begin(), waiting_.end(),
                               [&](const Request& r) { return r.domain == domain; }),
                waiting_.end());
            return static_cast<unsigned>(count - waiting_.size());
        }

        void invalidate(Domain domain)
        {
            discardWaiting(domain);
            // A received removal/replacement invalidates the former native slot. Do
            // not wait for its old parameter value or cancel independent scheme work.
            if (active_ && active_->domain == domain)
            {
                active_.reset();
                draining_ = false;
            }
        }

        bool failed() const
        {
            return failed_;
        }

        unsigned remaining() const
        {
            return static_cast<unsigned>(waiting_.size()) + (active_ ? 1 : 0);
        }

        const std::optional<Request>& active() const
        {
            return active_;
        }

      private:
        static bool valid(const Request& r)
        {
            return r.address && (r.width == 1 || r.width == 2 || r.width == 4) &&
                   (r.width == 4 || r.wanted < (1u << (8 * r.width))) && !r.command.empty() &&
                   r.command.size() < 100;
        }

        std::deque<Request> waiting_;
        std::optional<Request> active_;
        uint64_t sentAt_ = 0, lastSent_ = 0;
        bool hasSent_ = false, failed_ = false, draining_ = false, finished_ = true;
    };
}
