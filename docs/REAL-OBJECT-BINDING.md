# Real object binding: engine instance tree into the executor VM

Target: client build `version-2c6fd5e09aaf4cfa`, dump `out/dump/host-52320.pe`
(flat image, file offset == RVA, image base 0x7FF658180000 in the recorded session).
Method: static reads of that image plus the already-recorded runtime probe results in
`docs/OFFSETS.md`. No live client was touched for this pass; anything below marked
"probe" still has to be confirmed in a running client.

The goal is to stop faking `game`/`workspace` with Lua tables and bind the real
`Instance` graph. The short version: the tree walk is solved, the name and children
fields are now code-proven (not inherited from an offsets site), and the engine has no
usable Instance-to-Lua push for our VM, so the wrapper layer has to be ours.

## 1. Bootstrap path to the DataModel

```
*.exe+0x8E16368            -> FakeDataModel*            (static slot, heap pointer at runtime)
FakeDataModel + 0x1F8      -> DataModel*                (real, class name "DataModel")
DataModel + 0x168          -> Workspace*                (class name "Workspace", +0x60 == DataModel)
DataModel + 0x98/0xA0/0xA8 -> services vector begin/end/capacity, 16-byte shared_ptr elements
DataModel + 0x5B8          -> GameLoaded byte (0x1F observed)
```

Confidence: FakeDataModelPointer, FakeDataModelToDataModel, Workspace, GameLoaded and the
services vector were all read live on 2026-11-26 (see `docs/OFFSETS.md`, runtime
verification pass). Two things in the old header are now refuted and must not be used:

- `DataModel + 0x78` is not a children list. The module chain built on it lands in
  `.rdata`.
- `DataModel + 0x440` (site value for ScriptContext) reads 0. ScriptContext is not
  proven for this build and is not needed to walk the tree; only the engine Lua state
  needs it (see section 6).

The services vector at `+0x98` is not the generic Instance children list (section 3).
It is a DataModel-owned list of service `shared_ptr`s. Use it only to find services.

## 2. Instance layout, code-proven

Every offset below is read directly by engine code, so these are not third-party values.

| Field | Offset | Type | Proof |
| --- | --- | --- | --- |
| ClassDescriptor | 0x18 | `ClassDescriptor*` | module + runtime; descriptor+0x8 is the class name `char*` |
| Parent | 0x60 | `Instance*` | runtime (Workspace+0x60 == DataModel) |
| Name | 0x68 | `std::string*` (pointer to the string object) | `0x1C3C180` dereferences `[inst+0x68]` then reads `.size` at +0x10 and `.data` at +0 or heap |
| Children | 0x70 | `ChildrenContainer*` (null when empty) | `0x1C3C180`, container[0]=begin, container[1]=end |
| Primitive | 0x178 | `Primitive*` | recorded, untouched by this pass |

```cpp
struct StringRef { const char* data; size_t size; };          // 16 bytes, passed by pointer

// MSVC std::string, read through Instance+0x68
inline const char* instance_name(void* inst, size_t* out_len) {
    auto s = *reinterpret_cast<unsigned char**>(
        reinterpret_cast<unsigned char*>(inst) + 0x68);
    if (!s) { *out_len = 0; return ""; }
    size_t len = *reinterpret_cast<size_t*>(s + 0x10);
    size_t cap = *reinterpret_cast<size_t*>(s + 0x18);
    const char* p = (cap >= 0x10) ? *reinterpret_cast<const char**>(s)
                                  : reinterpret_cast<const char*>(s);
    *out_len = len;
    return p;
}

struct ChildrenContainer { void** begin; void** end; };       // element stride 16
// element i: ((void**)begin)[2*i] == Instance*, [2*i+1] == shared_ptr control block

inline const char* instance_class(void* inst) {               // never null for live objects
    auto cd = *reinterpret_cast<unsigned char**>(
        reinterpret_cast<unsigned char*>(inst) + 0x18);
    return *reinterpret_cast<const char**>(cd + 0x8);
}
```

Notes that matter for a safe implementation:

- `Children` is a pointer to a container, not an inline vector, and it is null for leaf
  instances. Always null-check before iterating. Do not assume 0x78 is the end pointer
  (that was the old header value and it is wrong for this build).
- Elements are 16-byte `shared_ptr<Instance>`. The raw pointer is the first qword. For
  phase 1 we read it without incrementing the control block; that is safe only while we
  hold a reference to the parent, which the caller does.
