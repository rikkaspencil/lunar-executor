#pragma once

// Conveniences on top of rbxbridge (module/RBX/EngineBridge/EngineBridge.hpp).
//
// Everything here stays on the engine layout; no Luau headers are pulled in, so the
// translation units that use it link only against the engine VM entries.
//
// Stack rules that matter for callers:
// - MakeTable() leaves the new table rooted on the stack and advances L->top by one
//   slot (rbxbridge::NewTable behaves that way because luaL_findtable pushes the
//   table). Pair it with SavedTop()/RestoreTop().
// - GetFieldAny() accepts any TValue, including userdata such as Color3 or Vector2,
//   because it does not demand tt == table.

#include <RBX/EngineBridge/EngineBridge.hpp>

#include <cstddef>
#include <cstdint>
#include <string>

namespace bridge
{
    using rbxbridge::TValue;

    std::ptrdiff_t SavedTop(lua_State* L);
    void RestoreTop(lua_State* L, std::ptrdiff_t Offset);

    // Address of the value at the given byte offset from the stack base.
    TValue* SlotAt(lua_State* L, std::ptrdiff_t Offset);

    std::uint64_t GlobalsTable(lua_State* L);

    bool PushNil(lua_State* L);
    bool PushNumber(lua_State* L, double Value);
    bool PushBool(lua_State* L, bool Value);
    bool PushString(lua_State* L, const char* Text);
    bool PushString(lua_State* L, const std::string& Text);
    bool PushInteger(lua_State* L, int Value);
    bool PushValueCopy(lua_State* L, const TValue& Value);

    bool MakeTable(lua_State* L, TValue& Out);

    bool GetGlobalValue(lua_State* L, const char* Name, TValue& Out);
    bool SetGlobalValue(lua_State* L, const char* Name, const TValue& Value);

    bool GetFieldAny(lua_State* L, const TValue& Target, const char* Key, TValue& Out);
    bool GetIndexAny(lua_State* L, const TValue& Target, int Index, TValue& Out);

    bool SetFieldValue(lua_State* L, std::uint64_t Table, const char* Key, const TValue& Value);
    bool SetFieldString(lua_State* L, std::uint64_t Table, const char* Key, const char* Text);
    bool SetFieldString(lua_State* L, std::uint64_t Table, const char* Key, const std::string& Text);
    bool SetFieldInt(lua_State* L, std::uint64_t Table, const char* Key, int Value);
    bool SetFieldBool(lua_State* L, std::uint64_t Table, const char* Key, bool Value);
    bool SetFieldNumber(lua_State* L, std::uint64_t Table, const char* Key, double Value);
    bool SetIndexValue(lua_State* L, std::uint64_t Table, int Index, const TValue& Value);

    // Protected call through the engine global pcall, so a callback that errors is
    // caught by the VM and cannot unwind through this module.
    // On success Out holds the first return value; on failure Out holds the error.
    bool ProtectedCall(lua_State* L, const TValue& Fn, const TValue* Args, int ArgCount, bool& Ok, TValue& Out);

    // Same protected call, but on success the first return value is left on the stack
    // as the single pushed value. On failure the stack is restored and nothing is pushed.
    bool ProtectedCallPush(lua_State* L, const TValue& Fn, const TValue* Args, int ArgCount, bool& Ok);

    std::string StringValue(const TValue& Value);
    double NumberValue(const TValue& Value, double Fallback);
    bool BoolValue(const TValue& Value, bool Fallback);
    bool IsTable(const TValue& Value);
    bool IsFunction(const TValue& Value);
    bool IsString(const TValue& Value);
    bool IsNil(const TValue& Value);
}
