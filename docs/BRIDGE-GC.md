# Engine GC bridge: getgc, getreg, upvalues, constants, filtergc

Status: implemented against the engine's own structures for build
version-2c6fd5e09aaf4cfa (`host-52320.pe`, image base 0x7FF658180000, flat
mapping so RVA equals file offset). Everything below was derived offline from
that image with IDA. No live client was started for this pass, so the code is
compile verified and layout verified, not runtime verified.

## Files

| File | Role |
| --- | --- |
| `module/RBX/EngineBridge/GCBridgeLayout.hpp` | Engine ABI: offsets, TValue/Node/Page structs, tag enum, RVAs |
| `module/RBX/EngineBridge/GCBridgeRuntime.hpp` | Runtime helper declarations |
| `module/RBX/EngineBridge/GCBridgeRuntime.cpp` | Engine export resolution, stack pokes, table factory, table/proto/closure accessors, page walker |
| `module/RBX/EngineBridge/GCBridge.cpp` | The Lua entry points and `RegisterGCBridge` |
| `module/RBX/EngineBridge/GCBridge.hpp` | Public `extern "C" void RegisterGCBridge(lua_State*)` |
| `module/Module.vcxproj` | Two `ClCompile` and three `ClInclude` entries added |

Project integration note: `Module.vcxproj` is also being edited by the parallel
signal/fire bridge agent, and two of its rewrites dropped the two `ClCompile`
lines for this bridge. They are currently present next to the matching
`ClInclude` entries. If they are missing at merge time, add exactly:

```xml
<ClCompile Include="RBX\EngineBridge\GCBridge.cpp" />
<ClCompile Include="RBX\EngineBridge\GCBridgeRuntime.cpp" />
```

`task_scheduler.cpp` was not touched. `EngineBridge.hpp`, `BridgeSupport.*`,
`Register.cpp` and the signal/fire/drawing sources in the same directory belong
to the parallel signal bridge agent; this bridge uses its own `gcbridge`
namespace and its own file names so the two do not collide.

## Interface

```cpp
extern "C" void RegisterGCBridge(struct lua_State* L);
```

Call it on a live engine thread with the state the executor environment is
registered on. It pushes the engine's globals table and calls the engine
`luaL_register` (RVA 0x255FF60) with a NULL library name, which writes each
name into that table, so the functions land as globals:

```
getgc(includeStrings?)  getreg()
getupvalues(f)  getupvalue(f, i)  setupvalue(f, i, v)
getconstants(f) getconstant(f, i) setconstant(f, i, v)
filtergc(type)
```

Registration is idempotent: re-running it overwrites the same global slots.

Engine entries used:

| RVA | Use |
| --- | --- |
| 0x255FF60 | `luaL_register`, used both to register the globals and to allocate result tables |
| 0x256DE10 | `luaV_settable(L, table, key, value)`, the only table store used |
| 0x254B930 | `luaD_growstack(L, slots)` before pushing |
| 0x2584460 | `luaO_pushvfstring(L, fmt, va_list)` for the one empty string |
| 0x254CBA0 | `lua_pushinteger`, resolved but not required at runtime |

There is no standalone `lua_newtable`, `luaH_new`, `lua_setfield` or
`lua_pushlstring` in this image (LTCG inlined them; see
docs/ENGINE-CAPI-HTTP.md), so the bridge does not call one.

## Verified layout

All offsets are from `L` or from the named pointer. Evidence column names the
function that was decompiled to prove the offset.

### lua_State

| Off | Field | Evidence |
| --- | --- | --- |
| 0x03 | status | luaD_call frame setup 0x254D090 |
| 0x04 | memcat | every GCO allocation site |
| 0x10 | stacksize (encoded) | luaD_growstack 0x254B930 |
| 0x14 | size_ci | luaD_call |
| 0x20 | base_ci | luaD_call |
| 0x50 | gt (LuaTable* of globals) | index2addr 0x254B780 case -10002 |
| 0x58 | ci (CallInfo*) | 0x254B780, 0x25506C0 |
| 0x60 | stack_last | 0x254B930 |
| 0x68 | global_State* | 0x254B780 |
| 0x70 | stack | 0x25506C0 |
| 0x78 | base | 0x254C920 (`base + 16*idx - 16`) |
| 0x80 | top | 0x254CBA0 |

