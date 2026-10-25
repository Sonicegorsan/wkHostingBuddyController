#pragma once
#include <windows.h>
#include <string_view>

namespace Maps
{
    void install();
    void bind(BYTE* lobby);
    void disable();
    void reset();
    bool busy();
    bool blocksCommands();
    bool awaitingReply();
    void chat(std::string_view envelope);
    void intrinsicReceived();
    void cancel();
}
