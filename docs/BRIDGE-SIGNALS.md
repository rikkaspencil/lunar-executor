# Engine signal and fire bridge

Self-contained C++ implementation of the real signal and fire APIs for the
engine Lua state. It does not include the module's vendored Luau tree and it does
not modify `module/RBX/task_scheduler/task_scheduler.cpp`.

## File set

| File | Purpose |
| --- | --- |
| `module/RBX/EngineBridge/EngineBridge.hpp` | Engine ABI constants, TValue layout, runtime function table, shared helper declarations |
| `module/RBX/EngineBridge/BridgeCore.cpp` | Runtime resolution, raw stack access, argument readers, table helpers, instance helpers, local player lookup |
| `module/RBX/EngineBridge/SignalBridge.cpp` | Connection walk, `getconnections`, `firesignal`, connection methods, `getcallbackvalue` |
| `module/RBX/EngineBridge/FireBridge.cpp` | `fireclickdetector`, `firetouchinterest`, `fireproximityprompt` |
| `module/RBX/EngineBridge/Register.cpp` | The single exported entry point and the public registration table |

Every file depends only on `<Windows.h>`, the C++ standard library and
`EngineBridge.hpp`.

## Entry point

```cpp
extern "C" void RegisterSignalsBridge(lua_State* L);
```

The entry is declared in `EngineBridge.hpp` and defined in `Register.cpp`.

Behaviour:

- With a table on top of the Lua stack, all public functions are copied into
  that table and the stack is left unchanged.
- Without a table on top, the entry creates the global table
  `signals_bridge` and registers the public functions there.
- In both cases the internal table `__rbxbridge_internal` is created (or
  extended) first. It holds the C closures, the no-op connection handler and the
  connection methods. The public pass only copies the public names.

Call it once per engine lua_State:

```cpp
lua_newtable(L);                       // only if you want a private table
RegisterSignalsBridge(L);              // fills the table at the top
lua_setglobal(L, "executor_signals");  // optional alias
```

or, for the global-table form:

```cpp
RegisterSignalsBridge(L);              // creates signals_bridge
```

Public names: `getconnections`, `get_signal_cons`, `getconnection`,
`firesignal`, `getcallbackvalue`, `fireclickdetector`,
`firetouchinterest`, `fireproximityprompt`.

## Engine ABI used

### lua_State and TValue

The bridge reads the engine layout directly. It never uses the vendored
`lstate.h` layout, whose `CallInfo` and `global_State` differ from the client.

| Field | Offset | Evidence |
| --- | --- | --- |
| `L->gt` (global table) | 0x50 | module/Dependencies/Luau2 lstate.h, engine lua_pushthread and lua_tothread agree |
| `L->ci` | 0x58 | engine lua_pushinteger and lua_rawgeti bodies |
| `L->global` | 0x68 | engine lua_pushinteger body |
| `L->stack` | 0x70 | engine lua_pushinteger body |
| `L->base` | 0x78 | engine lua_pushinteger body, lua_tothread argument path |
| `L->top` | 0x80 | engine lua_pushinteger body |
| Thread type tag | +0x01 | CommonHeader order `memcat, tt, marked`; engine userdata header at payload-0x10 also has tt at +1 |
| `global->registry` | global + 0x4C48 | engine lua_rawgeti at RVA 0x25506C0 loads `[L->global+0x4C48]`, then reads table size at +8 |

TValue is 16 bytes: `value` at +0x00, `extra` at +0x08, `tt` at +0x0C.
Argument 1 is at `base + 0`; argument n is at `base + 16*(n-1)`. This was
confirmed from the engine's own `lua_tothread` body: for positive index 1 it
addresses `base`, not `base + 16`.

Tags: nil 0, boolean 1, lightuserdata 2, number 3, vector 4, string 5,
table 6, function 7, userdata 8, thread 9, buffer 10. String length is at
`TString+0x14` and bytes at `TString+0x18`.

### Engine C API entries

