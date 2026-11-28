# BRIDGE-CLOSURES

Closure, metatable and readonly surface for the engine state, implemented against the
injected Roblox build version-2c6fd5e09aaf4cfa. Everything here talks to the engine ABI
directly; no module Luau header is included by these translation units.

The entry point is `extern "C" void RegisterClosureBridge(lua_State* L)`. It is not called
from task_scheduler.cpp: the Lead wires that call, exactly as with RegisterSignalsBridge.

## 1. Files

| File | Contents |
| --- | --- |
| `module/RBX/EngineBridge/ClosureBridge.hpp` | Offsets, tags, RVAs, shared helper and entry point declarations. |
| `module/RBX/EngineBridge/ClosureHooks.cpp` | hookfunction, restorefunction, isfunctionhooked, hookmetamethod, getrawmetatable, raw table walk, error raise. |
| `module/RBX/EngineBridge/ClosureFactory.cpp` | newcclosure, clonefunction, the C closure factory and the forwarding dispatcher, registry anchors. |
| `module/RBX/EngineBridge/MetatableState.cpp` | setreadonly, isreadonly, make_readonly, make_writeable, getnamecallmethod, setnamecallmethod. |
| `module/RBX/EngineBridge/RegisterClosures.cpp` | RegisterClosureBridge and the registration table. |

`module/Module.vcxproj` gained four ClCompile entries for the files above.

## 2. Verified layout used here

Every number below was read out of the flat dump `out/dump/host-52320.pe` (image base
0x7FF658180000, RVA == file offset) with the disassembly cited. Where this table disagrees
with `GCBridgeLayout.hpp` or with `module/Dependencies/Luau2`, the engine code wins and the
disagreement is called out.

### lua_State

| Off | Field | Evidence |
| --- | --- | --- |
| 0x28 | `namecall` (TString*) | NAMECALL handler 0x259D54F stores the method name: 0x259D803 `mov rax,[r14]` then 0x259D810 `mov [r12+0x28],rax` |
| 0x50 | globals table | `EngineBridge.hpp` (index2addr case -10002) |
| 0x58 | `ci` | 0x254B780, 0x25506C0 |
| 0x70 / 0x78 / 0x80 | stack / base / top | 0x25506C0, 0x254C920, 0x254CBA0 |

Correction: `GCBridgeLayout.hpp` labels 0x28 as the open-upvalue list. In this build open
upvalues are at 0x40 (docs/ENGINE-THREAD-DESIGN.md) and 0x28 is namecall. 0x18 is
`end_ci`, not namecall (docs/ENGINE-THROW-SITES.md), which is why nothing here reads 0x18.

### CallInfo (stride 0x30)

| Off | Field | Evidence |
| --- | --- | --- |
| 0x08 | `func` (StkId, TValue*) | 0x259DF48..0x259DF70, CAPABILITY-RESOLUTION.md:185 |

The forwarding dispatcher uses `ci->func` to identify the closure that is running.

### Closure

| Off | Field | Evidence |
| --- | --- | --- |
| 0x03 | cached Proto maxstacksize | closure build at 0x2550D68 copies `[proto+3]`; luaD_call sizes the frame from it |
| 0x04 | `nupvalues` | 0x2550D65, 0x259D28F |
| 0x06 | `isC` | 0x2550D61 and 0x257B986 write 0 for Lua closures |
| 0x10 | `env` | 0x2550D5D, 0x259D28C |
| 0x18 | `l.p` (Proto*) | 0x2550D73, 0x259D29F |
| 0x20 | `l.uprefs` (TValue array) | 0x2550D95; each entry holds tt 13 + UpVal* |
| 0x28 | `c.f` (lua_CFunction) | 0x254FEE6 family, docs/ENGINE-THREAD-DESIGN.md |
| 0x30 | `c.upvals` | inline TValues behind the header |

### Proto

