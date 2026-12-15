#pragma once
#include <windows.h>
#include <string>
#include "CommandQueue.h"

namespace Lobby
{
    void install();
    bool canReplace();
    bool menuAllowed(void* parent = nullptr);
    enum class Feedback
    {
        LeftClick,
        RightClick,
        Silent
    };
    bool menuRequest(const char* name, const std::string& command, DWORD schemeRva, int expected,
        Feedback feedback = Feedback::LeftClick, unsigned width = 1);
    void menuPump();
    void menuNotice(const char* text);
    bool mapSend(const std::string& command);
    bool mapReady();
    bool mapInputReady();
    bool priorityReady();
    bool mapDispatchReady();
    void prioritizeRoster();
    bool schemeSettled();
    const BYTE* confirmedScheme();
    uint32_t confirmedRaw(DWORD rva, unsigned width = 1);
    uint32_t requestedRaw(DWORD rva, unsigned width = 1);
    uint32_t displayRaw(DWORD rva, unsigned width = 1);
    void refreshDisplay();
    bool replaceCommands(const std::vector<CommandQueue::Request>& commands);
    void cancelCommands();
}