- `FindFirstChild` returns a raw pointer with no reference taken, same rule.

## 3. Tree walking without calling the engine

With the three fields above, enumeration is pure memory:

```
children(inst):
    c = *(ChildrenContainer**)(inst + 0x70)
    if c == null: return {}
    n = (c->end - c->begin) / 16
    yield ((Instance**)c->begin)[2*i] for i in [0, n)

find_child(inst, name):            # exact match, first hit
    for ch in children(inst):
        if name_bytes(ch) == name: return ch
    return null
```

That is enough for `GetChildren`, `FindFirstChild`, `WaitForChild` (poll),
`FindFirstChildOfClass`, `FindFirstDescendant` and `GetDescendants` (BFS/DFS in our
code). No engine call, no Lua state, no crash surface beyond the pointer validation
described in section 8.

`IsA` is the exception: a class chain walk needs the base-class link in the descriptor,
which is not proven in this pass. Phase 1 does exact-name compare with a small hardcoded
inheritance map for the classes that matter (Instance, Part/BasePart, GuiObject,
Player). Do not pretend `IsA` is complete until the base link is confirmed.

## 4. Engine functions worth calling anyway

Signatures are x64 `__fastcall`; argument registers rcx, rdx, r8, r9.

### 4.1 FindFirstChild, exact (RVA 0x1C3C180, high confidence)

```cpp
using FindFirstChild_t = void* (__fastcall*)(void* self, StringRef* name);
// returns raw Instance* or null; no refcount, no exception on miss
```

This is the function the reflection layer calls. It also documents the name and children
layout (that is where 0x68/0x70 above come from). It uses a null-safe path: container
null returns 0.

### 4.2 FindFirstChild, recursive (RVA 0x1C3C0A0, medium confidence)

```cpp
using FindFirstChildRec_t = void* (__fastcall*)(void* self, StringRef* name, uint8_t check_pred);
```

Depth-first, calls 4.1 at each level, and when `check_pred` is non-zero it filters hits
through `0xC9A5F0`. Our own recursion is simpler and has no predicate to guess, so use
this only if the filter turns out to be semantically required.

The Lua method body that wraps it is 0x13D7230
(`(lua_State*, shared_ptr<Instance>* out, StringRef* name, bool recursive)`). It is
state-bound, so do not call it.

### 4.3 ClassDescriptor and member lookup (the "by name" machinery)

ClassDescriptor for any instance is `*(void**)(inst + 0x18)`. Layout proven from four
independent call sites (0x48A5380, 0x410DF30, 0x410FD80, 0x4115180):

| Descriptor field | Offset |
| --- | --- |
| class name | 0x08 (`char*`) |
| member map: live count | 0x1E8 (u32) |
| member map: control array | 0x1F0 (`uint32_t*`) |
| member map: node pointer array | 0x1F8 (`MemberNode**`) |
| member map: mask | 0x200 (u32) |
| member map: shift | 0x204 (u8) |

```cpp
using FindMember_t = LookupResult* (__fastcall*)(
    void* map, LookupResult* out, InternedName** key, int insert);
// RVA 0x1C2F7D0, insert: 0 = find only, 1 = insert if missing
// out->missing != 0 means "not found"; out->index is the slot index

struct LookupResult { uint32_t index; uint8_t missing; uint8_t pad[3]; };
struct MemberNode { void* data; InternedName* name; MemberNode* next; };  // 0x18
```

Correct lookup sequence (this is the exact sequence engine registration code uses):

```cpp
InternedName* n = InternName("Name");                 // 0x296B660
void* cd = *(void**)((char*)inst + 0x18);
LookupResult r;
FindMember((char*)cd + 0x1E8, &r, &n, 0);             // key is the pointer to the name pointer
if (r.missing) -> no such member on this class
uint32_t ctrl = *(uint32_t*)(*(char**)((char*)cd + 0x1F0) + 4 * r.index);
MemberNode* node = *(MemberNode**)(*(char**)((char*)cd + 0x1F8)
                                   + 16 * (*(uint32_t*)((char*)cd + 0x200) & ctrl));
```

- `node->name` (+0x8) is the same `InternedName*` we searched for, which is a cheap
  identity check on every lookup.
- `node->data` (+0x0) is the member record (property or method descriptor). Engine
  registration code treats it as an opaque pointer and ORs flag bits into a side map
  keyed by it, so the record is the stable identity of a member.
