#include <windows.h>
#include <cstdio>
#include <cstring>
#include "EmbeddedText.h"
#include <string>

// Real DLL load in an unsupported executable must finish without installing hooks.
int main(int argc, char** argv)
{
    if (argc != 2)
        return 2;
    HMODULE module = LoadLibraryA(argv[1]);
    if (!module)
    {
        printf("LoadLibrary failed: %lu\n", GetLastError());
        return 3;
    }
    using Notice = const char*(WINAPI*)();
    auto thirdParty = reinterpret_cast<Notice>(GetProcAddress(module, "HBC_ThirdPartyNotices@0"));
    if (!thirdParty)
        thirdParty = reinterpret_cast<Notice>(GetProcAddress(module, "HBC_ThirdPartyNotices"));
    if (!thirdParty || std::strcmp(thirdParty(), EmbeddedText::thirdPartyNotices))
        return 8;
    const auto resource = FindResourceA(module, MAKEINTRESOURCEA(31001), RT_RCDATA);
    const auto loaded = resource ? LoadResource(module, resource) : nullptr;
    const auto text = loaded ? static_cast<const char*>(LockResource(loaded)) : nullptr;
    if (!text ||
        std::string(text, SizeofResource(module, resource)).find("MinHook") == std::string::npos)
        return 9;
    using Status = DWORD(WINAPI*)();
    auto status = reinterpret_cast<Status>(GetProcAddress(module, "HBC_Status@0"));
    if (!status)
        status = reinterpret_cast<Status>(GetProcAddress(module, "HBC_Status"));
    if (!status)
        return 4;
    for (unsigned i = 0; i < 100 && status() == 0; i++)
        Sleep(20);
    const auto result = status();
    using Disable = DWORD(WINAPI*)(void*);
    auto detach = reinterpret_cast<Disable>(GetProcAddress(module, "HBC_DisableHooks@4"));
    if (!detach)
        detach = reinterpret_cast<Disable>(GetProcAddress(module, "HBC_DisableHooks"));
    if (!detach || detach(nullptr) != 2 || status() != result)
        return 6;
    printf("Initialization status=%lu (expected unsupported=2)\n", result);
    // Keep the DLL mapped through process shutdown, as in the actual game.
    return result == 2 ? 0 : 5;
}
