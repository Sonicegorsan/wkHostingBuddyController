#pragma once
#include <windows.h>
#include <string>

namespace Config
{
    extern bool enabled, allowLive, autoEnable, optimisticUI, logToFile;
    extern std::string dir;
    void read(HMODULE module);
    // UI settings are read when their screen is created.
    bool nativeHostButtons();
    bool nativeSchemeSelector();
    std::string schemesDirectory();
    bool ensureDataDirectory();
    bool supportedExecutable();
    void log(const char* format, ...);
}
