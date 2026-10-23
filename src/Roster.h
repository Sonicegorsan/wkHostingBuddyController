#pragma once
#include <windows.h>
#include <string_view>

namespace Roster
{
    void bind(BYTE* lobby);
    void disable();
    void refresh();
    void pump();
    bool busy();
    bool notification(WPARAM wp, LPARAM lp);
    bool command(WPARAM wp, LPARAM lp);
    void listRefreshed(void* object);
    void roundReturnReceived();
    void cancelNewMatch();
    void cancelQueued();
    void chat(std::string_view text);
    void received();
}
