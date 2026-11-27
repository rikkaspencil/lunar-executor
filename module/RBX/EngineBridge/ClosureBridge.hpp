#pragma once
// Engine-side closure and metatable bridge (hookfunction surface).
//
// Independent of the vendored Luau tree under module/Dependencies/Luau2: the engine
// lua_State, Closure, LuaTable and CallInfo layouts differ from it, so every field
// access here is raw and checked against the injected build version-2c6fd5e09aaf4cfa.
//
// Offsets are the ones recovered for this build. Where a number differs from
// GCBridgeLayout.hpp or from the vendored headers, docs/BRIDGE-CLOSURES.md records the
// disassembly that proves the value used here.
//
// Stack contract for every entry point in this file: a C function reads its arguments
// from L->base (L+0x78) and returns a plain result count. Nothing here keeps a raw
// pointer into the Lua stack across a call that can grow it.

#include <RBX/EngineBridge/EngineBridge.hpp>

#include <cstddef>
#include <cstdint>

namespace closurebridge
{
    using rbxbridge::LuaCFunction;
    using rbxbridge::LuaReg;
    using rbxbridge::TValue;

    // Engine structure offsets. See docs/BRIDGE-CLOSURES.md for the evidence per field.
    namespace Off
    {
        // lua_State. 0x28 is L->namecall: the NAMECALL opcode stores the method name
        // there (handler 0x259D54F, store at 0x259D810). It is NOT the open-upvalue
        // list; this engine keeps open upvalues at 0x40.
        constexpr std::size_t LNameCall = 0x28;
        constexpr std::size_t LCi = 0x58;
        constexpr std::size_t LStack = 0x70;
        constexpr std::size_t LBase = 0x78;
        constexpr std::size_t LTop = 0x80;

        // CallInfo, stride 0x30. func is a StkId (TValue*) into the Lua stack.
        constexpr std::size_t CiFunc = 0x08;

        // Closure.
        constexpr std::size_t ClosureNupvalues = 0x04;
        constexpr std::size_t ClosureStackSize = 0x05;
        constexpr std::size_t ClosureIsC = 0x06;
        constexpr std::size_t ClosureEnv = 0x10;
        constexpr std::size_t ClosureProto = 0x18;
        constexpr std::size_t ClosureUpRefs = 0x20;
        constexpr std::size_t ClosureCFunc = 0x28;
        constexpr std::size_t ClosureCUpvals = 0x30;
        constexpr std::size_t ClosureUpvalueStride = 0x10;

        // Proto. maxstacksize is cached in the closure at +0x03 and used to size the
        // frame (luaD_call multiplies it by 16 for ci->top).
        constexpr std::size_t ProtoMaxStackSize = 0x03;
        constexpr std::size_t ProtoNups = 0x07;

        // LuaTable. node at 0x28, array at 0x20 and sizearray at 0x08 are the values the
        // engine's own lua_rawgeti (0x25506C0) uses; metatable at 0x10 is what luaV_gettable
        // (0x256D350) and luaV_settable (0x256E25A) load for __index / __newindex.
        constexpr std::size_t TableLsizenode = 0x04;
        constexpr std::size_t TableSizeArray = 0x08;
        constexpr std::size_t TableArray = 0x20;
        constexpr std::size_t TableNode = 0x28;
        constexpr std::size_t TableTmcache = 0x03;   // bitset: "event is absent"
        constexpr std::size_t TableReadonly = 0x05;  // byte set by table.freeze
        constexpr std::size_t TableMetatable = 0x10;

        // TString.
        constexpr std::size_t StringLen = 0x14;
        constexpr std::size_t StringData = 0x18;

        // UpVal: TValue* v at +0x08, inline value at +0x10.
        constexpr std::size_t UpValValuePtr = 0x08;
        constexpr std::size_t UpValValue = 0x10;
    }

