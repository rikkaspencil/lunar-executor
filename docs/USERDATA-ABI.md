# USERDATA-ABI

Engine userdata allocation at 0x254FC70: signature, header, tag ids and GC rooting.

Target: `host-52320.pe`, flat image, RVA == file offset, image base 0x7FF658180000.
Runtime address = module base + RVA.
Source of truth: the open IDA database for this image (Hex-Rays plus linear disassembly).
The vendored Luau2 tree is used only to name behaviour, never for offsets.

Confidence markers: **proven** (disassembly read end to end), **high** (disassembly plus the
engine's own call sites agree), **medium** (one call site or one field, semantics inferred),
**open** (not resolved in this pass).

## 0. Verdict

| Question | Answer |
| --- | --- |
| Signature | `void* __fastcall f(lua_State* L, size_t size, int tag)`; rcx = L, rdx = size, r8d = tag, rax = payload |
| Which Luau API is this | The with-metatable form. It always loads `g->udatamt[tag]` and stores it on the object, so it behaves like `lua_newuserdatataggedwithmetatable`, not like plain `lua_newuserdatatagged` |
| Payload pointer | Object header + 0x10. The returned pointer is the payload, not the GC object |
| Header | 16 bytes: colour, tt = 8, memcat, tag, u32 requested size, encoded metatable. There is no vtable |
| Stack effect | Exactly one TValue pushed at L->top, value = header, tt = 8 at slot + 0x0C, then L->top += 0x10 |
| GC | Object is white, allocated through the engine page allocator, no registry entry, no refcount. Only the pushed TValue keeps it alive |
| Tag range | 0..127. The function does no bounds check; negative or >= 128 indexes outside `g->udatamt` |
| Neutral tag | 0, the same tag the engine macro `lua_newuserdata(L, s)` uses. It has no registered metatable in this build |
| Tag for the thread security object | None. L+0x48 points at an engine object read as `[L+0x48]+0x48`, and no userdata tag makes a userdata that object. Tag 47 is SecurityCapabilities, a different 8-byte Lua wrapper |
| Numeric ids constant | No. The 69 class tags are assigned at startup by static initialisers that increment one counter. Read the per-class global at runtime |

## 1. Signature and arguments

```c
// 0x254FC70 .. 0x254FF42
// Win64 __fastcall
void* __fastcall LuaNewUserdata(lua_State* L, size_t size, int tag);
// rcx = L, rdx = size, r8d = tag, rax = payload
```

| Arg | Meaning | Constraints |
| --- | --- | --- |
| L | Live lua_State. Must have a valid `ci` (L+0x58), `top` (L+0x80), `global` (L+0x68) and `memcat` (L+0x04). Main thread or factory thread both work | Null ci or a dead thread faults at 0x254FCB2 |
| size | Payload bytes. 0 is allowed and is not special | > 0x7FFFFFE7 raises (0x254FCDC). Not zeroed |
| tag | Userdata class tag stored at object +3 and used as the index into `g->udatamt` | 0..127. See section 6 for why 128 and 129 must not be passed here |

The function is **proven** to be the tagged-with-metatable form: it reads
`[g + 8*tag + 0x4848]` at 0x254FEDB unconditionally and writes the encoded result to the
object even when the entry is null. The plain `lua_newuserdatatagged` in the vendored source
does not touch a metatable. Treat this as the engine's "new typed userdata" entry point.

The `api_check(tag < LUA_UTAG_LIMIT)` from the source is compiled out here. Nothing in the
function validates the tag.

## 2. Exact behaviour, in order

| RVA | Step | Detail |
| --- | --- | --- |
| 0x254FC86 | GC check | rax = `g->[0x30]` (GCthreshold), compare `g->[0x38]` (totalbytes). If totalbytes >= threshold, call 0x2575E10 (GC step) before allocating |
| 0x254FC97 | Thread barrier | If `L->[0]` bit 2 (value 4) is set: clear it, `L->[8] = g->[0x50]`, `g->[0x50] = L`. This puts the thread back on the gray-again list so the new stack slot is scanned |
| 0x254FCB2 | Stack room | rax = `L->top + 0x10`, compare with `ci->[0x18]` (frame top). If above, call 0x254B930 (luaD_growstack, 1). A zero return raises "stack overflow" (0x254FF22) |
| 0x254FCDC | Size cap | `if (size > 0x7FFFFFE7) luaM_toobig(L)` at 0x254FF3A |
| 0x254FD00 | Size round | aligned = (size <= 0x10) ? size : (size + 15) & ~15; total = aligned + 16 |
| 0x254FD29 | Allocate small | Class byte from the size-class table at 0x7FF6602E75A0, indexed by total. Entries with bit 7 set, or total > 0x400, take the large path. The page class list is at `g + 0x1B0 + 8*class`; a missing page is created by 0x25A96D0. Object sits at page + 0x40 + offset |
| 0x254FDCD | Allocate large | `g->alloc(g->[0x28], 0, 0, total + 0x40)` through the function pointer at `g->[0x20]`. Object sits at block + 0x40. The extra 0x40 is the page or block header |
| 0x254FE58 | Account | `g->[0x38] += total` (totalbytes), `g->[0x3848 + 8*memcat] += total` (memcatbytes) |
| 0x254FE64 | Profiler hook | If `g->[0x668]` is non-null it is called as `(L, object, 0, total, memcat, 8, tag)`. The header is not initialised yet at this point |
| 0x254FE94 | Header | See section 3 |
| 0x254FEE9 | Push | See section 4 |
| 0x254FEFA | Return | rax = object + 0x10 |

Allocation size for a 0x100 request: aligned = 0x100, total = 0x110, heap block = 0x150
(0x40 page header plus 0x110 object). The profiler sees 0x110, not 0x100.

The GC step at 0x254FC92 runs before the object exists, and there is no GC step between the
allocation and the push. The only call in that window is the profiler hook.

## 3. Header: what lands at payload[-0x10 .. -0x01]

| Offset from payload | Size | Value | Source |
| --- | --- | --- | --- |
| -0x10 | 1 | GC colour, low 2 bits of the current white | `g->[0x58] & 3` at 0x254FEAE |
| -0x0F | 1 | 8, LUA_TUSERDATA | immediate at 0x254FEBC |
| -0x0E | 1 | memcat, copied from L+0x04 | 0x254FEC0 |
| -0x0D | 1 | tag, low byte of the int argument | 0x254FED3 |
| -0x0C | 4 | Requested size, u32, unaligned. For 0x100 this is 0x00000100 | 0x254FECA |
| -0x08 | 8 | Encoded metatable: `stored = udatamt[tag] - (&object + 8)`. Decode with `metatable = (char*)(object+8) + stored`. Null table encodes as a negative self-offset, decode gives 0 | 0x254FED7 .. 0x254FEE6 |

There is **no vtable** in the object. The class identity is the tag byte at -0x0D plus the
metatable reached through the -0x08 field. The metatable is the class's table in
`g->udatamt[tag]`, which is where `__index`, `__newindex`, `__namecall`, `__type`
and the direct-access cache live.

Two consequences:

- Reading `*(void**)(payload - 8)` as a pointer is wrong. It is an offset. Add the field
  address to it before dereferencing, and treat 0 as null.
- `payload - 0x10` is the GC object and the pointer the engine's tag checks see. The
  engine's `lua_touserdatatagged` style checks compare the byte at object + 3.

Disassembly excerpt (0x254FE94 .. 0x254FEE6), the header and the push:

```asm
254FE94  mov     rax, [rbx+68h]          ; g = L->global
254FE98  lea     r8,  [rdi+8]            ; &u->metatable
254FEAE  movzx   ecx, byte ptr [rax+58h]  ; current white
254FEB7  and     cl, 3
254FEBA  mov     [rdi], cl               ; u->marked
254FEBC  mov     byte ptr [rdi+1], 8     ; u->tt = LUA_TUSERDATA
254FEC0  movzx   eax, byte ptr [rbx+4]   ; L->memcat
254FEC4  mov     [rdi+2], al             ; u->memcat
254FECA  mov     [rdi+4], ebp            ; u->len = requested size
254FED0  mov     [r8], rax               ; temporary null encoding
254FED3  mov     [rdi+3], r13b           ; u->tag
254FED7  mov     rax, [rbx+68h]
254FEDB  mov     rdx, [rax+r13*8+4848h]  ; g->udatamt[tag]
254FEE3  sub     rdx, r8
254FEE6  mov     [r8], rdx               ; u->metatable, self-relative
```

## 4. Stack contract

The push is at 0x254FEE9:

```asm
254FEE9  mov     rax, [rbx+80h]          ; L->top
254FEF0  mov     [rax], rdi              ; TValue.value = object (header), not payload
254FEF3  mov     dword ptr [rax+0Ch], 8  ; TValue.tt = 8
254FEFA  lea     rax, [rdi+10h]          ; return payload
254FF03  add     qword ptr [rbx+80h], 10h ; L->top += 16
```

Contract:

- The value lands at the old L->top. Slot +0x00 is the header pointer, slot +0x0C is the dword
  tag 8, slot +0x08 is the unused `extra` field and is not written.
- L->top advances by exactly 16. Nothing else on the stack changes.
- The return value is header + 0x10.
- If the stack grew at 0x254FCCF, the stack base and the slot address change but the logical
  delta is still one slot. Do not compare raw pre-call and post-call top pointers across a
  possible growth; compare `top - stack` deltas, or simply read L->top after the call and
  take `L->top - 16` as the slot.
- Do not touch L->top before the call. The function asserts room against `ci->top` and grows
  the stack, it does not pop anything.

## 5. GC behaviour and rooting

What the call does to the collector:

1. It may run a GC step before allocating (0x254FC92). The new object cannot be collected by
   that step because it does not exist yet.
2. It applies the thread barrier (0x254FC97): the calling thread is taken off the black set
   and put back on `g->[0x50]` (gray again). That is what makes the freshly pushed slot
   visible to the next traversal.
3. The object is born white with the current white bits from `g->[0x58]`.
4. There is no registry insert, no reference count, no finalizer registration and no upvalue.
5. The collector is page based in this build. The object header has no per-object `next`
   link, so the object is found through its page, not through a global object list.

The only automatic root is the TValue on the calling thread's stack, below L->top. If that
slot is popped, overwritten, or the thread is reset with a lower top before the next GC
traversal, the object becomes unreachable and is freed at the next sweep. The payload pointer
then dangles, including any copy stored at L+0x48.

Rooting options, in order of safety:

| Root | How | Notes |
| --- | --- | --- |
| Stack slot of a live thread | Leave the value at the slot the call created and keep `L->top > slot` | Cheapest. The thread itself must stay reachable |
| Table or registry | Move or copy the TValue into a table reachable from a root, then never remove it | Survives thread death. `lua_xmove` to a long-lived thread plus `lua_ref` is the usual shape; `lua_xmove` is at 0x254C200, `lua_ref` was not located in this pass |
| Upvalue | Store in a C closure upvalue | Only if you already own such a closure |

What is **not** a root: L+0x48. It is a plain engine pointer field, not a TValue, and the
collector's thread traversal covers the value stack and upvalues. The engine itself reads
`[L+0x48]` as an opaque object (section 7), so a userdata referenced only from there can be
swept while the field still points at it. Keep an explicit Lua reference for as long as the
pointer is installed.

If the tag has a destructor registered in `g->udatagc[tag]`, freeing the object calls it with
the payload pointer. Tag 0 is the neutral choice partly because no engine destructor is
expected there. Using an engine class tag means an engine destructor may run on your buffer
when the object is collected.

## 6. Class and tag ids

### 6.1 How ids are assigned

The engine does not use compile-time tag constants for its classes. There are 69 static
initialisers of the form:

```asm
6281B0  mov     eax, cs:[7FF660E5D0E0h]   ; int g_nextTag
6281B6  inc     eax
6281B8  mov     cs:[7FF660E5D0E0h], eax
6281BE  mov     cs:[7FF66064BA0Ch], eax   ; this class's tag global
6281C4  retn
```

Each runs once, from the CRT C++ initialiser table `__xc_a` (0x7FF65E5B9D58) to `__xc_z`
(0x7FF65E5F7B20), in table order. Every engine call site then loads its class tag from that
global, for example `mov r8d, cs:[7FF66064BA0Ch]` for Vector3. The engine never hardcodes a
numeric tag, which is why this build can shift ids without breaking itself.

The 69 tag globals and the counter itself live in the 0x80D7200 .. 0x8E5E000 region that this
dump filled with 0xFF, so their runtime values cannot be read from the file. The order below
comes from the intact CRT initialiser table.

Id = the counter value when that class's initialiser runs. The counter has no initialiser
anywhere in the image, so it is a zero-initialised static and the first class gets 1. That
base is **medium-high** confidence; if a live read of any tag global is off by a constant,
every id below shifts by that constant.

### 6.2 Ordered tag table (this build)

| id | class | tag global (RVA) |
| ---: | --- | --- |
| 1 | EnumItem | 0x8CE03C0 |
| 2 | ValueCurveKey | 0x8CE0A20 |
| 3 | RotationCurveKey | 0x8CE13B8 |
| 4 | CFrame | 0x8CE13BC |
| 5 | FloatCurveKey | 0x8CE3588 |
| 6 | ClipEvaluator | 0x8CE8B70 |
| 7 | UDim2 | 0x8CED500 |
| 8 | RBXScriptConnection | 0x8CED504 |
| 9 | Vector2 | 0x8CEE570 |
| 10 | Path2DControlPoint | 0x8CF09B8 |
| 11 | Rect | 0x8CF09BC |
| 12 | Color3 | 0x8CF9DD8 |
| 13 | Region3int16 | 0x8D03CA8 |
| 14 | Vector3int16 | 0x8D04148 |
| 15 | Region3 | 0x8D0414C |
| 16 | TweenInfo | 0x8D08390 |
| 17 | internal, not a userdata tag at any call site | 0x8D176F0 |
| 18 | Secret | 0x8D1CE68 |
| 19 | ScopedInstanceIdentity | 0x8D24680 |
| 20 | Ray | 0x8D27950 |
| 21 | OverlapParams | 0x8D440D8 |
| 22 | RaycastParams | 0x8D44670 |
| 23 | WebViewParams | 0x8D53208 |
| 24 | SharedTable | 0x8D56768 |
| 25 | CollectionHandle | 0x8DB97C0 |
| 26 | DateTime | 0x8DBA3B4 |
| 27 | InstanceHandle | 0x8DBA3B8 |
| 28 | PhysicalProperties | 0x8DBA3BC |
| 29 | Vector2int16 | 0x8DBA3C0 |
| 30 | UDim | 0x8DBA3C4 |
| 31 | CellId | 0x8DBA3C8 |
| 32 | NumberSequence | 0x8DBA3CC |
| 33 | ColorSequence | 0x8DBA3D0 |
| 34 | NumberSequenceKeypoint | 0x8DBA3D4 |
| 35 | ColorSequenceKeypoint | 0x8DBA3D8 |
| 36 | NumberRange | 0x8DBA3DC |
| 37 | DockWidgetPluginGuiInfo | 0x8DBA3E0 |
| 38 | PathWaypoint | 0x8DBA3E4 |
| 39 | RaycastResult | 0x8DBA3E8 |
| 40 | CatalogSearchParams | 0x8DBA3EC |
| 41 | Font | 0x8DBA3F0 |
| 42 | AnimationMask | 0x8DBA3F4 |
| 43 | AnimationMaskModifier | 0x8DBA3F8 |
| 44 | AnimationPose | 0x8DBA3FC |
| 45 | ArticulatedJoint | 0x8DBA400 |
| 46 | AnimationContext | 0x8DBA404 |
| 47 | SecurityCapabilities | 0x8DBA408 |
| 48 | Content | 0x8DBA40C |
| 49 | AdReward | 0x8DBA410 |
| 50 | internal, not a userdata tag at any call site | 0x8DE8790 |
| 51 | Instance | 0x8DEC450 |
| 52 | Faces | 0x8DEBA58 |
| 53 | Axes | 0x8DEBB94 |
| 54 | BrickColor | 0x8DEBB00 |
| 55 | PluginDrag | 0x8DEBA5C |
| 56 | Random | 0x8DEBA54 |
| 57 | User | 0x8DEC054 |
| 58 | RBXScriptSignal | 0x8DEBA50 |
| 59 | SharedTableIterator | 0x8DEC400 |
| 60 | Vector3 | 0x84CBA0C |
| 61 | AuroraScriptObject | 0x8DECE8C |
| 62 | AuroraScriptFixedArray | 0x8DEC970 |
| 63 | AuroraScriptStruct | 0x8DECD34 |
| 64 | internal, reflection type id sharing the allocator | 0x8DECB28 |
| 65 | GenericFunction | 0x8DECF84 |
| 66 | Enums | 0x8DECFD8 |
| 67 | Enum | 0x8DECFDC |
| 68 | Object | 0x8DED0C0 |
| 69 | WeakThreadRef::Node | 0x8DED41C |

Names were recovered from the 66 registration calls into 0x407D5C0, which pass the class name
string and the tag global. The three "internal" rows consume an id but are not passed to
0x254FC70 by any engine call site; row 64 is referenced by a Vector3 property table
(LookVector, Magnitude, Normal, Unit) and is likely a reflection type id on the same counter.

### 6.3 Reserved values

| Value | Meaning | Safe to pass to 0x254FC70 |
| --- | --- | --- |
| 0 | Plain userdata. No class registered by the 69 startup initialisers, `udatamt[0]` expected null | Yes, this is the neutral choice |
| 1..69 | Engine classes above | Only when you intend to impersonate that class |
| 128 | UTAG_IDTOR, destructor carried at the end of the payload | No. Outside `udatamt`, the metatable slot is read from `g->[0x4C48]` |
| 129 | UTAG_PROXY | No. Same out-of-bounds read, and `luaB_newproxy` semantics are not what you want |

The bounds matter. The index is `[g + r13*8 + 0x4848]` with r13 sign-extended from the int
argument. Tag -1 reads `g+0x4840`, tag 200 reads `g+0x4E88`. Either can return a garbage
pointer that is then installed as the metatable and dereferenced by the next `__index`.

### 6.4 Practical rule

Never write a numeric tag in module code. Read it:

```c
int TagVector3 = *reinterpret_cast<int*>(base + 0x84CBA0C);
int TagInstance = *reinterpret_cast<int*>(base + 0x8DEC450);
```

Use the table only to know which global to read and to sanity check the result (1..127).

## 7. The capability object at L+0x48

The engine's capability resolver at 0x4120150 starts with:

```asm
4120150  mov     rax, [rcx+48h]   ; L->security
4120154  mov     r8,  [rcx+20h]   ; L->base_ci
4120158  mov     r9,  [rax+48h]   ; security->base capability mask
```

So the engine reads `[L+0x48]` as an opaque pointer and takes the base mask from that
object's +0x48. It does not check a Lua type or tag on it.

Consequences:

- No userdata tag is "appropriate" for the thread security object. The field is not a Lua
  object in the engine's model; it is a C++ object with at least one field at +0x48. Wrapping
  it in a userdata does not make the engine treat it as that class, and the tag only changes
  what Lua sees if the object is ever exposed.
- Tag 47 (SecurityCapabilities) is a real Lua class, but it is a separate 8-byte wrapper used
  by the engine's capability API. It is not the per-thread object at L+0x48, and its payload
  is too small to hold a mask at +0x48 of the header.
- The safe move, already in docs/ENGINE-THREAD-DESIGN.md, is to inherit the parent's pointer:
  `*(u64*)(L2+0x48) = *(u64*)(Parent+0x48)`. Keep the parent alive and do not invent the
  object.

If you still want a userdata-backed fake, the layout must match the read above. Two conventions
are possible and the engine's exact pointer is not settled:

| What you store at L+0x48 | Where the mask must be |
| --- | --- |
| The object header (payload - 0x10) | payload + 0x38, because header + 0x48 = payload + 0x38 |
| The payload | payload + 0x48 |

Probe a live engine thread once to decide which one this build uses:

```c
void* P = *reinterpret_cast<void**>(reinterpret_cast<unsigned char*>(Parent) + 0x48);
if (P) {
    bool PIsUserdata = (reinterpret_cast<unsigned char*>(P)[1] == 8);
    unsigned long long Mask = *reinterpret_cast<unsigned long long*>(
        reinterpret_cast<unsigned char*>(P) + 0x48);
    // PIsUserdata true  -> the engine stores a userdata header, use payload + 0x38
    // PIsUserdata false -> the engine stores a C++ object, use payload + 0x48
}
```

Only the mask is proven. Any other field the engine reads from the security object is unknown,
which is why faking it is a compatibility risk and inheriting is preferred.

## 8. Corrected allocation and rooting

The pattern to replace is a bare call with no tag validation, no stack check and no root:

```c
void* SecurityPayload = NewUserdata(L2, 0x100, 0);
// value is now on L2's stack and can be collected as soon as that slot is lost
```

Corrected, self-contained, with runtime checks and a durable root on the parent:

```c
// host-52320.pe, image base 0x7FF658180000, RVA == file offset.
// Addresses are module base + RVA.

#include <cstdint>
#include <cstring>

struct lua_State;

namespace rbx {
constexpr uint32_t kLuaNewUserdata = 0x254FC70; // void* (__fastcall*)(lua_State*, size_t, int)
constexpr uint32_t kLuaXMove      = 0x254C200; // void  (__fastcall*)(lua_State*, lua_State*, int)

constexpr size_t kTop      = 0x80;  // lua_State
constexpr size_t kStack    = 0x70;
constexpr size_t kSecurity = 0x48;

struct Udata {
    uint8_t  marked;  // +0x00 current white & 3
    uint8_t  tt;      // +0x01 8 = LUA_TUSERDATA
    uint8_t  memcat;  // +0x02 copied from L->memcat
    uint8_t  tag;     // +0x03 class tag
    uint32_t len;     // +0x04 requested size
    int64_t  meta;    // +0x08 metatable, self-relative
};
static_assert(sizeof(Udata) == 16, "Udata header must be 16 bytes");

inline uintptr_t DecodeMeta(const Udata* u) {
    return reinterpret_cast<uintptr_t>(&u->meta) + static_cast<uintptr_t>(u->meta);
}
} // namespace rbx

// Allocates one 0x100 userdata on L2, installs Mask at both candidate offsets,
// and moves the only strong reference to Parent. Returns the payload or null.
void* AllocCapabilityUserdata(lua_State* L2, lua_State* Parent, uint64_t Mask)
{
    auto* base = static_cast<uint8_t*>(GetModuleHandleW(nullptr));
    auto NewUserdata = reinterpret_cast<void* (__fastcall*)(lua_State*, size_t, int)>(
        base + rbx::kLuaNewUserdata);
    auto XMove = reinterpret_cast<void (__fastcall*)(lua_State*, lua_State*, int)>(
        base + rbx::kLuaXMove);

    auto* l2 = reinterpret_cast<uint8_t*>(L2);
    auto* parent = reinterpret_cast<uint8_t*>(Parent);
    if (!l2 || !parent)
        return nullptr;

    // Snapshot logical stack depth, not raw pointers: the call may grow the stack.
    auto* stackBefore = *reinterpret_cast<uint8_t**>(l2 + rbx::kStack);
    auto* topBefore   = *reinterpret_cast<uint8_t**>(l2 + rbx::kTop);
    const size_t depthBefore = static_cast<size_t>(topBefore - stackBefore);

    // Tag 0: plain userdata. Never pass < 0 or >= 128.
    void* payload = NewUserdata(L2, 0x100, 0);

    auto* stackAfter = *reinterpret_cast<uint8_t**>(l2 + rbx::kStack);
    auto* topAfter   = *reinterpret_cast<uint8_t**>(l2 + rbx::kTop);
    const size_t depthAfter = static_cast<size_t>(topAfter - stackAfter);
    if (!payload || depthAfter != depthBefore + 1)
        return nullptr; // stack contract violated, do not keep the pointer

    auto* ud = reinterpret_cast<rbx::Udata*>(static_cast<uint8_t*>(payload) - 0x10);
    if (ud->tt != 8 || ud->tag != 0 || ud->len != 0x100)
        return nullptr;
    if (rbx::DecodeMeta(ud) != 0)
        return nullptr; // udatamt[0] is not null in this process, tag 0 is not neutral

    std::memset(payload, 0, 0x100);

    // The engine reads [L+0x48] then that object's +0x48. Cover both conventions.
    *reinterpret_cast<uint64_t*>(static_cast<uint8_t*>(payload) + 0x38) = Mask;
    *reinterpret_cast<uint64_t*>(static_cast<uint8_t*>(payload) + 0x48) = Mask;

    // Durable root: pop from L2, push on Parent, which is a long-lived engine thread.
    // XMove applies the thread barrier to Parent and ensures stack room.
    if (Parent != L2) {
        XMove(L2, Parent, 1);
        const size_t depthAfterMove = static_cast<size_t>(
            *reinterpret_cast<uint8_t**>(l2 + rbx::kTop) -
            *reinterpret_cast<uint8_t**>(l2 + rbx::kStack));
        if (depthAfterMove != depthBefore)
            return nullptr; // L2 stack not restored, bail out
    }

    // The root is now Parent->top - 16 (TValue, tt = 8). Record its depth and never
    // pop below it while the object must live.
    const size_t rootDepth = static_cast<size_t>(
        *reinterpret_cast<uint8_t**>(parent + rbx::kTop) -
        *reinterpret_cast<uint8_t**>(parent + rbx::kStack));

    // Install the security pointer only after the root exists.
    *reinterpret_cast<uint64_t*>(l2 + rbx::kSecurity) =
        reinterpret_cast<uint64_t>(payload); // or payload - 0x10, see section 7

    (void)rootDepth;
    return payload;
}
```

Notes on the snippet:

- The depth check is deliberately `top - stack`. The stack can be reallocated inside the
  call, so a raw pointer compare would produce false failures on a full thread.
- If `DecodeMeta(ud)` is non-zero, something registered a metatable for tag 0. Pick another
  unused tag only after checking it is below 128 and not in the table above; otherwise treat
  the process as incompatible.
- If XMove fails to restore L2's top, the value may still be on L2 and also referenced by the
  parent. Leaking the reference is safe; using a half-moved stack is not.
- Moving the root to Parent assumes Parent outlives L2 and its top is not reset below the
  slot. If the runner resets the parent between scripts, anchor the value in a registry table
  instead (lua_ref), or re-install the root after each reset.
- Allocating on Parent directly is equivalent and avoids XMove. The only differences are the
  memcat byte and which stack receives the value.

## 9. Failure modes

| Symptom | Cause |
| --- | --- |
| Crash on first `__index` of the new object | Tag has no registered metatable or tag is >= 128, so `udatamt[tag]` is a garbage pointer |
| Engine treats the object as Instance and calls methods on it | Tag 51 was used. An engine class tag is an impersonation, not a neutral type |
| Payload freed while L+0x48 still points at it | Only the stack slot was rooted and the slot was popped or the thread died |
| Heap corruption after `lua_pcall` on the factory thread | L+0x48 was replaced with a fake whose +0x48 is not a valid mask, or the thread had no security object |
| Crash inside an engine destructor when the object is freed | The tag has a destructor in `g->udatagc[tag]` and it ran on your buffer; tag 0 has no engine destructor |
| Wrong object returned as payload | The return value is header + 0x10. `payload - 0x10` is the GC object |

## 10. Confidence

| Claim | Confidence |
| --- | --- |
| Signature and argument order | proven |
| Header layout, size field, tag byte, encoded metatable | proven |
| No vtable, metatable is the class table | proven |
| Push slot, tt = 8 at +0x0C, top += 0x10 | proven |
| Tag bounds are unchecked, >= 128 is out of bounds | proven |
| Tag ids are runtime assigned at startup, 1-based order in section 6.2 | high for order, medium-high for base 0 |
| Class names in section 6.2 | high (registration calls carry the name and the tag global) |
| Tag 0 is neutral in this build | medium (no startup registration uses 0, `udatamt[0]` not readable offline) |
| L+0x48 is an engine object, not a tagged userdata | high (0x4120150 reads +0x48 with no type check) |
| L+0x48 is not a GC root | high by construction (not a TValue); confirm with one live GC probe if it matters |
| Tag 47 SecurityCapabilities is not the thread object | high (8-byte payload, separate API wrapper) |
