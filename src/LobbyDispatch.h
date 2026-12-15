#pragma once
#include "CommandQueue.h"
#include "MapQueue.h"

// All queues share one chat channel. A map can still be loading after its reply
// has released that channel. Roster actions take priority over unsent work.
struct LobbyDispatch
{
    CommandPacing chat;

    bool settingsReady(uint64_t now, const MapQueue::Queue& map, bool rosterBusy) const
    {
        return !rosterBusy && !map.blocksCommands() && chat.ready(now);
    }

    bool mapReady(uint64_t now, const CommandQueue::Queue& settings, bool rosterBusy) const
    {
        return !rosterBusy && !settings.active() && chat.ready(now);
    }

    bool rosterReady(
        uint64_t now, const CommandQueue::Queue& settings, const MapQueue::Queue& map) const
    {
        return !settings.active() && !map.awaitingReply() && chat.ready(now);
    }
};
