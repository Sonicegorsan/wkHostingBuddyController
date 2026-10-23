#pragma once
#include <windows.h>
#include "CommandQueue.h"

namespace Schemes
{
    void bind(void* parent);
    void disable(bool leaving = false);
    void refreshVisibility();
    bool selection(WPARAM wp, LPARAM lp);
    bool importFile(const std::string& filename);
    void event(CommandQueue::Event event, const CommandQueue::Request& request);
    bool importing();
    bool owns(const CommandQueue::Request& request);
}
