// Host shim required by the updated Luau source tree (2975 Luau).
// Provides the two engine entry points that lua.h references. RVAs are for
// version-2c6fd5e09aaf4cfa and are the runtime-verified values from
// module/generated/offset_header.hpp (luaD_throw, Luau_Execute).
#pragma once
#include <windows.h>
#include <cstdint>

struct lua_State;

namespace Roblox
{
using LuaD_ThrowFn = void(__fastcall*)(lua_State*, int);
using Luau_ExecuteFn = void(__fastcall*)(lua_State*);

inline uintptr_t HostBase()
{
    return reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
}

inline LuaD_ThrowFn LuaD_Throw =
    reinterpret_cast<LuaD_ThrowFn>(HostBase() + 0x2551BB0ULL);
inline Luau_ExecuteFn Luau_Execute =
    reinterpret_cast<Luau_ExecuteFn>(HostBase() + 0x258E0C0ULL);
}  // namespace Roblox

namespace Offsets
{
namespace Luau
{
// Nil object / dummy node slots used by the updated Luau headers.
// Values are the currently recorded RVAs; the runtime guard still flags them
// as unresolved until a content signature is found.
inline const uintptr_t LuaO_NilObject = Roblox::HostBase() + 0x6504708ULL;
inline const uintptr_t LuaH_DummyNode = Roblox::HostBase() + 0x6500E48ULL;
}  // namespace Luau
}  // namespace Offsets

// Compat: removed from the updated Luau tree. The module only registers a
// frame filter that no longer exists in this VM; keep the call site compiling.
template <typename T>
inline void lua_setframehiddenfilter(T) {}