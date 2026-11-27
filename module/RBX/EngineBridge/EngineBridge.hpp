#pragma once
// Engine-side signal and fire bridge.
//
// This header is deliberately independent of the module's vendored Luau tree.
// The engine lua_State layout differs from module/Dependencies/Luau2 (see
// docs/ABI-FINDINGS.md and docs/USERDATA-ABI.md), so every field access here is
// raw and checked against the engine layout used by build version-2c6fd5e09aaf4cfa.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <cstdint>
#include <cstddef>
#include <cstdarg>

struct lua_State;

namespace rbxbridge
{
    using LuaCFunction = int(__cdecl*)(lua_State*);

    struct LuaReg
    {
        const char* name;
        LuaCFunction func;
    };

    enum LuaTag : std::uint32_t
    {
        LuaTNil = 0,
        LuaTBoolean = 1,
        LuaTLightUserdata = 2,
        LuaTNumber = 3,
        LuaTVector = 4,
        LuaTString = 5,
        LuaTTable = 6,
        LuaTFunction = 7,
        LuaTUserdata = 8,
        LuaTThread = 9,
        LuaTBuffer = 10
    };

    // Engine TValue: value @0x00, extra @0x08, tt @0x0C.
    struct TValue
    {
        std::uint64_t value;
        std::uint32_t extra;
        std::uint32_t tt;
    };
    static_assert(sizeof(TValue) == 16, "engine TValue must stay 16 bytes");

    // Pseudo-indices used by the engine luaL helpers.
    constexpr int LuaRegistryIndex = -10000;
    constexpr int LuaGlobalsIndex = -10002;

    // Engine lua_State field offsets (docs/OFFSETS.md, docs/ENGINE-CAPI-HTTP.md).
    constexpr std::size_t LStateGlobal = 0x68;
    constexpr std::size_t LStateStack = 0x70;
    constexpr std::size_t LStateBase = 0x78;
    constexpr std::size_t LStateTop = 0x80;
    constexpr std::size_t LStateThreadTag = 0x01; // CommonHeader [0]=memcat [1]=tt [2]=marked

    // Engine global_State.registry. Confirmed from the engine lua_rawgeti/getref
    // body at RVA 0x25506C0, which loads [global + 0x4C48] before the array read.
    constexpr std::size_t GlobalRegistryPtr = 0x4C48;

    // Lua C API entries proven against host-52320.pe.
    constexpr std::uintptr_t RvaLuaLRegister = 0x255FF60;
    constexpr std::uintptr_t RvaLuaLFindTable = 0x2562860;
    constexpr std::uintptr_t RvaLuaPushVfString = 0x2584460;
    constexpr std::uintptr_t RvaLuaPushInteger = 0x254CBA0;
    constexpr std::uintptr_t RvaLuaPushLightUserdata = 0x254CE10;
    constexpr std::uintptr_t RvaLuaVGetTable = 0x256CF00;
    constexpr std::uintptr_t RvaLuaVSetTable = 0x256DE10;
    constexpr std::uintptr_t RvaLuaPCall = 0x254DA60;
    constexpr std::uintptr_t RvaLuaDGrowStack = 0x254B930;

    // Engine fire entry points. Each can be overridden by a compile definition
    // when the client build moves.
#ifndef RBXBRIDGE_FIRE_MOUSE_CLICK_RVA
#define RBXBRIDGE_FIRE_MOUSE_CLICK_RVA 0x3B3CAC0
#endif
#ifndef RBXBRIDGE_FIRE_RIGHT_MOUSE_CLICK_RVA
#define RBXBRIDGE_FIRE_RIGHT_MOUSE_CLICK_RVA 0x3B3CC60
#endif
#ifndef RBXBRIDGE_FIRE_MOUSE_HOVER_ENTER_RVA
#define RBXBRIDGE_FIRE_MOUSE_HOVER_ENTER_RVA 0x3B3E030
#endif
#ifndef RBXBRIDGE_FIRE_MOUSE_HOVER_LEAVE_RVA
#define RBXBRIDGE_FIRE_MOUSE_HOVER_LEAVE_RVA 0x3B3E1D0
#endif
#ifndef RBXBRIDGE_FIRE_PROXIMITY_PROMPT_RVA
#define RBXBRIDGE_FIRE_PROXIMITY_PROMPT_RVA 0x2FC3D70
#endif

    // Optional engine touch entry. Still unresolved for this build (docs/OFFSETS.md),
    // so it stays off unless a caller supplies a proven RVA.
#ifdef RBXBRIDGE_FIRE_TOUCH_INTEREST_RVA
#define RBXBRIDGE_HAS_FIRE_TOUCH_INTEREST 1
#endif

