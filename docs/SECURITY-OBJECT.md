# The security object behind capability resolution

Status: offline static analysis of the flat dump only. No live client was touched.
Image: `<home>\AppData\Local\Temp\executor-dump\host-52320.pe`
(flat image, file offset == RVA, base 0x7FF658180000). IDA session `host-52320-flat.pe`.
All addresses are RVAs unless written as absolute VAs.
Related documents: `docs/CAPABILITY-RESOLUTION.md`, `docs/ENGINE-THREAD-DESIGN.md`.

Confidence markers: **proven** (disassembly read end to end), **high** (several
independent call sites agree), **medium** (one call site or inferred semantics),
**open** (not resolved in this pass).

## 0. Answers in one line each

| Question | Answer |
| --- | --- |
| Class of the object at `[L+0x48]` | Unnamed in the image (no RTTI). It is a plain C++ heap object, at least 0xA2 bytes, holding identity + capability mask + two `std::shared_ptr` members + one intrusive refcounted pointer. It is not a Lua userdata and not GC traced. |
| Constructor / duplicator | Duplicator is **0x41D4840** `void CopySecurity(lua_State* dst, lua_State* src)`. It is field wise, refcount safe, and requires both threads to already have an object. A constructor was not located (the object is created somewhere off the analysed paths, see section 4). |
| Where the engine attaches it | Not provable in this image. Every engine path that needs it assumes it is already there. The thread factory explicitly does **not** create it. Five thread creation paths call the duplicator immediately after the factory. See section 4 for what was ruled out. |
| Is a raw clone (memcpy 0x80) sufficient | **No.** Four defects: wrong size, two `shared_ptr` members not counted, one intrusive refcount not counted, and the engine's own copy helper needs a valid destination first. |
| Minimal safe fix | Do not clone. Point the child at the parent's object, keep the parent alive, and stamp `Proto+0x28`. Section 6. |

## 1. What consumes the object

The base mask is not a property of the thread struct. It is a field of a separate
heap object addressed through `lua_State+0x48`.

### 1.1 Resolver 0x4120150 (proven)

    caps(L):
        S    = *(QWORD*)(L + 0x48)          ; no null check
        base = *(QWORD*)(S + 0x48)
        for (ci = L->ci; ci > L->base_ci; ci -= 0x30)
            if (ci->func tag == 7 && closure->isC == 0)
                prov = closure->p + 0x28
                prov = prov + *(QWORD*)prov         ; p-f decode
                return base & *(QWORD*)prov
        return base

