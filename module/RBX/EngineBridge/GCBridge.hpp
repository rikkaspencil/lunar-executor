#pragma once

// Public entry point of the engine GC bridge.
//
// Call once on a live engine lua_State (the same state the executor
// environment registers its libraries on). Registers these globals:
//
//   getgc(includeStrings?)   getreg()
//   getupvalues(f)           getupvalue(f, i)     setupvalue(f, i, v)
//   getconstants(f)          getconstant(f, i)    setconstant(f, i, v)
//   filtergc(type)
//
// Everything reads the engine's real GC page lists and real table/proto
// structures; nothing here uses the vendored Luau structs.

struct lua_State;

extern "C" void RegisterGCBridge(struct lua_State* L);