| RVA | Symbol | Signature used | Evidence |
| --- | --- | --- | --- |
| 0x255FF60 | `luaL_register` | `void(L, const char* libname, const LuaReg*)` | docs/ENGINE-CAPI-HTTP.md, xref from luaopen_string |
| 0x2562860 | `luaL_findtable` | `const char*(L, int idx, const char* name, int hint)` | docs/ENGINE-CAPI-HTTP.md |
| 0x2584460 | `luaO_pushvfstring` | `const char*(L, const char* fmt, va_list)` | docs/ENGINE-CAPI-HTTP.md, called by luaL_error |
| 0x254CBA0 | `lua_pushinteger` | `void(L, int)` | body verified: writes tt=3 double, grows stack |
| 0x254CE10 | `lua_pushlightuserdata` | `void(L, void*)` | body verified: writes tt=2 |
| 0x256CF00 | `luaV_gettable` | `void(L, const TValue* t, TValue* key, TValue* res)` | docs/ENGINE-CAPI-HTTP.md |
| 0x256DE10 | `luaV_settable` | `void(L, const TValue* t, TValue* key, TValue* val)` | docs/ENGINE-CAPI-HTTP.md |
| 0x254B930 | `luaD_growstack` | `int(L, int slots)` | body verified: grows the value stack |
| 0x254DA60 | `lua_pcall` | `int(L, int nargs, int nresults, int errfunc)` | body derives func from `top-(nargs+1)`, runs through rawrunprotected, returns status 0 on success |

Important correction to the earlier docs: `0x254D090` is not callable as
`luaD_call(L, TValue* func, int nresults)`. Its second argument is an integer
argument count, not a stack pointer. The bridge uses `lua_pcall` at
0x254DA60 instead, which takes `(L, nargs, nresults, errfunc)` and protects
the call. This also means a handler that raises a Lua error does not unwind
through the bridge C frame.

### Instance, signal and connection layout

| Item | Offset | Evidence |
| --- | --- | --- |
| Instance ClassDescriptor | +0x18 | docs/REAL-OBJECT-BINDING.md, code-proven |
| Class name string pointer | descriptor + 0x08 | docs/REAL-OBJECT-BINDING.md |
| Instance Name | +0x68 | docs/REAL-OBJECT-BINDING.md |
| Instance Children container | +0x70 | docs/REAL-OBJECT-BINDING.md |
| Instance Primitive | +0x178 | docs/OFFSETS.md |
| Primitive Overlap | +0x1F8 | module/RBX/environment/libs/signals/signals.cpp |
| Instance userdata payload | TValue.value + 0x10, first qword is Instance* | docs/USERDATA-ABI.md and the existing fire code |
| Connection next | +0x10 | module/RBX/update.hpp, signals.cpp walk |
| Connection enabled | +0x20 | module/RBX/update.hpp |
| Connection slot wrapper | +0x30 | module/RBX/update.hpp |
| Connection slot wrapper self | +0x38 | module/RBX/update.hpp |
| Slot wrapper thread | +0x28 | module/RBX/update.hpp |
| Slot wrapper function registry ref | +0x34 | module/RBX/update.hpp |
| Slot wrapper weak object | +0x68, fallback +0x38, legacy +0x48 | module/RBX/update.hpp, signals.cpp |

The engine userdata payload starts at `TValue.value + 16`; the GC header is
16 bytes and the returned payload is header + 0x10, confirmed in
docs/USERDATA-ABI.md.

### Engine fire entries

| Symbol | RVA | Evidence |
| --- | --- | --- |
| `FireMouseClick` | 0x3B3CAC0 | dump-match in module/generated/offset_header.hpp; decompiled signature `(ClickDetector*, float distance, Player*)`, checks `+0xD0` max distance, handles a null player |
| `FireRightMouseClick` | 0x3B3CC60 | dump-match; same body as FireMouseClick with event index 3 |
| `FireMouseHoverEnter` | 0x3B3E030 | dump-match |
| `FireMouseHoverLeave` | 0x3B3E1D0 | dump-match |
| `FireProximityPrompt` | 0x2FC3D70 | string `ProximityPrompt_Triggered` at 0x7375068 is referenced inside this function; callers sit at 0x2FBAE8C and 0x2FBEF86 in the ProximityPrompt code range; it resolves the local player itself and fires the prompt signals |
| `FireTouchInterest` | not used | still unresolved for this build; see the touch section |

