#include "Hooks.h"
#include "Config.h"
#include "ExecutableSignatures.h"
#include <MinHook.h>
#include <stdexcept>

namespace Hooks
{
    bool initialized = false;

    BYTE* address(DWORD rva)
    {
        return reinterpret_cast<BYTE*>(GetModuleHandleA(nullptr)) + rva;
    }

    void prepare(DWORD rva, void* replacement, void** original)
    {
        bool profiled = false;
        for (const auto& signature : ExecutableProfile::signatures)
            profiled = profiled || signature.rva == rva;
        if (!profiled)
            throw std::runtime_error("Hook RVA is missing from the executable profile");
        if (!initialized)
        {
            if (MH_Initialize() != MH_OK)
                throw std::runtime_error("MinHook initialization failed");
            initialized = true;
        }
        auto target = address(rva);
        MEMORY_BASIC_INFORMATION info{};
        if (!VirtualQuery(target, &info, sizeof(info)) ||
            !(info.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE)))
            throw std::runtime_error("Hook target is not executable");
        if (MH_CreateHook(target, replacement, original) != MH_OK)
            throw std::runtime_error("Cannot prepare hook");
        Config::log("prepared hook RVA=%08lx", rva);
    }

    void enable()
    {
        if (MH_EnableHook(MH_ALL_HOOKS) != MH_OK)
            throw std::runtime_error("Cannot enable hooks");
    }

    bool disable()
    {
        return initialized && MH_DisableHook(MH_ALL_HOOKS) == MH_OK;
    }

    void abort()
    {
        if (initialized)
        {
            MH_DisableHook(MH_ALL_HOOKS);
            MH_Uninitialize();
            initialized = false;
        }
    }
}