CallInfo stride 0x30, `top` at +0x18 (0x25506C0 stack guard), `savedpc` at
+0x20, `nresults` at +0x24.

### global_State

| Off | Field | Evidence |
| --- | --- | --- |
| 0x10 | string table hash array | luaS_newlstr inlined in 0x255FF60 (`hash & (size-1)`) |
| 0x18 / 0x1C | string table nuse / size | same site (`nuse++`, `size-1`) |
| 0x20 / 0x28 | allocator / userdata | newpage 0x25A8E40, luaL_findtable 0x2562860 |
| 0x30 / 0x38 | GCthreshold / totalbytes | 0x2561330 (`totalbytes < threshold` -> step), 0x2575E10 |
| 0x40 / 0x48 / 0x50 | gray / second root list (weak, by analogy with gc.cpp) / grayagain | 0x2575370: `[0x40] = [0x48]`, `[0x48] = 0`, then `[0x40] = [0x50]`, `[0x50] = 0` |
| 0x58 / 0x59 / 0x5A | currentwhite / gcstopped / gcstate | 0x2575E10, 0x2575370 |
| 0x1A8 | `allgcopages` (head of the all-GCO page list) | tail of 0x2575370: `[global+0x300] = [global+0x1A8]`, which is gc.cpp `sweepgcopage = allgcopages` |
| 0x1B0 | `freegcopages[]` array of per-class pages | 0x255FF60 and 0x2562860 allocate through `global + 432 + 8*class` |
| 0x300 | `sweepgcopages` | 0x2575AF0 sweep branch follows `[global+0x300]` |
| 0x4B0 | `allgcopages_cage` | tail of 0x2575370: `[global+0x5F8] = [global+0x4B0]` |
| 0x5F8 | `sweepgcopages_cage` | 0x2575AF0 second sweep list |
| 0x608 | pseudotemp TValue | index2addr cases -10001/-10002 |
| 0x618 | registry TValue | index2addr case -10000 returns `global + 1560` |
| 0x4C48 | direct registry LuaTable* | lua_rawgeti 0x25506C0 reads `[global+0x4C48]` then the table fields |

The two registry slots disagree with each other in principle. `RegistryTable()`
prefers the TValue at 0x618 (the pointer index2addr hands to
`luaL_findtable`) and falls back to the cached pointer at 0x4C48, so getreg
works whichever one the build actually keeps current.

Note for anyone comparing against `module/Dependencies/Luau2/VM/src/lstate.h`:
that header's `lua_State` matches this build, but its `global_State` does not
(it puts GCthreshold at 0x10 and the page lists at 0x2F8/0x5F0). The engine
offsets above are the authority.

### lua_Page (GCO pages)

From `newpage` 0x25A8E40 and `luaM_getpagewalkinfo` semantics:

```
+0x00 listprev      +0x08 listnext     (all-page list)
+0x10 prev          +0x18 next         (per-class free list)
+0x20 pageSize      +0x24 blockSize
+0x28 freeList      +0x30 freeNext
+0x34 busyBlocks    +0x38 padding[8]
+0x40 block data
```

Block count is `(pageSize - 0x40) / blockSize`. Free blocks keep `tt = 0` in
their header, which is exactly how the engine's own `sweepgcopage` skips them
(0x25764C0: `if (v10[1] != 0) ...`). The walker iterates from the first block,
not from `freeNext`, which is safe because every block lies inside the page and
free blocks read as tag 0.

### GCObject header

Byte 0 is the mark byte, byte 1 is the type tag, byte 2 is the memory category:

* `0x2573670` (mark): `v3 = *(byte*)(v1+1)`, `*(byte*)v1 |= 4` before the switch.
* `0x25764C0` (sweep): alive block means `v10[1] != 0`.
* The Proto deserializer writes `p[0] = gcmark`, `p[1] = 14`, `p[2] = L->tt`.