The old `module/RBX/update.hpp` values are stale for this client:
`FireMouseClick` 0x3BC8C60 and `FireProximityPrompt` 0x30E9D90 are not the
fire functions in host-52320.pe. The generated header already carries the
correct click value; the prompt value is replaced here.

Every RVA can be overridden at build time:
`RBXBRIDGE_FIRE_MOUSE_CLICK_RVA`, `RBXBRIDGE_FIRE_RIGHT_MOUSE_CLICK_RVA`,
`RBXBRIDGE_FIRE_MOUSE_HOVER_ENTER_RVA`,
`RBXBRIDGE_FIRE_MOUSE_HOVER_LEAVE_RVA`,
`RBXBRIDGE_FIRE_PROXIMITY_PROMPT_RVA`.

## Function reference

### getconnections(signal) -> table

Returns an array of connection tables for every connection currently attached
to the signal.

How it works:

1. Reads `signal.Connect` with `luaV_gettable`.
2. Calls `signal:Connect(noop)` through `lua_pcall` with an internal no-op C
   closure. The returned RBXScriptConnection userdata gives the native
   connection node: first qword of the userdata payload.
3. Walks the circular connection list from `node+0x10`, following `+0x10`
   until it returns to the dummy node. The dummy is therefore never returned.
4. Calls `Disconnect` on the dummy connection.
5. Builds one plain Lua table per node.

Each connection table contains:

| Field | Type | Meaning |
| --- | --- | --- |
| `Enabled` | boolean | current value read from node+0x20 |
| `ForeignState` | boolean | always false for this engine state |
| `LuaConnection` | boolean | always true |
| `Function` | function | handler closure resolved from the slot wrapper registry ref, or the no-op C closure when unresolved |
| `Thread` | thread | owning engine thread when it belongs to the same global state |
| `Object` | lightuserdata | native connection node, used by the methods |
| `Fire` | function | `conn:Fire(...)` |
| `Disable` | function | `conn:Disable()` |
| `Enable` | function | `conn:Enable()` |
| `Disconnect` | function | `conn:Disconnect()` |

The tables are plain tables, not userdata. `typeof(conn)` is `table`, not
`RBXScriptConnection`. Assigning `conn.Enabled = false` does not disable the
connection; call `conn:Disable()`.

The handler closure is resolved by walking the documented slot wrapper chain:
`node+0x30`, then `+0x68`, `+0x38`, `+0x48`, and finally the chain at
`node+0x68 -> +0x08`. The registry reference is read from the weak object at
`+0x34` and resolved through `global->registry` (global+0x4C48).

### getconnection(signal, index) -> table or nil

Same walk, returns one connection table. The index is 1-based.

### firesignal(signal, ...) -> nil

Walks the same connection list and invokes every resolvable handler with the
supplied arguments. It does not create the connection tables, so it is cheaper
than `getconnections` plus a loop.

Each handler is called through `lua_pcall` with `nresults = 0`. The closure is
looked up in the engine registry by the slot wrapper's function reference. A
handler that errors is skipped and the remaining handlers still run.

Limits:

- At most 32 arguments are forwarded.
- A handler whose owning thread belongs to a different global state is skipped.
- This invokes the Lua closures attached to the signal. It does not replay
  engine-internal C++ connections or replicate the signal.

### fireclickdetector(clickdetector, distance?, event?) -> nil

Engine call: `FireMouseClick` at 0x3B3CAC0, or the right-click / hover variants.

Arguments:

- `clickdetector`: Instance of class `ClickDetector` (exact class name checked).
- `distance`: optional number, default 0. The engine checks it against
  `ClickDetector + 0xD0` and fires only when the max distance is greater.
- `event`: optional string, one of `MouseClick` (default),
  `RightMouseClick`, `MouseHoverEnter`, `MouseHoverLeave`.

The local player is resolved with `game:GetService("Players").LocalPlayer`
through `lua_pcall`. When that lookup fails, the engine call receives a null
player pointer. The decompiled click function explicitly handles null by
building an empty weak pointer, so the click still fires and handlers receive
nil instead of a Player.

