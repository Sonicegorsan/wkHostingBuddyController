#include "Config.h"
#include "Hooks.h"
#include "Lobby.h"
#include "Hosting.h"
#include "EmbeddedText.h"
#include <exception>

namespace
{
    volatile LONG status = 0;
}

extern "C" __declspec(dllexport) const char* WINAPI HBC_ThirdPartyNotices()
{
    return EmbeddedText::thirdPartyNotices;
}

extern "C" __declspec(dllexport) DWORD WINAPI HBC_Status()
{
    return InterlockedCompareExchange(&status, 0, 0);
}

// Detach detours only, never FreeLibrary: old window callbacks/trampolines
// remain valid until process shutdown. Replacement must happen outside lobby.
extern "C" __declspec(dllexport) DWORD WINAPI HBC_DisableHooks(void*)
{
    const auto current = InterlockedCompareExchange(&status, 0, 0);
    if (current == 5)
        return 0;
    if (current != 1)
        return 2;
    if (!Lobby::canReplace())
        return 1;
    Hosting::disable();
    if (!Hooks::disable())
        return 3;
    InterlockedExchange(&status, 5);
    Config::log("detours disabled; DLL remains mapped");
    return 0;
}

DWORD WINAPI initialize(void* module)
{
    try
    {
        Config::read(static_cast<HMODULE>(module));
        if (!Config::enabled)
        {
            InterlockedExchange(&status, 3);
            return 0;
        }
        if (!Config::supportedExecutable())
        {
            Config::log("unsupported executable; no hooks installed");
            InterlockedExchange(&status, 2);
            return 0;
        }
        Lobby::install();
        InterlockedExchange(&status, 1);
    }
    catch (const std::exception& error)
    {
        Hooks::abort();
        Config::log("initialization failed: %s", error.what());
        InterlockedExchange(&status, 4);
    }
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, void*)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(module);
        HANDLE worker = CreateThread(nullptr, 0, initialize, module, 0, nullptr);
        if (worker)
            CloseHandle(worker);
    }
    return TRUE;
}