Tags: 0 nil, 1 boolean, 2 lightuserdata, 3 number, 4 vector, 5 string,
6 table, 7 function, 8 userdata, 9 thread, 10 buffer, 11 class, 12 object,
13 upvalue, 14 proto. 6, 7, 9, 11, 12 and 14 are proven by the mark switch
cases; 5 by string construction; 8 by the Udata layout; 13 by `setupvalue`.

### LuaTable

| Off | Field | Evidence |
| --- | --- | --- |
| 0x04 | lsizenode | 0x25506C0, 0x2573670 |
| 0x08 | sizearray | 0x25506C0 array bounds check |
| 0x18 | GC list link | 0x2575370 table walk |
| 0x20 | array (TValue*) | 0x25506C0, 0x2575370 |
| 0x28 | node (LuaNode*) | 0x25506C0, mark/traverse |

LuaNode is 32 bytes: `TValue value` at +0x00, key TValue at +0x10, key tag in
the low 4 bits of the dword at +0x1C, chain offset in the upper 28 bits.

### Closure

From mark case 7 (0x2573670) and the C closure build inside 0x255FF60:

| Off | Field |
| --- | --- |
| 0x04 | nupvalues |
| 0x05 | stacksize |
| 0x06 | isC |
| 0x08 | GC list link |
| 0x10 | env (LuaTable*) |
| 0x18 | l.p (Proto*) or c.debugname |
| 0x20 | l.uprefs (TValue[]) or c.cont |
| 0x28 | c.f |
| 0x30 | c.upvals (TValue[]) |

An L closure upvalue slot holds a TValue with tag 13 and the UpVal pointer as
payload; the value lives at `UpVal+0x08` (`TValue* v`), or in the TValue itself
when the tag is not 13, which is the same fallback `aux_upvalue` uses. UpVal+8
is the standard Luau layout but is the one offset here not independently
decompiled, so the code probes it and falls back instead of trusting it.

### Proto

Taken from the deserializer 0x25781D0 and the interpreter 0x259B710, collected
in docs/PROTO-LAYOUT.md:

```
+0x03 maxstacksize  +0x04 numparams  +0x05 is_vararg  +0x06 flags  +0x07 nups
+0x10 upvalues (TString*[])         +0x18 debugname  +0x20 codeentry
+0x40 source        +0x50 children   +0x70 k (TValue[])  +0x78 code
+0xA8 linedefined   +0xAC sizecode   +0xB4 sizeupvalues  +0xB8 sizek
```

### TString

`+0x14 length`, `+0x18 bytes`, tag 5 at byte 1. The string build inside
0x255FF60 writes exactly these (tt=5, encoded hash at 0x10, length at 0x14,
bytes at 0x18, NUL at 0x18+len).

## What is genuinely traversed

* **getgc** walks the engine's real all-GCO page lists (0x1A8 and the cage list
  0x4B0), reads every live block header, and pushes the object pointer with its
  real tag into a real engine table. No snapshot, no synthetic object list.
* **getreg** returns the engine's actual registry table (TValue at
  global+0x618, fallback pointer at global+0x4C48), not a copy.
* **getupvalues / getupvalue / setupvalue** read and write the closure's real
  upvalue slots, following the UpVal indirection for L closures so the value
  seen is the live one (open upvalues point into the thread stack).
* **getconstants / getconstant / setconstant** read and write the Proto's real
  constant array, so a write is visible to the running bytecode.
* **filtergc** walks the same real page lists and filters by type tag.

## What is approximated or guarded

* **Result table creation** goes through the engine's `luaL_register` with a
  unique temporary name, because there is no standalone table constructor in
  this image. The temporary global and its `_LOADED` entry are removed
  immediately by writing nil into the two nodes (direct node write, no
  metamethod risk). The table itself is a normal engine table allocated by the
  engine's own GCO allocator.