### fireproximityprompt(prompt) -> nil

Engine call: `FireProximityPrompt` at 0x2FC3D70, one argument, the
ProximityPrompt instance pointer. The class name is checked exactly.

The engine function resolves the local player itself and fires the prompt's
`Triggered` signal plus the service-level `PromptTriggered` event. With no
local player it returns early. It does not take a player argument, so the
bridge passes only the prompt pointer.

### firetouchinterest(partA, partB, toggle?) -> nil

The engine `FireTouchInterest` entry is still unresolved for this build
(docs/OFFSETS.md and docs/VALIDATION.md both reject the old 0x14DAC20 value;
the 0x13EDE10 candidate only matches 140/512 bytes). The bridge therefore uses
the Lua signal path:

1. Reads `partA.Touched` or `partA.TouchEnded` with `luaV_gettable`.
   `toggle` 0 or nil means `Touched`; any truthy value means `TouchEnded`.
2. Walks that signal's connections and fires them with `partB` as the argument.
3. Repeats with `partB`'s signal and `partA` as the argument.

This is what scripts observe: both `Touched` / `TouchEnded` handlers run with
the other part. It does not update the engine's internal touch state, contact
list or physics response. If a proven engine RVA is found later, define
`RBXBRIDGE_FIRE_TOUCH_INTEREST_RVA` before including the header; `FireBridge.cpp`
then calls `FireTouchInterest(overlap, primitiveA, primitiveB, toggle, true)`
before the Lua signal pass. The guarded code reads Primitive at +0x178 and
Overlap at +0x1F8, matching the existing module implementation.

### getcallbackvalue(value, property?) -> function or nil

Cheap callback reader:

- `getcallbackvalue(connectionTable)` returns its `Function` field.
- `getcallbackvalue(signal)` returns the first connection's handler.
- `getcallbackvalue(instance, "PropertyName")` reads the property with
  `luaV_gettable`. If the value is a function it is returned. If the value is
  a signal userdata, its first connection handler is returned.

This covers BindableEvent-style properties only when the engine property read
returns the callback function directly. A dedicated BindableEvent field reader
is not implemented; the engine field offsets for `OnInvoke` / `OnEvent` were
not proven for this build.

### Connection methods

- `Fire(...)`: resolves the handler and calls it through `lua_pcall`.
- `Disable()`: writes 0 to node+0x20.
- `Enable()`: writes 1 to node+0x20.
- `Disconnect()`: writes 0 to node+0x20 and clears the slot wrapper at
  node+0x30. This is an executor-side disconnect, not the engine's full
  disconnect path.

Writes are guarded with `VirtualQuery` plus SEH.

## What works headless

"Headless" here means without a live game player or a running client, not
without the engine lua_State. Registration, stack handling, table construction
and the connection walk are pure engine ABI work and can be exercised by any
engine thread that owns a real signal.

- `RegisterSignalsBridge`: works on any live engine lua_State. It needs a valid
  `L->gt`, `L->ci` and `L->base`, which a C function call always has.
- Table creation, field set/get, integer/string/boolean pushes: no game state
  needed.
- `getconnections` / `getconnection`: need a real RBXScriptSignal userdata and
  its `Connect` method, but no player and no renderer. A test place with a
  script-created signal (for example a BindableEvent) is enough to exercise the
  walk.
- `firesignal`: same, plus a registered handler. It does not need a player.
- `fireclickdetector`: the click path works with a null player by design. The
  engine still fires the click; the handler's player argument is nil.
- `fireproximityprompt`: silently no-ops when the engine cannot resolve a local
  player. This is the engine's own early return, not a bridge failure.
- `firetouchinterest`: the Lua signal pass works without a player. It only
  needs the property read and a connection on `Touched` / `TouchEnded`.
- `getcallbackvalue`: the connection/signal forms work headless; the instance
  property form depends on the engine property read.

## What needs live verification

1. `luaL_register` with a dotted or underscored libname and the exact
   `_LOADED` reuse behaviour on this build. The entry calls it once with the
   combined table, so a failure would be a missing `signals_bridge` global, not
   a partial table.