| Off | Field | Evidence |
| --- | --- | --- |
| 0x03 | `maxstacksize` | luaD_call frame sizing, ENGINE-THROW-SITES.md:357 |
| 0x07 | `nups` | 0x259D2CB compares it against the closure upvalue count while building a closure |

### LuaTable

| Off | Field | Evidence |
| --- | --- | --- |
| 0x03 | `tmcache` | 0x256D35D reads bit 0 for `__index`; 0x259D7C8 reads bit 3 for `__namecall` |
| 0x04 | `lsizenode` | 0x2550729, 0x2582AD6 |
| 0x05 | `readonly` | see section 6 |
| 0x08 | `sizearray` | 0x2550729 |
| 0x10 | `metatable` | 0x256D350 (`__index`) and 0x256E25A (`__newindex`) |
| 0x20 | `array` (TValue*) | 0x2550738, 0x256D015 |
| 0x28 | `node` (LuaNode*, 32 bytes per slot) | 0x2550741, 0x256D028 |

A node is `{TValue value; TValue key;}` and the key tag shares its dword with the 28 bit
chain offset, so it must be masked with 0x0F (0x259D5D3, 0x256D3B6).

### TString, UpVal, userdata

| Off | Field | Evidence |
| --- | --- | --- |
| TString+0x14 | length | 0x25505B8 family, USERDATA-ABI.md |
| TString+0x18 | bytes | same |
| UpVal+0x08 | TValue* v | docs/BRIDGE-GC.md |
| UpVal+0x10 | inline value | same |
| userdata payload-0x08 | encoded metatable, self relative from that slot | USERDATA-ABI.md:84, 0x254FED7..0x254FEE6 |

The userdata metatable decode used by `getrawmetatable` and `hookmetamethod` is
`metatable = (char*)(payload - 8) + *(int64*)(payload - 8)`, because the engine stores
`udatamt[tag] - &slot`. Reading the slot as a pointer is wrong.

## 3. Engine entries called

| RVA | Entry | Used for |
| --- | --- | --- |
| 0x255FF60 | `luaL_register(L, name, regs)` | creating real C closures for newcclosure, and publishing the bridge table |
| 0x2584460 | `luaO_pushvfstring` | pushing strings for error and status values |
| 0x254CBA0 | `lua_pushinteger` | reserved, not on a hot path here |
| 0x256DE10 | `luaV_settable` | writing a metamethod while readonly is temporarily cleared |
| 0x256CF00 | `luaV_gettable` | reading table fields (bridge table lookup) |
| 0x254DA60 | `lua_pcall` | the forwarded call inside a newcclosure wrapper |
| 0x254B930 | `luaD_growstack` | stack growth before pushes |
| 0x2586610 | `luaG_runerror`-style raise | every argument error below |

0x2586610 is proven by the error thunk family at 0x25858C0..0x2585A80. Each thunk loads one
format string with `lea`, sets `rcx = L`, `rdx = format` (plus `r8`/`r9` for `%s` arguments)
and calls 0x2586610, then ends in `int3` because it never returns. The readonly message
"attempt to modify a readonly table" is one of them (string at 0x72C9CD0, thunk at
0x2585A80).

## 4. Function by function

### hookfunction(f, g) -> handle

Two real strategies, chosen by the target's kind:

* Lua closure target, Lua closure replacement: the target closure's `l.p` is saved, the
  replacement's Proto pointer is installed, the replacement's upvalue *values* are copied
  into the target's upvalue slots, and the cached frame size at closure+0x03 is raised to
  the replacement Proto's `maxstacksize` when it is larger. Calls to `f` now execute
  `g`'s bytecode with `g`'s captured values.
* C closure target, C closure replacement: `c.f` is saved and pointed at the replacement's
  `c.f`; up to the target's upvalue count of the replacement's `c.upvals` is copied in.

Returns a light userdata handle. The record also accepts the hooked closure itself in
`restorefunction`.

Accepted:

