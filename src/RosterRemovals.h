#pragma once
#include "RosterPolicy.h"
#include <deque>
#include <algorithm>

// Queue stable targets, never cached compact HB command numbers.
class RosterRemovals
{
    std::deque<RosterPolicy::Action> requests;

  public:
    bool empty() const
    {
        return requests.empty();
    }

    void clear()
    {
        requests.clear();
    }

    bool contains(unsigned slot, const RosterPolicy::State& state) const
    {
        return std::any_of(requests.begin(), requests.end(), [&](const auto& a) {
            return a.slot == slot && RosterPolicy::targetUnchanged(a, state);
        });
    }

    bool add(const RosterPolicy::Action& a)
    {
        if (a.kind != RosterPolicy::Kind::Remove || a.slot >= 6 || requests.size() >= 6)
            return false;
        for (const auto& queued : requests)
            if (queued.slot == a.slot)
                return false;
        requests.push_back(a);
        return true;
    }

    void prune(const RosterPolicy::State& state)
    {
        requests.erase(std::remove_if(requests.begin(), requests.end(),
                           [&](const auto& a) { return !RosterPolicy::targetUnchanged(a, state); }),
            requests.end());
    }

    std::optional<RosterPolicy::Action> next(const RosterPolicy::State& state)
    {
        prune(state);
        if (requests.empty())
            return {};
        return RosterPolicy::remove(state, requests.front().slot, true);
    }
};
