#pragma once
#include "Hooks.h"
#include <array>
#include <cstring>
#include <string>

namespace NativeQuery
{
    inline bool confirm(
        BYTE* parent, unsigned title, unsigned message, unsigned flags, const std::string& name)
    {
        // Original 4B4DE0 uses CQueryDlg with 34E/34F/203; Save uses 34D/34C/403.
        // Construct our own instance, never invoke 4EB380 on a client object: its ESI
        // is the huge global frontend, not a CNetJoinDialog.
        alignas(8) std::array<BYTE, 0x8a4> box{};
        using C = BYTE*(__stdcall*)(BYTE*, BYTE*);
        reinterpret_cast<C>(Hooks::address(0x38b60))(box.data(), parent);
        // Native 4EB380 stores arg8 (body) at 130 and arg4 (title) at 138.
        // OnInit 4390F0 expands filename tokens only in 130. Putting the body in 138
        // sends an unexpanded token to the heading's fit loop, which never settles.
        *reinterpret_cast<unsigned*>(box.data() + 0x130) = message;
        *reinterpret_cast<unsigned*>(box.data() + 0x138) = title;
        *reinterpret_cast<unsigned*>(box.data() + 0x134) = flags;
        using S = void(__thiscall*)(BYTE*, const char*, int);
        reinterpret_cast<S>(Hooks::address(0x1ea0))(
            box.data() + 0x128, name.c_str(), static_cast<int>(name.size()));
        using M = int(__stdcall*)(BYTE*);
        const int result = reinterpret_cast<M>(Hooks::address(0xfd60))(box.data());
        using D = void(__stdcall*)(BYTE*);
        reinterpret_cast<D>(Hooks::address(0x38cd0))(box.data());
        return result == IDOK;
    }
}