* Lua to Lua when `replacementProto->nups <= target.nupvalues` (the target closure was
  allocated with at least as many upvalue slots as the replacement wants).
* C to C when the replacement declares no more upvalues than the target owns.
* Any arity: parameter counts do not matter, the engine passes whatever the caller pushed.

Rejected with a clear error, never with silent wrong behaviour:

* `hookfunction: both arguments must be functions`
* `hookfunction: a Lua closure cannot be hooked with a C closure` (and the reverse): a Lua
  closure runs through Proto and a C closure through `c.f`; pretending otherwise would
  either never dispatch or corrupt the frame.
* `hookfunction: replacement Proto declares N upvalues, target closure only owns M`: the
  upvalue array is allocated with the closure and cannot grow, so a larger replacement
  would read and write past the closure.
* `hookfunction: closure has N upvalues, at most 16 are supported`: the record stores the
  original values so a restore is exact; beyond 16 the hook is refused instead of being
  restored partially.
* `hookfunction: this closure is already hooked, call restorefunction first`: no stacking.

Two consequences that are worth knowing before using it:

* Upvalue cells are shared by design in this VM. Transplanting `g`'s upvalues into `f`
  writes through `f`'s UpVal cells, so a sibling closure that captured the same variable
  sees the transplanted value until `restorefunction` puts the saved ones back.
* After the swap the closure reports the replacement's Proto, so `debug.info` source,
  line and name come from `g`, and `getinfo` style introspection shows the hook. That is
  inherent to a Proto swap and is not corrected here.

### restorefunction(handle) / restorefunction(closure)

Restores the saved Proto or `c.f`, the saved frame size byte and every saved upvalue value,
then frees the record. Also accepts a table or userdata, in which case every metamethod hook
recorded for that object's metatable is restored.

### isfunctionhooked(f)

True when a hook record exists for that closure. False for non functions.

### hookmetamethod(object, name, hook) -> original, handle

Resolves the metatable through the table path (+0x10) or the userdata class path
(payload-0x08, self relative). The metamethod must already exist; the original is read with a
raw node walk, so no `__index` of the metatable runs. The field is then written with
`luaV_settable` while the metatable's readonly byte is temporarily cleared, the readonly
byte is put back, and only the negative-cache bit for that event is cleared in `tmcache`.

Returns the original function and a handle. `restorefunction` accepts either.

Notes:

* Instance metatables are shared per class, so patching one patches every instance of that
  class. That is the intended semantics of the surface, not a bug.
* The name must already exist on that metatable. Absent names are refused instead of
  creating a field nothing will ever consult.
* The original is returned as is, whatever its type. A class `__index` is often a table
  rather than a function, so requiring a function here would refuse the most common case.
  A hook that wants to forward has to call the value the way that value expects.

### getrawmetatable(object) -> table | nil

Table metatable, userdata class metatable, or nil for anything with no metatable (including
all non table/userdata values). No `__metatable` honouring, by design.

### setreadonly(t, bool), isreadonly(t), make_readonly(t), make_writeable(t)

They read and write the table readonly byte at `t+0x05` and refuse when the byte is not
readable or writable, raising instead of returning a fake boolean. This mirrors
`lua_setreadonly(L, idx, bool)`.

What it deliberately does not do: the engine's own freeze helper at 0x2582A60 (reached by
`table.freeze` at 0x58C1629; it reads `[t+5]`, compares it with the requested state, writes
`[t+5] = 1` on the freeze path) also performs engine side bookkeeping beyond flipping the
byte: the rest of its body walks the table's node array. `setreadonly` here flips the byte
only, which is exactly what `lua_setreadonly(L, idx, bool)` does. For the executor use case
(make a table writable, mutate it, put it back) that is the desired behaviour, but it is a
difference from `table.freeze` and it is recorded here rather than hidden.

### getnamecallmethod() -> string | nil

