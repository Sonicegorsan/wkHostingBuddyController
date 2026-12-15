#pragma once
#include <windows.h>
#include <string_view>

namespace MapQueue
{
    class Queue;
}

namespace Maps
{
    void install();
    void bind(BYTE* lobby);
    void disable();
    void reset();
    bool busy();
    const MapQueue::Queue& commands();
    void chat(std::string_view envelope);
    void intrinsicReceived();
    void cancel();
}