2. `luaL_findtable` creation of the temporary global table used by
   `NewTable`. The table is deleted from globals immediately after creation.
3. The connection walk on real signals: that the dummy connection node is the
   first qword of the RBXScriptConnection userdata payload and that the list is
   circular through `+0x10`.
4. Handler resolution through the slot wrapper chain, in particular the
   function reference at `+0x34` and the registry pointer at
   `global+0x4C48`, against real connections created by a game script.
5. `firesignal` with handlers that yield. `lua_pcall` cannot resume a yielded
   handler; such a connection is counted as failed and remains connected.
6. `fireclickdetector` with and without a resolvable LocalPlayer, including the
   nil-player path in a real game.
7. `fireproximityprompt` at 0x2FC3D70 with a real prompt and a real local
   player. Confirm the `Triggered` handler runs once, not twice, and that the
   prompt UI/hold state reacts.
8. `firetouchinterest` against a real BasePart pair. Confirm both sides'
   `Touched` / `TouchEnded` handlers run and decide whether the engine touch
   state matters for the target game.
9. `InstanceFromUserdata` against the engine's Instance userdata tag. The
   bridge reads the first payload qword as the Instance pointer, matching the
   existing module fire code; a different wrapper shape would make every
   instance argument resolve to 0.
10. Foreign-state connections. The bridge skips a handler whose thread belongs
    to a different `global_State`; confirm that this does not hide legitimate
    connections in the target executor setup.

## Build check

The four translation units compile and link with MSBuild v143 Release x64 in a
separate project and separate output directories. No main-DLL output is
touched.

```
module\build_agentA\EngineBridge.vcxproj
  OutDir   module\build_agentA\bin\
  IntDir   module\build_agentA\obj_msbuild\
```

Command used:

```
MSBuild.exe module\build_agentA\EngineBridge.vcxproj /nologo /v:minimal ^
  /p:Configuration=Release /p:Platform=x64 ^
  /p:OutDir=<repo>\module\build_agentA\bin\ ^
  /p:IntDir=<repo>\module\build_agentA\obj_msbuild\
```

Result: `EngineBridge.dll` linked with no warnings or errors. The DLL is a
build probe only; the real module consumes the object code by adding the four
`.cpp` files to `Module.vcxproj`.

## Integration notes for the Lead

1. Add the four files to `Module.vcxproj`:
   `RBX\EngineBridge\BridgeCore.cpp`, `SignalBridge.cpp`,
   `FireBridge.cpp`, `Register.cpp`. Add `EngineBridge.hpp` as a header.
2. Call `RegisterSignalsBridge(L)` from the environment registration path,
   after the engine lua_State is live and before scripts run. If the environment
   wants a private table, push a table first; otherwise the entry creates the
   `signals_bridge` global.
3. Do not route this through `Environment->make_global`. That helper belongs to
   the module's own VM wrapper; this bridge is for the engine state.
4. If the client build moves, update the RVA macros in `EngineBridge.hpp`.
   Prefer wiring them to `module/generated/offset_header.hpp` values for the
   click family; the prompt entry is not resolved by offsetctl and needs the
   string anchor or a fresh live check.

## Known limits

- Connection tables are plain tables and have no metatable. Code that checks
  `typeof(conn) == "RBXScriptConnection"` or uses `getmetatable` will not see
  a native type.
- `conn.Enabled = false` is not intercepted. Use `conn:Disable()`.
- `Disconnect()` is an executor-side disable, not the engine's destructor
  path.
- The bridge does not implement `replicatesignal`, `getsignalarguments`,
  `cansignalreplicate` or `getsignalwhitelist`. Those were not part of this
  pass and are independent engine surfaces.
- `firetouchinterest` is script-level only until the engine entry is proven.
- Argument forwarding is capped at 32 values.
- Handler calls are protected with `lua_pcall`; a handler that yields is not
  resumed.
- The connection node pointer stored in `Object` can dangle after the game
  disconnects that connection. The methods revalidate memory before use, but a
  stale node can still resolve to a different object if the allocator reuses
  the block.