    // Lua tags as the engine uses them in a TValue.tt dword.
    constexpr std::uint32_t TagNil = 0;
    constexpr std::uint32_t TagBoolean = 1;
    constexpr std::uint32_t TagLightUserdata = 2;
    constexpr std::uint32_t TagNumber = 3;
    constexpr std::uint32_t TagString = 5;
    constexpr std::uint32_t TagTable = 6;
    constexpr std::uint32_t TagFunction = 7;
    constexpr std::uint32_t TagUserdata = 8;
    constexpr std::uint32_t TagUpvalue = 13;

    // Globals table pointer slot on lua_State (index2addr case -10002).
    constexpr std::size_t LStateGlobals = 0x50;

    // luaG_runerror style entry: every engine error thunk funnels into it with
    // (L, format, ...) and never returns. Proven by the thunks at 0x25858C0, 0x2585940,
    // 0x2585A80 and the rest of that family; see docs/BRIDGE-CLOSURES.md.
    constexpr std::uintptr_t RvaLuaGRunError = 0x2586610;

    // Shared helpers (defined in ClosureHooks.cpp).
    TValue* Argument(lua_State* L, int index);
    int ArgumentCount(lua_State* L);
    TValue* StackBasePointer(lua_State* L);
    TValue* StackTopPointer(lua_State* L);

    bool ReadField(const void* base, std::size_t offset, void* out, std::size_t size);
    bool WriteField(void* base, std::size_t offset, const void* value, std::size_t size);
    bool ReadByte(const void* base, std::size_t offset, std::uint8_t* out);
    bool WriteByte(void* base, std::size_t offset, std::uint8_t value);

    void* UserdataMetatable(const TValue& object);
    bool ResolveMetatable(lua_State* L, const TValue& object, TValue* out);
    bool MetatableRead(lua_State* L, const TValue& metatable, const char* name, TValue* out);
    bool MetatableWrite(lua_State* L, const TValue& metatable, const char* name, const TValue& value);

    bool ReadClosureUpvalue(void* closure, bool isC, int index, TValue* out);
    bool WriteClosureUpvalue(void* closure, bool isC, int index, const TValue& value);

    // Registry anchors (defined in ClosureFactory.cpp). Keeps a value reachable from a
    // module-owned table in the engine state so the collector cannot free it.
    bool AnchorValue(lua_State* L, const char* key, const TValue& value);

    void Raise(lua_State* L, const char* format, ...);

    // Entry points. Each follows the C function contract: arguments live at L->base, the
    // return value is a result count.
    int __cdecl HookFunction(lua_State* L);
    int __cdecl RestoreFunction(lua_State* L);
    int __cdecl IsFunctionHooked(lua_State* L);
    int __cdecl HookMetamethod(lua_State* L);
    int __cdecl GetRawMetatable(lua_State* L);
    int __cdecl NewCClosure(lua_State* L);
    int __cdecl CloneFunction(lua_State* L);
    int __cdecl SetReadonly(lua_State* L);
    int __cdecl IsReadonly(lua_State* L);
    int __cdecl MakeReadonly(lua_State* L);
    int __cdecl MakeWriteable(lua_State* L);
    int __cdecl GetNamecallMethod(lua_State* L);
    int __cdecl SetNamecallMethod(lua_State* L);

    // Metamethod cache bit for a name, 0 when the event is not cached by this engine.
    // Ordering is TM_INDEX, TM_NEWINDEX, TM_MODE, TM_NAMECALL, TM_CALL, TM_ITER, TM_LEN,
    // TM_EQ (the eight fast-access events), confirmed by the NAMECALL handler testing
    // bit 3 of the metatable cache byte for __namecall (0x259D7C8).
    std::uint8_t MetamethodCacheBit(const char* name);

    extern const LuaReg kClosureRegs[];
    extern const LuaReg kFactoryRegs[];
    extern const LuaReg kMetatableRegs[];
}

extern "C" void RegisterClosureBridge(lua_State* L);
