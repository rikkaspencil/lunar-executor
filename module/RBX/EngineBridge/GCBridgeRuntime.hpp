#pragma once

// Engine-side runtime helpers for the GC bridge: engine export lookup, stack
// pokes, table construction through the engine's own luaL_register, and raw
// table stores. No Luau headers, no C++ exceptions across the engine boundary.

#include "GCBridgeLayout.hpp"

#include <cstdarg>
#include <cstddef>

namespace gcbridge
{
struct LuaApi
{
    void (*LuaLRegister)(void* L, const char* libname, const void* regs);
    const char* (*LuaLFindTable)(void* L, int idx, const char* name, int sizeHint);
    const char* (*PushVfString)(void* L, const char* fmt, va_list args);
    void (*PushInteger)(void* L, int value);
    int (*GrowStack)(void* L, int slots);
    void (*VSetTable)(void* L, const TValue* table, TValue* key, TValue* value);
    uint8_t* ImageBase;
    bool Ready;
};

// Resolves the engine RVAs once, from GetModuleHandleW(nullptr).
LuaApi& Api();

// Fault tolerant memory probes (SEH based, no C++ objects inside).
bool ProbeRead(const void* address, size_t bytes);
bool ProbeWrite(void* address, size_t bytes);

void* GlobalState(void* L);
void* GlobalsTable(void* L);
void* RegistryTable(void* L); // registry LuaTable*, 0 when unreadable

uintptr_t StackTop(void* L);
void SetStackTop(void* L, uintptr_t top);
int ArgCount(void* L);
const TValue* ArgSlot(void* L, int index); // 1-based, L->base + 16*(index-1)
bool ArgString(void* L, int index, const char** data, uint32_t* length);
bool ArgNumber(void* L, int index, double* out);
bool ArgInteger(void* L, int index, int* out);
void* ArgClosure(void* L, int index);      // TValue payload of a closure argument
bool ArgTable(void* L, int index, TValue* out);

bool EnsureStack(void* L, int slots);
bool PushTValue(void* L, const TValue& value);
void PopValues(void* L, int count);
bool PushString(void* L, const char* text);
bool PushNil(void* L);

// Creates a fresh table through the engine's own luaL_register path. On
// success the table is rooted at the top of the Lua stack (top advanced by one
// slot) and *out holds a copy of its TValue.
bool MakeTable(void* L, TValue* out);

// Removes the temporary _G and _LOADED entries a factory table leaves behind.
void ReleaseFactoryKey(void* L, const char* name);

bool TableSet(void* L, const TValue* table, const TValue& key, const TValue& value);
bool TableSetIndex(void* L, const TValue* table, int index, const TValue& value);
bool TableSetString(void* L, const TValue* table, const char* key, const TValue& value);

bool FindStringKey(const void* table, const char* key, uint32_t length, TValue* out);
bool NilStringKey(void* table, const char* key, uint32_t length);

bool IsCollectableTag(uint32_t tag);
bool IsDefaultGcTag(uint32_t tag);

// Closure / Proto accessors.
bool ClosureIsC(const void* closure);
int ClosureUpvalueCount(const void* closure);
void* ClosureProto(const void* closure);
bool GetClosureUpvalue(const void* closure, int index, TValue* out);
bool SetClosureUpvalue(void* closure, int index, const TValue& value);
bool GetUpvalueName(const void* closure, int index, TValue* out);
int ProtoConstantCount(const void* closure);
bool GetProtoConstant(const void* closure, int index, TValue* out);
bool SetProtoConstant(void* closure, int index, const TValue& value);
int ProtoUpvalueCount(const void* closure);

// GC page walk. visitor returns false to abort.
typedef bool (*GcObjectVisitor)(void* context, void* object, uint32_t tag);

struct GcWalkStats
{
    uint32_t pages;
    uint32_t objects;
    bool truncated;
};

GcWalkStats WalkGcPages(void* L, GcObjectVisitor visitor, void* context);

// Registers { name, function } pairs into the globals of L.
bool RegisterGlobals(void* L, const void* regs);

} // namespace gcbridge