* **Bounds and fault guards**: every pointer that comes from the heap is
  probed with SEH before use, pageSize/blockSize/block counts are range
  checked, the walk stops after 200000 pages or 4 million objects, and each
  Lua entry point is wrapped in `__try/__except` so a bad layout returns no
  results instead of taking the client down.
* **Backwards compatibility of the registry slot**: both registry sources are
  probed at runtime (see above).
* **No write barrier on setupvalue / setconstant.** Values passed from Lua are
  already reachable from the caller's stack at the time of the call, so the
  engine's invariant holds for those inputs; a value synthesised inside C would
  not be safe. This is the standard C API contract, made explicit here because
  the bridge cannot call `luaC_barrier` (it is inlined at every site).
* **filtergc ignores the predicate.** Calling a Lua function from C requires
  `luaD_call`, and this build's `luaD_call` (0x254D090) does not take the
  upstream `(L, func, nresults)` arguments: the only call site at 0x30ECCC0
  sets just `rcx = L` and `edx = nslots` and the body computes
  `func = L->top - 16*(nslots+1)`. The result contract of that variant was not
  proven, so no user callback is invoked. `filtergc(type)` therefore returns
  all live objects of that type.

## Known gaps

1. `getscripts` and `getloadedmodules` are **not implemented**. They need
   `Script` / `ModuleScript` instance resolution from the DataModel, which is
   the instance-bridge work, not this GC layer. `Proto` objects are reachable
   through `filtergc("proto")` if a caller wants the raw chunks.
2. `filtergc` predicates are not evaluated (reason above). Options tables are
   ignored.
3. `getgc` excludes strings by default (`getgc(true)` includes them) and
   always excludes upvalues and protos; ask for those through filtergc.
4. `getconstant`/`setconstant` on a C closure returns nil/false; C closures
   have no Proto.
5. The upvalue name returned by `setupvalue` is the Proto's debug name, or
   the empty string when the closure has no name for that slot.
6. No barrier (see above), no cache invalidation: a script that keeps a
   constant/upvalue pointer across a recompile sees stale data.
7. Everything is compile verified against the shipped image only. A live pass
   should confirm at least: `getgc()` count is stable across two calls,
   `getreg()` returns a table with `_LOADED` in it, and
   `getupvalue(function() local x = 1; return function() return x end end(), 1)`
   reads 1.

## Build check

Both translation units were compiled with the project's own compile line
(extracted from `Module.tlog`: `/std:c++20 /permissive- /EHa /GL /MD /W3`,
all Dependencies include paths) into a scratch `module\build_agentB\`
(disposable, deleted after the check):

```
GCBridgeRuntime.cpp   -> build_agentB\GCBridgeRuntime.obj   exit 0, no warnings
GCBridge.cpp          -> build_agentB\GCBridge.obj          exit 0, no warnings
```

`Module.vcxproj` now lists both sources, so the normal `Module` build picks
them up; nothing else was changed in the project. The main DLL was not linked
here (that is the parent build), and no Roblox client was started or stopped.

## Re-verification recipe

* `mcp__ida__open_database` on `host-52320-flat.pe`, base 0x7FF658180000.
* `index2addr` 0x254B780: registry = `global + 1560` (0x618), globals =
  `L+0x50`, pseudotemp = `global + 1544` (0x608).
* `lua_rawgeti` 0x25506C0: table fields (sizearray +8, node +0x28, array
  +0x20, lsizenode +4) and the cached registry pointer `[global+0x4C48]`.
* `luaC_step` 0x2575E10 plus the atomic tail of 0x2575370: gcstate at +0x5A,
  threshold at +0x30, and `[0x300] = [0x1A8]`, `[0x5F8] = [0x4B0]`.
* `newpage` 0x25A8E40 and `sweepgcopage` 0x25764C0: page header and the
  "free block means tag 0" rule.
* `mark` 0x2573670: object tag switch, Closure and Proto field offsets.
* `luaL_register` 0x255FF60: `_LOADED` / globals creation and the string
  layout written by `luaS_newlstr`.