- The map is null-safe: if `*(uint32_t*)(cd + 0x1E8) == 0`, skip the lookup.

**Open item:** the member record's internal layout (type enum, raw member offset,
getter/setter slots, flags) is not proven from the image. See section 9, probe P2. Until
that is answered, "read/write property by name" cannot be a generic one-liner, so phase 1
ships a whitelist of raw field offsets behind the same interface (section 8).

### 4.4 Name interning (RVA 0x296B660, high confidence)

```cpp
using InternName_t = InternedName* (__fastcall*)(const char* text);   // null-terminated
struct InternedName { std::string text; /* 0x00, size 0x10, cap 0x18 */
                      uint32_t id;       /* 0x20 */ };               // 0x28 total
```

- The intern map object sits at the static slot RVA 0x84DD518 (`**(void***)0x84DD518`).
  This is the same hot global earlier logged with 14014 references, so that open lead is
  now identified as the name intern table. Names are additionally published by id into a
  flat table at RVA 0x8483460 (`InternedName* g_names[0x4000]`, ids capped at 16383,
  id -1 means "do not publish").
- Engine Lua strings cache the same id at byte +0x06 (16-bit, 0x8000 means "not yet"),
  which is why method dispatch can go name -> id -> function with no hashing.
- Use intern before every map lookup. Do not hand-build an `InternedName`.

## 5. Services, Workspace, Players, LocalPlayer

- Workspace: `*(void**)(dm + 0x168)`. Verified live. Also present in the services
  vector, so either route works; prefer the field and assert it appears in the vector.
- Any other service: walk the `+0x98` vector and compare `instance_class` against the
  requested name. This is generic and needs no per-service offsets. Services can be
  subclasses, so compare against the class chain (or accept a short table of known
  subclass names) rather than a single string.
- Players: same walk, class name `"Players"`. There is no verified `DataModel+offset`
  for it in this build, so do not invent one.
- LocalPlayer: **unresolved**. Two viable routes, in order of preference:
  1. Property layer: once the member record is decoded (P2), read the `LocalPlayer`
     property of the Players instance. The property exists on Players, so if P2 lands
     this needs no extra work.
  2. Structural: enumerate Players children (each is a `Player`), and pick the one that
     is also parented under `Players` while its `Character` is in Workspace. This is
     heuristic; do not ship it as the primary route.
  A direct `Players::LocalPlayer` field offset is not established statically here.

## 6. Instance to Lua: what the engine gives us, and why we skip it

The header lists `InstanceBridge::Push` at 0x417A040 as unresolved. This pass refutes
both known candidates:

- 0x417A040 is a `std::shared_ptr<std::vector<...>>` copy/construct helper. It allocates
  48-byte and 40-byte control blocks, fixes refcounts, and copies 16-byte elements. Not a
  Lua push.
- 0x41140D0 increments `L->top` (lua_State + 0x80) by 16, writes `tt = 0`, and checks
  `L->stack_last` (lua_State + 0x60). It is an internal stack-slot push helper, not an
  instance bridge.

So the real `InstanceBridge::Push` remains unidentified for this build. Even if it were
found, it would be useless to us: it pushes into the engine's VM, sets the engine's
Instance metatable (looked up in the target state's registry) and hands back engine
userdata. Our VM is the isolated pristine Luau tree in `iso/`, whose `lua_State` layout
differs from the engine's measured layout (`docs/OFFSETS.md` records global_State at
+0x68, gt at +0x50, stack at +0x70; stock Luau has none of that at those offsets). Any
engine function that touches a `lua_State` would corrupt our state.

Two consequences, both architectural:

1. The userdata, metatable, `__index`/`__newindex`, `__eq`, `__tostring` and the
   child caches are all ours. Nothing is inherited from the engine.
2. Property get/set must never take a `lua_State` argument from our VM. If P2 shows the
   member record is a raw offset plus type, we read memory and convert. If it turns out to
   be a callback that expects a `lua_State`, the only safe way to use it is a scratch
   engine state obtained from `GetLuaStateForInstance` (RVA 0x412F350), used strictly as
   a marshalling buffer and drained before returning, executed on the engine main thread.

## 7. Proposed binding architecture

Four layers, each independently testable. Phase 1 is read-only and has no engine calls at
all after bootstrap.

```
L3  Lua surface (IsoVM)         game, workspace, Instance userdata, methods, properties
L2  wrapper/runtime             handle table, property cache, validation, SEH guard
L1  engine accessors            raw fields (class, name, parent, children) + optional engine fns
L0  bootstrap                   FakeDataModel slot -> DataModel -> Workspace, once per process
```