Reads `L->namecall` at L+0x28, validates that it is an interned TString (tt 5, length
sane), and pushes that TString as a string value (no copy). nil when the field is empty.
The engine leaves the field in place after a namecall returns, so a stale method name can be
observed outside one; that is engine behaviour, not a bridge decision.

If L+0x28 ever stops holding a string the function raises
`getnamecallmethod: L+0x28 does not hold a string, the namecall field moved` instead of
returning nonsense.

### setnamecallmethod(name)

Interned strings are canonical in this VM, so the argument's TString is published as
`L->namecall` directly, after rooting it in the module registry so a collector pass can
never see a freed string behind the field.

### newcclosure(f) -> function

A real C closure. There is no standalone `lua_pushcclosure` in this image
(docs/ENGINE-CAPI-HTTP.md:164), so the closure is produced by the engine's own registration
path: `luaL_register(L, "__cbridge_factory", {{"f", ForwardDispatch}})`, then the closure is
read back out of that table.

The dispatcher identifies itself through `L->ci->func`, looks the wrapped function up in a
module side table, copies the arguments, rewinds the frame top to `L->base`, pushes the
target plus arguments and calls `lua_pcall(count, MULTRET, 0)`. Results land exactly on the
frame base, which is where a C function must return them from.

Consequences, stated plainly:

* `type(newcclosure(f)) == "function"`, and calling it calls `f` with the same arguments
  and returns all of its results.
* An error raised inside `f` is caught by the protected call and returned as the single
  result value. It does not propagate as a Lua error, because the engine's error raise
  entry (0x2586610) is message-only and re-raising an arbitrary error object is not wired.
* At most 64 arguments are forwarded; beyond that the wrapper returns an explanatory string.

### clonefunction(f) -> function

Same factory and dispatcher as newcclosure, so the result is a distinct callable closure.
It is a forwarding wrapper, not a deep copy: upvalues are those of `f`, shared by reference.
A true clone would need to allocate a Closure object and copy the Proto's upvalue vector,
which no proven engine entry point exposes; the wrapper is what can be built honestly today.

## 5. Memory and lifetime

* Hook records live in fixed module static arrays (64 closure records, 128 metamethod
  records), guarded by SRWLOCKs. No Lua error is raised while a lock is held.
* The forwarding dispatcher's arguments are copied into a C stack buffer before the stack is
  rewound, because growing or rewinding the stack invalidates `L->base`.
* Closures and targets created by newcclosure/clonefunction are anchored in
  `__cbridge_registry` (a module-owned table in the engine globals) so their addresses stay
  valid and the collector cannot free them. That anchor is the one deliberate leak: one
  array entry plus two registry slots per created closure, bounded by 128 forwarders.
* `__cbridge_factory` and `__cbridge_registry` stay visible in the engine globals.

## 6. Why the readonly byte is 0x05

Four independent engine paths agree:

1. `table.freeze` (RVA 0x58C15B0) rejects an already frozen table with
   `cmp byte ptr [rax+5], 0; jne <error>`.
2. `table.isfrozen` (RVA 0x58C1710) returns `movzx edi, byte ptr [rax+5]`.
3. The engine's freeze/unfreeze helper (RVA 0x2582A60) begins by reading `[rdx+5]`,
   compares it with the requested state, then executes `mov byte ptr [rdx+5], 1`.
4. Two raw table mutation paths raise "attempt to modify a readonly table" after
   `cmp byte ptr [<table>+5], 0` (0xCAC2AC and 0x58AF397, both jumping to the message thunk
   at 0x2585A80).

## 7. Build check

Built with its own output tree, no client process started or killed:

```
MSBuild.exe module\Module.vcxproj /nologo /m /v:m ^
  /p:Configuration=Release /p:Platform=x64 /p:PlatformToolset=v143 ^
  /p:OutDir=C:\...\executor-rebuild\module\build_agentHook\ ^
  /p:IntDir=C:\...\executor-rebuild\module\build_agentHook\obj\
```