    struct Runtime
    {
        std::uintptr_t base;
        void(__cdecl* luaL_register)(lua_State*, const char*, const LuaReg*);
        const char*(__cdecl* luaL_findtable)(lua_State*, int, const char*, int);
        const char*(__cdecl* pushvfstring)(lua_State*, const char*, va_list);
        void(__cdecl* pushinteger)(lua_State*, int);
        void(__cdecl* pushlightuserdata)(lua_State*, void*);
        void(__cdecl* gettable)(lua_State*, const TValue*, TValue*, TValue*);
        void(__cdecl* settable)(lua_State*, const TValue*, TValue*, TValue*);
        int(__cdecl* pcall)(lua_State*, int, int, int);
        int(__cdecl* growstack)(lua_State*, int);
        bool ready;
    };

    Runtime& GetRuntime();

    inline TValue* StackTop(lua_State* L)
    {
        return *reinterpret_cast<TValue**>(reinterpret_cast<char*>(L) + LStateTop);
    }

    inline TValue* StackBase(lua_State* L)
    {
        return *reinterpret_cast<TValue**>(reinterpret_cast<char*>(L) + LStateBase);
    }

    inline void* GlobalState(lua_State* L)
    {
        return *reinterpret_cast<void**>(reinterpret_cast<char*>(L) + LStateGlobal);
    }

    bool ReadMemory(const void* address, void* out, std::size_t size);
    std::uintptr_t ReadPointer(std::uintptr_t address);
    std::uint32_t ReadU32(std::uintptr_t address);
    std::uint8_t ReadU8(std::uintptr_t address);
    bool IsThreadPointer(std::uintptr_t address);

    bool EnsureStack(lua_State* L, int slots);
    std::ptrdiff_t TopOffset(lua_State* L);
    void SetTopToOffset(lua_State* L, std::ptrdiff_t offset);

    TValue* Argument(lua_State* L, int index);
    int ArgumentCount(lua_State* L);
    bool ArgumentString(lua_State* L, int index, const char** out, std::size_t* length);
    bool ArgumentStringCopy(lua_State* L, int index, char* out, std::size_t capacity);
    double ArgumentNumber(lua_State* L, int index, double fallback);
    bool ArgumentBoolean(lua_State* L, int index);

    bool PushValue(lua_State* L, const TValue& value);
    bool PushString(lua_State* L, const char* text);
    bool PushInteger(lua_State* L, int value);
    bool PushBoolean(lua_State* L, bool value);
    bool PushLightUserdata(lua_State* L, void* value);

    bool GetGlobal(lua_State* L, const char* name, TValue* out);
    bool GetInternal(lua_State* L, const char* name, TValue* out);
    bool GetField(lua_State* L, const TValue* table, const char* key, TValue* out);
    bool GetIndex(lua_State* L, const TValue* table, int index, TValue* out);
    bool SetField(lua_State* L, std::uint64_t table, const char* key, const TValue* value);
    bool SetIndex(lua_State* L, std::uint64_t table, int index, const TValue* value);
    bool NewTable(lua_State* L, TValue* out);
    bool Call(lua_State* L, TValue* funcSlot, int nargs, int nresults);

    bool GetLocalPlayer(lua_State* L, TValue* out);
    std::uintptr_t InstanceFromUserdata(const TValue* value);
    bool InstanceIsClass(std::uintptr_t instance, const char* className);

    int CollectConnections(lua_State* L, const TValue* signal, std::uintptr_t* nodes, int maxNodes);
    bool ConnectionThread(std::uintptr_t node, lua_State** out);
    bool ResolveConnectionHandler(lua_State* L, std::uintptr_t node, TValue* out);
    bool BuildConnectionTable(lua_State* L, std::uintptr_t node, TValue* out);
    bool FireConnectionValues(lua_State* L, std::uintptr_t node, const TValue* args, int argc);

    int __cdecl Noop(lua_State* L);
    int __cdecl GetConnections(lua_State* L);
    int __cdecl GetConnection(lua_State* L);
    int __cdecl FireSignal(lua_State* L);
    int __cdecl GetCallbackValue(lua_State* L);
    int __cdecl ConnectionFire(lua_State* L);
    int __cdecl ConnectionDisable(lua_State* L);
    int __cdecl ConnectionEnable(lua_State* L);
    int __cdecl ConnectionDisconnect(lua_State* L);

    int __cdecl FireClickDetector(lua_State* L);
    int __cdecl FireTouchInterest(lua_State* L);
    int __cdecl FireProximityPrompt(lua_State* L);

    extern const LuaReg kCoreRegs[];
    extern const LuaReg kSignalRegs[];
    extern const LuaReg kFireRegs[];
    extern const LuaReg kPublicRegs[];
}

extern "C" void RegisterSignalsBridge(lua_State* L);