### L2 handle model

```cpp
struct InstanceHandle {          // lives in C++, one per unique Instance*
    void*  self;                 // raw engine pointer, never owned
    uint32_t refs;               // wrapper references
    uint32_t epoch;              // bumped on invalidation
    char     class_name[64];     // cached at first bind
};

struct LuaInstance {             // the userdata payload inside IsoVM
    InstanceHandle* h;           // null after invalidation
    uint32_t epoch;              // must match h->epoch on every access
};
```

- One handle per `Instance*`, interned in a `unordered_map<uintptr_t, InstanceHandle*>`.
  This gives `__eq` the identity semantics scripts expect (`part == workspace.Part`
  is true for the same object).
- `epoch` is the invalidation mechanism: a destroyed instance leaves a dangling pointer,
  so every access re-validates (section 8) and bumps the epoch when validation fails.
  Scripts that kept a reference get a clean "instance was destroyed" error, not a crash.
- No RAII ownership of `Instance`. We never increment `shared_ptr` control blocks in
  phase 1; we rely on the parent chain staying alive for the duration of a call.

### L2 property router

```cpp
struct PropertySlot { uint8_t kind; uint32_t offset; const char* name; };

Value get_property(LuaInstance*, const char* name, lua_State* L);
void  set_property(LuaInstance*, const char* name, const Value&, lua_State* L);
```

Three backends, tried in order, so phase 1 works today and phase 3 swaps in without
changing the Lua surface:

1. **Direct field table** (phase 1): `Name` -> 0x68 (read/write the std::string),
   `Parent` -> 0x60 (read), `ClassName` -> descriptor+0x8 (read only).
2. **Member record** (phase 3, after P2): generic name -> record -> type/offset -> read or
   write. Preferred for primitives, vectors, CFrame once proven.
3. **Known-offset whitelist**: any property we have already mapped elsewhere in the module
   (humanoid health, part CFrame, transparency) routed through the same interface so a
   script never sees which backend answered.

Anything not covered returns `nil` and logs once per (class, property) pair. Silent nil
for every unknown property is what makes fake-instance environments feel dead.

### L2 method surface, phase 1

```
Instance:GetChildren()            children vector, array of wrappers
Instance:GetDescendants()         our BFS over the same field
Instance:FindFirstChild(name)     our walk, exact match (engine 0x1C3C180 as cross-check)
Instance:FindFirstChildOfClass(c) walk + class compare
Instance:FindFirstDescendant(n)   walk
Instance:IsA(class)               exact class name + hardcoded inheritance map (phase 1)
Instance:GetFullName()            parent chain + names, "." separator
Instance:GetAttribute(s)          nil for now, no attribute map yet
tostring(instance)                "Name" for Name, "ClassName" otherwise
instance.Parent                   read; write gated (see below)
instance.ClassName / .Name        read; Name write gated
game                              DataModel wrapper (class "DataModel")
workspace                         Workspace wrapper
game:GetService(name)             services vector
game.PlaceId                      probe P3, not yet
```

Parent write is deliberately gated in phase 1. A raw store to +0x60 desynchronizes the
children containers on both sides, skips `ChildAdded`/`ChildRemoved`/`AncestryChanged`,
and skips replication. Two acceptable phase 2 routes, pick one after a probe:

- preferred: a real `Instance::SetParent` if it can be located (probe P4 looks for the
  function the Lua `Parent` setter calls);
- fallback: remove from the old container, insert into the new container, write +0x60, and
  accept that no signals fire. Document the limitation in the Lua surface instead of
  pretending it is complete.

Guard working set for phase 1: read-only except explicit setters.

### L3 Lua surface notes

- `game` and `workspace` are real userdata, not tables, so `typeof(game) == "Instance"`
  and `getmetatable(game) == getmetatable(workspace)` behave.
- `game:GetService("Players") == game:GetService("Players")` must be pointer-identical:
  the handle interning table gives that for free.
- `__index` order: methods table -> property router -> attributes -> nil. Never let an
  unknown key fall through to a Lua table lookup, or `game.Foo` becomes writable state.
- Cache the class name string per handle. Scripts call `ClassName` in tight loops, and a
  cached `const char*` avoids a descriptor hop per access.

## 8. Safety rules for every engine read

Phase 1 reads memory the engine owns, from a different VM, possibly on a different thread.
Rules, all cheap:

1. **Thread affinity.** Every engine read and every engine call happens on the engine main
   thread, inside a scheduler step (we already hold TaskScheduler at 0x8DA5D98 and the
   Heartbeat job). Do not touch the tree from our VM worker. If the VM must run per frame,
   run it from the same job that owns the frame.
2. **Pointer validation before dereference.** `inst` must be non-null, 8-byte aligned, and
   `*(void**)inst` (vtable) must fall inside `[image_base, image_base + SizeOfImage)`.
   The recorded DataModel vtable RVA is 0x7114E28; treat the whole image range as valid
   rather than a single vtable.
3. **Descriptor validation.** `cd = *(void**)(inst+0x18)` non-null; `cd+0x8` non-null;
   first 32 bytes printable ASCII and NUL-terminated before using it as a class name.
4. **Container validation.** `c = *(ChildrenContainer**)(inst+0x70)`; if non-null, require
   `c->begin <= c->end`, `(end - begin) % 16 == 0`, and a sane element count bound
   (for example < 200000) before iterating.
5. **Name validation.** `n = *(void**)(inst+0x68)`; size at +0x10 must be < 0x10000 and,
   when cap >= 0x10, the data pointer must be readable.
6. **SEH.** Wrap each batch in `__try/__except`. On a fault, invalidate the handle, mark
   the epoch, log the RVA and class, and continue. A single bad instance must not take the
   VM down.
7. **Existing guard.** Keep `RBX/offset_guard.hpp` behaviour: refuse to start the wrapper
   layer if the bootstrap slots do not resolve to a class name of `DataModel`.

## 9. First verification plan

Ordered cheapest-first. Each step has a pass condition that does not depend on the next.

**P0 - bootstrap (no engine call).** Read `*(void**)0x8E16368`, then `+0x1F8`.
Assert `class_name(dm) == "DataModel"`, `*(void**)(dm + 0x60) == nullptr`,
`class_name(workspace) == "Workspace"`, `*(void**)(ws + 0x60) == dm`.
Fail means the slot moved; stop.

**P1 - first workspace child name (the headline test).** Enumerate
`*(ChildrenContainer**)(ws + 0x70)`. For each element print `class_name` and
`instance_name`. Pass: every element validates under section 8, the count is nonzero, and
the list matches what the same place reports through the engine's own Lua. Get that
reference truth once so the comparison is objective: run
`print(#workspace:GetChildren(), workspace:GetChildren()[1].Name)` in a LocalScript in
the same place and record the numbers. Also verify `FindFirstChild` agrees:
for the first child's name, our walk and engine 0x1C3C180 must return the same pointer.

**P2 - member record layout (unblocks generic properties).** With a live DM and the
intern + map pipeline from 4.3, fetch the `MemberNode` for the query name `"Name"` on
class `Instance`, then dump 0x40 bytes of `node->data`. Read it as 8 qwords and look for:
a qword that is a code pointer inside `.text` (getter candidate), a second one nearby
(setter candidate), a dword equal to 0x68 (the known Name member offset), and a dword with
a small value that looks like a type enum. Repeat for `"Parent"` (0x60) and
`"ClassName"`. If the 0x68/0x60 dwords appear, the record carries raw offsets and the
generic property router is a table lookup plus a type switch. If instead two `.text`
pointers appear in a fixed pair of slots, the record is callback based and section 6
consequence 2 applies.

**P3 - PlaceId.** The place id is known from the place URL, so it is a ground-truth
constant. Scan `dm + [0, 0x800)` dword-aligned for that value (and for GameId). The hit
offset becomes `DataModel.PlaceId`. If nothing matches, PlaceId is served from the
property layer after P2 instead; do not ship a guess. This is the cheapest independent
confirmation that we are reading the same object the client is using, because a fake tree
cannot produce the right number.

**P4 - Parent setter.** Find the function the Lua `Parent` setter calls: locate the
setter slot from P2 for `"Parent"`, or search for a function that writes `[rcx+0x60]` and
touches a children container at `+0x70` on both sides. Confirm with a reparent of a fresh
`Part` under Workspace and by observing `ChildAdded` in a parallel LocalScript. Until
this passes, keep the Lua setter gated.

**P5 - LocalPlayer.** Once P2 works, read `Players.LocalPlayer` through the property
router and compare it against the heuristic player. Agreement on two different places is
enough to retire the heuristic.

## 10. What this architecture can and cannot serve