Result on 2026-11-28: 0 errors, exit code 0, `module\build_agentHook\Lunar-Module.dll`
written with the four new translation units compiled in (ClosureHooks.cpp,
ClosureFactory.cpp, MetatableState.cpp, RegisterClosures.cpp appear in the compile log, and
the DLL contains `__cbridge_factory`, `__cbridge_registry` and `closure_bridge`). The only
warnings in the run came from pre-existing module and dependency sources, none from these
files.

## 8. Live verification

Run each block in the executor after the Lead calls RegisterClosureBridge.

```lua
-- 1. registration
print(type(hookfunction), type(hookmetamethod), type(newcclosure),
      type(getnamecallmethod), type(setreadonly))          --> function x5

-- 2. Lua to Lua hook, exact upvalue shape
local function original(a, b) return a + b end
local function replacement(a, b) return (a + b) * 10 end
local handle = hookfunction(original, replacement)
assert(isfunctionhooked(original) == true)
assert(original(2, 3) == 50)
assert(restorefunction(handle) == true)
assert(original(2, 3) == 5)
assert(isfunctionhooked(original) == false)

-- 3. restored closure still runs its own upvalues
local captured = 7
local function withup() return captured end
local function other() return 1 end
local h2 = hookfunction(withup, other)
assert(withup() == 1)
restorefunction(h2)
assert(withup() == 7)

-- 4. C closure hook
local h3 = hookfunction(print, function(...) return end)
assert(isfunctionhooked(print))
restorefunction(h3)

-- 5. metatable hook and namecall
local old = hookmetamethod(game, "__index", function(self, key)
    if key == "TestProbe" then return 42 end
    return old(self, key)
end)
assert(game.TestProbe == 42)
assert(type(getnamecallmethod()) == "string" or getnamecallmethod() == nil)
restorefunction(game)
assert(game.TestProbe == nil)

-- 6. namecall override inside a hook
local mt = getrawmetatable(game)
local real = mt.__namecall
hookmetamethod(game, "__namecall", function(self, ...)
    if getnamecallmethod() == "GetChildren" then
        return real(self, ...)
    end
    return real(self, ...)
end)
setnamecallmethod("GetChildren")
print(getnamecallmethod())                                  --> GetChildren

-- 7. readonly
local t = { a = 1 }
assert(isreadonly(t) == false)
setreadonly(t, true)
assert(isreadonly(t) == true)
assert(not pcall(function() t.a = 2 end))                   --> engine blocks the write
make_writeable(t)
t.a = 2
assert(t.a == 2)
assert(isreadonly(t) == false)

-- 8. C closures
local f = newcclosure(function(x) return x * 2, "extra" end)
assert(type(f) == "function")
assert(f(21) == 42)
local g = clonefunction(f)
assert(type(g) == "function")
assert(g(5) == 10)

-- 9. rejected shapes must raise, not misbehave
assert(not pcall(hookfunction, print, function() end))       -- C target, Lua replacement
assert(not pcall(hookmetamethod, game, "__nope", function() end))
assert(not pcall(setreadonly, 1, true))
```

If check 7's second assert fails, the readonly offset moved and `isreadonly` will be
raising instead of lying. If check 5 returns nil for `game.TestProbe` the metatable offset
or the tmcache bit mapping moved; both are recorded above so the next build can be
re-anchored from the dump.

## 9. Known limits

* No Lua to C or C to Lua hooking (refused, see section 4).
* No true closure allocation: clonefunction forwards instead of deep copying.
* Errors inside a forwarded call come back as a value, not as a raise.
* The engine freeze helper's GC bookkeeping is not replicated by setreadonly.
* Per object metamethod hooks are keyed by metatable pointer plus name; two objects of the
  same class share one record, so the last original wins for restore.
* Records are statics, so they belong to the module lifetime, not to a script lifetime.