Callers of note: the Instance `__newindex` guard 0x410F5E0 (throws "lacking capability
Basic"), 0x41201A0 (the lazy wrapper used by the 0x38 CapabilitySet), and 24 more.

### 1.2 Thread holder variant 0x41204B0 (proven)

Same base mask, but reached from a holder (`*(QWORD*)(holder+0x18) == L`) and it also
touches two further members of the same object:

    v2 = *(QWORD*)(holder + 0x18)      ; L
    v4 = *(QWORD*)(v2 + 0x48)          ; S
    v5 = *(QWORD*)(v4 + 0x48)          ; base mask, then ANDed with the Proto provider
    if (v5 & 0x800) return 1
    else return sub_0x4120200(&S->shared_ptr_at_0x88, script);

The `shared_ptr` is read as the pair `S+0x88` (pointer) and `S+0x90` (control block), and
the control block is touched at `+0x0C` (increment) and `+0x08`/`+0x0C` (release), which is
an MSVC `_Ref_count_base` layout. 0x4120200 then walks Instance parents and class
descriptors, so the pointed-to object is script/Instance shaped.

### 1.3 Identity field (proven)

`S+0x30` is a 4 byte enum in the range 1..0xD. Two consumers:

- 0x41D21D0 (the scheduler job) calls `sub_0x1C31460((DWORD*)(S+0x30))` and tests bit 3 of
  the result (`& 8`). The mapper 0x1C31460 is a 13 way switch returning packed
  "security level" constants, for example identity 7/8 -> 0x200000000000003F,
  identity 9/0xD -> 0xC, default 0.
- 0x41D7250 copies 24 bytes from `S+0x30` and passes them, the mask from `S+0x48`, and `L`
  to 0x1C31520, which builds a 0x38 byte "security token" (mask with its low byte replaced
  by the mapped level). That token is what the native call gate uses.

Because identity lives at `S+0x30` and the capability mask at `S+0x48`, the old module
recipe that wrote identity 8 into the thread's extra space never touched either field.

## 2. Layout of the object at [L+0x48]

Nothing in the image names the class: there is no RTTI (no `.?AV` type descriptors at all)
and no C++ vtable is read from the object by any of its consumers, so this is a plain data
class, not a polymorphic one. Size is at least 0xA2 (the duplicator copies a byte at +0xA1)
and is almost certainly 0xA8 (0xA1 rounded to 8). No allocation site was found, so the exact
size stays **open**.

| Offset | Type | Meaning | Evidence |
| --- | --- | --- | --- |
| +0x00..+0x2F | ? | not read or written by any code found in this pass | absence of hits in 0x4120150, 0x41204B0, 0x41D4840, 0x41D7250, 0x41D50A0 |
| +0x30 | u32 | identity / security level enum, 1..0xD | 0x1C31460 switch; 0x41D7250 copies it; 0x41D50A0 compares it |
| +0x34 | u32 | unknown, part of the same 24 byte block | copied with the block at 0x41D7250 |
| +0x38 | u64 | part of the "same security?" triple | 0x41D50A0 reads `S+0x38` |
| +0x40 | u64 | part of the same triple, copied by the duplicator | 0x41D4840 line for `+64`; 0x41D50A0 |
| +0x48 | u64 | **base capability mask** | 0x4120150, 0x41204B0, 0x41D4840, 0x41D7250 |
| +0x50..+0x5F | ? | not touched by the duplicator | 0x41D4840 |
| +0x60 | ptr | intrusive refcounted object, count at `target+0x20` | 0x41D4840 |
| +0x68 | ptr | `shared_ptr` payload | 0x41D4840 |
| +0x70 | ptr | `shared_ptr` control block, count at `cb+0x0C` | 0x41D4840 |
| +0x88 | ptr | second `shared_ptr` payload, handed to the sandbox check | 0x41204B0, 0x41D4840 |
| +0x90 | ptr | second `shared_ptr` control block | 0x41204B0, 0x41D4840 |
| +0xA1 | u8 | fixed up from the source object on copy | 0x41D4840 |

The three members at +0x60, +0x68/+0x70 and +0x88/+0x90 are the reason a byte copy is not
equivalent to the engine's own copy.

## 3. The duplicator: 0x41D4840

```c
// RVA 0x41D4840, 334 bytes
// __fastcall(void* dst_L, void* src_L)
void CopySecurity(lua_State* dst, lua_State* src)
{
    if (dst == src) return;
    S* d = dst ? *(S**)((char*)dst + 0x48) : 0;   // no null check on either
    S* s = src ? *(S**)((char*)src + 0x48) : 0;

    // shared_ptr at +0x68/+0x70, taken properly
    if (s->p70) { p = s->p68; ++*(int*)(s->p70 + 0x0C); }
    else p = 0;
    old = d->p70;
    d->p68 = p; d->p70 = s->p70;
    if (old && --*(int*)(old + 0x0C) == 1) ((void(*)(void*))*(void**)(*(void**)old + 8))(old);

    // intrusive pointer at +0x60, count at target+0x20
    if (&d->p60 != &s->p60) {
        if (--*(int*)(d->p60 + 0x20) == 1) free_target(d->p60);
        d->p60 = s->p60;
        ++*(int*)(d->p60 + 0x20);
    }

    d->mask40 = s->mask40;      // +0x40
    d->caps   = s->caps;        // +0x48

    // shared_ptr at +0x88/+0x90
    if (s->p90) { q = s->p88; ++*(int*)(s->p90 + 0x0C); }
    else q = 0;
    old2 = d->p90;
    d->p88 = q; d->p90 = s->p90;
    if (old2 && --*(int*)(old2 + 0x0C) == 1) ((void(*)(void*))*(void**)(*(void**)old2 + 8))(old2);

    d->byteA1 = s->byteA1;      // +0xA1
}
```

Properties that matter for us:

1. It is a **field wise copy into an existing destination object**. It never allocates, so it
   cannot be the attach function.
2. It **takes a reference** on `+0x70`, `+0x90` (control block `+0x0C`) and `+0x60`
   (target `+0x20`). A memcpy copies the pointers without the counts.
3. It **releases** the destination's previous values. A clone whose pointers are garbage or
   zeroed inconsistently will therefore be decremented, and `+0x60 == 0` faults
   (`--*(int*)(0 + 0x20)`), so "zero then copy" is not safe either.

Call sites, all immediately after a thread creation:

| Call site | Function | Shape |
| --- | --- | --- |
| 0x41D4B36 | 0x41D4990 | create thread, then `CopySecurity(newL, CurrentThread())`, then push the bound script closure |
| 0x41D52DE | 0x41D50A0 | compares source and destination security first (`+0x30`, `+0x38`, `+0x40`), then copies only if different |
| 0x41D6586 | 0x41D62C0 | create thread, copy, run a callasync body |
| 0x41D7BAB | 0x41D7A20 | take a thread from the script's queue, else create one, then copy from the script thread |
| 0x426F83A | 0x426F400 | create thread, copy, hand to the runner |

## 4. Where the engine attaches the object (open, with what was ruled out)

### 4.1 What is proven

- The thread factory 0x41D73E0 allocates a 136 byte state, zeroes `+0x00..+0x87` with
  `movups`, writes the documented fields, and copies exactly one inherited qword:
  `mov rax,[rbx+50h]; mov [rdi+50h],rax` at 0x41D7919 / 0x41D791D. `+0x48` stays zero.
- The other thread creator, 0x58F7DC0 (`coroutine.create`), does not touch `+0x48` either.
- Every consumer dereferences `[L+0x48]` with no null check, including on threads it just
  created itself: 0x41D7250 at 0x41D729A, 0x40FA370, 0x41D21D0, and the duplicator's five
  call sites. So in a healthy engine the field is non zero before any script runs.
- Therefore something installs it between "state allocated" and "first use", and that
  something is **not** an 8 byte store to `[L+0x48]` anywhere in the analysed image.

### 4.2 What was searched and came back empty

| Search | Scope | Result |
| --- | --- | --- |
| `mov [reg+0x48], reg64` (all 4 REX variants, all modrm, disp8) | whole `.text` | 12,656 hits, none in the 12 factory callers, none in the 18 callers of 0x41D45F0 |
| `or/and/add [reg+0x48]` | thread creation paths | not present (no OR style mask update either) |
| 16 byte stores at `[reg+0x40]` (`movups`, `movdqu`) | the 12 factory callers | none |
| `mov [reg+0x48], imm` | whole `.text` | none |
| RTTI name for the class | whole image | no RTTI at all |

The one place an engine writer of `+0x48` would have to live is the code that turns a
`Script` instance into a runnable thread: 0x41D45F0 (create, bind, schedule) and its 18
callers, and the scheduler job 0x41D21D0 itself. None of them writes the field; 0x41D45F0
creates the thread, pushes the bound closure with 0x40EDAF0, and schedules with 0x41D21D0.

### 4.3 The two surviving explanations

1. The field is written with a **16 byte store at `[L+0x40]`** by code that also writes the
   neighbouring qword, in a function that IDA did not treat as a function (a cold block or a
   jump table target inside an analysed range). A scan restricted to start-of-function hits
   would miss it.
2. The object is installed by an **engine C++ wrapper** around the factory (a function that
   calls 0x41D73E0 and then a small helper we did not attribute), and that helper is one of
   the ones that reads `[L+0x48]` first.

Both are consistent with the observable behaviour and neither changes the practical answer:
**on a factory created thread we have to install the field ourselves, because the factory
does not.**

Confidence that the factory leaves `+0x48` null: **high** (assembly, and the module's live
observation matches).

## 5. Is a clone sufficient? (Q3)

No, not in the form used today (lua_newuserdata 0x80 + memcpy 0x80).

| Defect | Detail |
| --- | --- |
| Size | The object is at least 0xA2 bytes. A 0x80 byte payload is 0x22 bytes short. Any read of `+0x88` (0x41204B0) or `+0xA1` (0x41D4840) lands past the allocation, in the next heap block or in the userdata header of the next cell. |
| Two `shared_ptr` members | `+0x68/+0x70` and `+0x88/+0x90` are copied as raw pointers. The control blocks are not incremented, so the target can be destroyed while the clone still references it, and a path that releases the clone decrements a count it never owned. |
| One intrusive pointer | `+0x60` has its count at `target+0x20`. Same problem, plus `CopySecurity` faults on a null `+0x60`. |
| Uninitialised tail | lua_newuserdata does not zero the payload. Bytes `+0x80..+0xA7` of the clone (including `+0xA1`) are allocator garbage. The copy stops at 0x80, so they stay garbage. |
| Identity is fine | `+0x30` is inside the 0x80 bytes, so identity and the mask are copied correctly today. This is why the clone "works" at boot and only the capability gate complains. |

So a clone has to be **0xA8 bytes, zeroed, memcpy'd from a valid source, with three
reference counts taken once and never released**. Anything less is a latent
use-after-free or a stale count.

## 6. Minimal safe way to give a factory thread full capabilities (Q4)

### 6.1 Preferred: share the parent object, do not clone

The parent here is the engine main state, which lives for the process lifetime, so an
uncounted alias is safe and costs nothing. This is also what the engine itself does between
related threads (0x41D50A0 skips the copy when the descriptors already match).

```cpp
// L2 = state from 0x41D73E0, parent = engine main thread
static constexpr uint64_t kSecOff   = 0x48;
static constexpr uint64_t kMaskOff  = 0x48;

static bool AttachSecurityShared(uint64_t L2, uint64_t parent)
{
    if (!L2 || !parent) return false;
    uint64_t S = *reinterpret_cast<uint64_t*>(parent + kSecOff);
    if (!S) return false;                                 // parent has none: bail out
    *reinterpret_cast<uint64_t*>(L2 + kSecOff) = S;       // uncounted alias
    return true;
}

static void GrantMaxCaps(uint64_t L2)
{
    uint64_t S = *reinterpret_cast<uint64_t*>(L2 + kSecOff);
    if (S) *reinterpret_cast<uint64_t*>(S + kMaskOff) = ~0ull;   // whole process pays for it
}
```

If widening the shared object is unacceptable (it also widens the parent), skip
`GrantMaxCaps` and rely on the per chunk provider alone, which is the correct layer anyway.

### 6.2 The actual fix for "lacking capability Basic"

The base mask is only half of the product. The resolver returns
`base & *(Proto+0x28 provider)` and a loader built Proto leaves `+0x28` at its null
encoding, so the product is zero no matter what the base mask says. A clone with the right
mask therefore still throws. Stamp the provider as already described in
`docs/CAPABILITY-RESOLUTION.md` section 8.2, on every Proto in the closure's tree, and do
it immediately before each run because the engine may rewrite it.

### 6.3 Fallback: independent clone, done correctly

Only if the thread must not share the parent's object.

```cpp
static constexpr size_t kSecSize = 0xA8;   // 0xA2 used, rounded up; exact size unproven

static uint64_t CloneSecurity(uint64_t parent)
{
    uint64_t src = *reinterpret_cast<uint64_t*>(parent + 0x48);
    if (!src) return 0;

    uint8_t* dst = static_cast<uint8_t*>(::VirtualAlloc(
        nullptr, kSecSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!dst) return 0;

    memcpy(dst, reinterpret_cast<void*>(src), kSecSize);

    // take one reference on each embedded owner, and never release it
    uint64_t cb = *reinterpret_cast<uint64_t*>(dst + 0x70);
    if (cb) _InterlockedIncrement64(reinterpret_cast<long long*>(cb + 0x0C));
    cb = *reinterpret_cast<uint64_t*>(dst + 0x90);
    if (cb) _InterlockedIncrement64(reinterpret_cast<long long*>(cb + 0x0C));
    uint64_t in = *reinterpret_cast<uint64_t*>(dst + 0x60);
    if (in) _InterlockedIncrement64(reinterpret_cast<long long*>(in + 0x20));

    return reinterpret_cast<uint64_t>(dst);
}

static bool AttachSecurityClone(uint64_t L2, uint64_t parent)
{
    uint64_t dst = CloneSecurity(parent);
    if (!dst) return false;
    *reinterpret_cast<uint64_t*>(L2 + 0x48) = dst;
    *reinterpret_cast<uint64_t*>(dst + 0x48) = ~0ull;   // mask on the clone only
    return true;
}
```

Rules that go with this path:

- Do **not** call 0x41D4840 on a hand made clone as a shortcut: it assumes a non null,
  fully constructed `+0x60` and will decrement counts on whatever is there.
- The object is **not** a Lua userdata and is **not** traced by the GC: no consumer uses a
  write barrier, and the duplicator is plain C++ copy logic. Do not allocate it with
  `lua_newuserdata`; if you do, it must stay rooted (main thread stack or the registry)
  or the collector will hand the memory back while `L+0x48` still points at it.
- Do **not** let the child thread be collected while a clone is attached: if the engine frees
  `[L+0x48]` on thread teardown, a module heap pointer would be passed to the engine
  allocator. Either keep the handle pair alive for the process lifetime (what the module
  already does) or allocate the clone from the engine pool so a free is at least legal.
  The destructor path was not located, so this stays a documented hazard.
- `+0x30` (identity) and `+0x40`/`+0x48` come along with the memcpy. Nothing else in the
  range 0x00..0x2F is read by any consumer found in this pass, so copying it verbatim is
  harmless.

### 6.4 Where not to root things

The object itself needs no GC root. What must stay alive is (a) the parent state while it is
aliased, (b) the two shared_ptr targets and the `+0x60` target, whose counts the clone
holds, and (c) the chunk's Proto provider blob (`g_proto_caps`) for as long as any closure
can run.

## 7. Validation

Offline only, no client. The static claims in section 3 and 6.3 can be re-derived with:

```python
import idaapi, ida_hexrays
B = idaapi.get_imagebase()
print(ida_hexrays.decompile(B + 0x4120150))   # resolver, reads [[L+0x48]+0x48]
print(ida_hexrays.decompile(B + 0x41204B0))   # holder resolver, S+0x48 and S+0x88/0x90
print(ida_hexrays.decompile(B + 0x1C31460))   # S+0x30 identity mapper, 13 cases
print(ida_hexrays.decompile(B + 0x1C31520))   # token builder from S+0x30 blob and mask
print(ida_hexrays.decompile(B + 0x41D4840))   # CopySecurity
print(ida_hexrays.decompile(B + 0x41D7250))   # mask + 24 byte blob read, no null check
print(ida_hexrays.decompile(B + 0x41D73E0))   # factory, copies only +0x50
```

Disassembly checks:

```
41d7919  mov rax, [rbx+50h]     ; factory inherit, +0x50 only
41d791d  mov [rdi+50h], rax
41d729a  mov rax, [r9+48h]      ; consumer, no null check
41d729e  mov r8,  [rax+48h]     ; base mask
41d72a2  movups xmm0, [rax+30h] ; identity blob
```

Live check (when a client is available, not done here): log `L`, `[L+0x48]`, `[[L+0x48]+0x48]`
and `[[L+0x48]+0x30]` for the engine main thread. Expect a non zero object pointer, a mask
with high bits set, and an identity in 1..0xD.

## 8. Confidence

| Claim | Confidence | Basis |
| --- | --- | --- |
| The resolver reads `[[L+0x48]+0x48]` as the base mask | high | 0x4120150 and 0x41204B0 disassembly |
| The object is not a GC userdata and has no vtable read | high | no barrier in the duplicator, no vtable deref in any consumer |
| Size is at least 0xA2 | proven | duplicator copies a byte at +0xA1 |
| Exact size (0xA8?) | open | no allocation site found |
| Field map in section 2 | high | duplicator reads/writes plus consumers |
| 0x41D4840 is the engine's security duplicator | proven | full function plus five thread creation call sites |
| The factory leaves `+0x48` null | high | 0x41D7919 assembly, 0x41D7602..0x41D761F zeroing |
| The attach function (creator of the object) | open | exhaustive 8 byte store scan empty, 16 byte and wrapper cases not resolved |
| A memcpy 0x80 clone is unsafe | proven | size, refcount and initialisation analysis above |
| Sharing the parent pointer is safe for a process lifetime main state | medium-high | no refcount is taken anywhere for the object itself, consumers never free it |
| The Basic denial survives a correct clone unless Proto+0x28 is stamped | high | resolver is an AND with the chunk provider, prior document |

## 9. Residual risks

- If several script threads share one object, writing `~0ull` into `+0x48` widens every
  thread that shares it. Prefer the per chunk provider if that matters.
- The unproven size means a clone should be over allocated (0xB0) rather than exact, and the
  bytes past 0xA2 should be zero.
- If the engine ever frees `[L+0x48]` during thread teardown, a module allocated clone is a
  bug waiting for the first collectable thread. Keep the handle alive, or allocate from the
  engine pool.
- Identity gating on the paths we exercise is capability based; the numeric identity at
  `S+0x30` is consumed by the scheduler and the native call gate, not by the property guard.
  Setting it is not needed for property writes and is not recommended for a clone that is
  shared.