Can be served with the layers above, no extra engine API:

- the whole tree: class, name, parent, children, descendants, `IsA`, `GetFullName`
- `game`, `workspace`, `game:GetService`, service handles, `Players` handle
- every property whose raw offset or member record we have decoded (numbers, booleans,
  strings, Vector3/CFrame once types are mapped), including scriptable writes
- change detection by polling: `ChildAdded`/`ChildRemoved`/`DescendantAdded`/
  `PropertyChanged` implemented as a per-frame diff of the children vector and a hash of
  watched property values. Slower than real signals, needs no engine internals, and is
  honest about latency. Good phase 2 default.
- `WaitForChild` and `task.wait`-driven loops on top of that polling

Needs deeper engine APIs, out of scope for the tree binding:

- **remote calls** (`RemoteEvent:FireServer`, `InvokeServer`): argument marshalling runs
  through the engine's Lua/network layer with a specific identity. Not reachable from a
  separate VM without either a scratch engine state plus identity plumbing, or a
  reimplementation of the remote packet path. Treat as a separate project.
- **real signal connections** (`Connect` returning an RBXScriptConnection): the engine's
  signal slots hold weak references to Lua closures in the engine state. Bridging them
  means installing a C closure in a real engine state that forwards into our VM queue
  (trampoline), then draining that queue on the engine thread. Phase 3. Polling covers the
  common cases in the meantime.
- **physics and movement**: writing a primitive's CFrame/AssemblyLinearVelocity through
  the property layer gets you the write, but the results only hold if the simulation step
  agrees. Character control and `Humanoid` behaviour are engine state machines; the
  binding can read them and poke fields, it cannot replace them.
- **GUI**: properties of GuiObjects are ordinary reflected properties, so they work once
  the property router exists. Anything that needs a render context (camera rays, viewport
  frames, `ScreenGui` parenting side effects) still depends on the engine doing the
  rendering, which it will, because the objects are real.
- **`Instance.new`**: needs the reflection factory plus a valid parent and a script
  identity. Not covered by any RVA in this report. Do not fake it with a hand-built
  object; a fake instance in a real tree is worse than a missing function.
- **script execution on engine threads** (`getscriptclosure`, `fireclickdetector` style
  identity tricks) is unaffected by this work and stays on the module's existing path.

## 11. Open items, ranked

1. Member record layout (P2). Blocks every generic property and therefore LocalPlayer,
   PlaceId and the `Parent` setter. Highest value probe in this document.
2. `Instance::SetParent` (P4). Without it, reparenting is a documented lie.
3. `Players.LocalPlayer` (P5). Cosmetic if the property router lands, blocking for
   player-aware scripts if it does not.
4. Real `InstanceBridge::Push` RVA. Nice for documentation only; nothing in the design
   needs it.
5. ScriptContext (0x440 refuted). Only matters if we ever need the engine Lua state for
   marshalling, in which case use 0x412F350 instead.

## Appendix: symbol sheet for this pass

| RVA | Role | Confidence |
| --- | --- | --- |
| 0x8E16368 | FakeDataModelPointer slot | runtime verified |
| 0x8DA5D98 | TaskScheduler slot | runtime verified |
| 0x1C3C180 | Instance::FindFirstChild(Instance*, StringRef*) | high, code read |
| 0x1C3C0A0 | Instance::FindFirstChild recursive variant | medium, code read |
| 0x13D7230 | Lua method body for FindFirstChild (do not call) | high, registration read |
| 0x1C2F7D0 | member map FindBucket(map, out, name**, insert) | high, 506/512 match plus three call sites |
| 0x296B660 | InternName(const char*) -> InternedName* | high, code read |
| 0x296B310 | intern worker (map, text), publishes id | high, code read |
| 0x8483460 | InternedName* g_names[0x4000] | high, code read and written by intern |
| 0x84DD518 | name intern map slot (map object pointer) | high, code read |
| 0x412F350 | GetLuaStateForInstance | recorded, untouched |
| 0x41D21D0 | ScriptContextResume | recorded, untouched |
| 0x1BF4F90 | Print(level, fmt, ...) | runtime verified |
| 0x7114E28 | DataModel vtable (validation anchor) | runtime observed |

Refuted in this pass, do not use: 0x417A040 and 0x41140D0 as InstanceBridge::Push
(shared_ptr vector helper and Lua stack slot push respectively), `DataModel+0x78` as a
children list, `DataModel+0x440` as ScriptContext.