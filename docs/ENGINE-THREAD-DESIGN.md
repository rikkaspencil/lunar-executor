# Engine thread design: lua_newthread, RobloxExtraSpace, precall, safe run sequence

Target: `host-52320.pe`, flat image, RVA == file offset, image base `0x7FF658180000`.
All addresses below are RVAs. Runtime address = module base + RVA.
Source of truth: the open IDA database for this image (decompiler plus linear disassembly).
Vendored Luau sources are used only to name behaviour, never for offsets.

Confidence markers: **proven** (disassembly read end to end), **high** (disassembly plus the
engine's own call sites agree), **medium** (one call site, field semantics inferred),
**open** (not resolved in this pass).

## 0. Verdict

| Question | Answer |
| --- | --- |
| Is there a standalone `lua_newthread` symbol? | No. It is inlined at every call site. The two that exist are 0x58F7DC0 (`coroutine.create`) and 0x41D73E0 (engine thread factory). |
| What creates the thread the engine itself uses for scripts? | 0x41D73E0. `__fastcall(void* out16, lua_State* L)`, returns `out16`. It allocates the state, pushes the thread value, wraps it in a shared handle, then pops the value again. |
| Does the thread get a RobloxExtraSpace from the allocator? | No. The 136 byte state is zeroed and the extra space slots are left zero or inherited. Attaching the per-thread security object is a separate engine step that this pass did not locate. |
| Which slot is inherited by a child thread? | Exactly one qword, `L+0x50`, copied from the parent. Both `lua_newthread` copies do this and nothing else. |
| What is `[L+0x48]`? | The object whose `+0x48` is the thread base capability mask. Proven by 0x4120150 and 0x41204B0, and by the live patch that made property writes work. |
| Is calling `luaD_call` on a fresh thread safe? | Yes, provided `L+3 = 127` is set first and the closure tag is 7. It grows the ci array itself, balances `nCcalls`, and pops the frame through `luaD_poscall`. |
| Why did the hand-built frame crash seconds later? | The frame was written at `L->ci + 0x30` without checking `L->ci == L->end_ci`. On the main thread that is often exactly the end of the allocation, so the write lands past the ci array into adjacent heap. |

## 1. lua_State layout in this build

Derived from `luaD_call` (0x254D090), `luaD_growstack` (0x2559D40), `lua_newuserdata`
(0x254FC70) and the two inlined `lua_newthread` copies. Allocation size is 136 (0x88) bytes.

| Offset | Type | Field | Evidence |
| --- | --- | --- | --- |
| +0x00 | u8 | GC colour bits (low 2 bits) | `*(u8*)L = g->byte[0x58] & 3` in both newthread copies |
| +0x01 | u8 | GC type tag. 9 = thread, 8 = userdata, 7 = function/value tag lives at TValue+0x0C | `*(u8*)(L1+1) = 9` at 0x41D75xx; userdata sets 8 at 0x254FEBC |
| +0x02 | u8 | memory category (index into `g->memcatbytes`) | `g[1801+memcat] += n` in every allocator path |
| +0x03 | u8 | call status byte, values 1, 6, 127 are special | tested at 0x254D8BE and 0x254D937, set to 127 at 0x254E52D |
| +0x04 | u8 | copied from parent on newthread, used as allocator category | `*(u8*)(L1+4) = *(u8*)(L+4)` |
| +0x05 | u8 | allow hook / in-C-call flag, saved and set to 1 around execution | 0x254D85F, 0x254E50A |
| +0x06 | u8 | `L->status`: 0 = OK, nonzero selects `luau_resume` | 0x258E0C4 wrapper, 0x254D865 |
| +0x08 | ptr | GC list / next-in-chain slot used by the collector | 0x254D447, 0x254E51A |
| +0x10 | i32 | stack size, **stored relative to its own address** | see note below |
| +0x14 | i32 | `size_ci` (number of CallInfo slots) | 0x254D1C7, 0x2559DB4 |
| +0x18 | ptr | `end_ci` = base_ci + (size_ci-1)*0x30 | 0x254D1C0, 0x2559D9F |
| +0x20 | ptr | `base_ci` | 0x254D3DC, 0x2559DAA |
| +0x30 | u16 | `nCcalls`, limit 200 (0xC8), hard error at 225 (0xE1) | 0x254D0F0 region |
| +0x32 | u16 | `nny` (non-yieldable call count) | 0x254D24A region, 0x254E608 |
| +0x38 | ptr | `errorJmp` chain used by `luaD_rawrunprotected` | zeroed by growstack at 0x255A1FA region |
| +0x40 | ptr | `openupval` list | 0x2559D57, 0x255A1AD |
| +0x48 | ptr | security context object, `+0x48` of it is the base capability mask | 0x4120150, 0x41204B0 |
| +0x50 | ptr | single qword inherited from the parent by `lua_newthread` | 0x41D7919/0x41D791D, 0x58F82C5/0x58F82C9 |
| +0x58 | ptr | `ci`, current CallInfo | 0x259B728, 0x254D0B8 |
| +0x60 | ptr | `stack_last` (first slot past `BASIC_STACK_SIZE`) | 0x254D4AC, 0x255A1B6 |
| +0x68 | ptr | `global_State*` | 0x254D222, allocator at `g+0x20 / g+0x28` |
| +0x70 | ptr | `stack` (TValue array base) | 0x254D4F3, 0x255A172 |
| +0x78 | ptr | `base` | 0x259B803, 0x254D4B7 |
| +0x80 | ptr | `top` | 0x259B811 region, 0x254D495 |

Note on `stacksize` at +0x10. It is not a plain integer. The engine writes
`*(i32*)(L+0x10) = (i32)(uintptr_t)(L+0x10) + n` and every reader computes
`*(i32*)(L+0x10) - (i32)(uintptr_t)(L+0x10)`. Examples: 0x255A1B1
`lea eax, [rdi+2Dh]; mov [rdi], eax` with rdi = L+0x10, and 0x254D4CE
`mov eax, [rbx+10h]; sub eax, esi`. A fresh thread therefore has to store
`(i32)L + 0x10 + 45`, not 45. This is the single easiest way to corrupt a thread by hand.

TValue layout: 16 bytes, value at +0, type tag as a dword at +0x0C. Tags observed:
0 nil, 1 boolean, 2 lightuserdata, 3 number, 4 vector, 5 string, 6 table, 7 function,
8 userdata, 9 thread. The thread tag is 9, not 8. This is the single most common reason a
hand written "push a thread" writes 8 and produces a value the VM treats as userdata.

CallInfo layout (48 bytes, stride 0x30): `p` at +0x00, `func` (StkId) at +0x08,
`base` at +0x10, `top` at +0x18, `savedpc` at +0x20, `nresults` at +0x28,
`flags` at +0x2C. Flag bits: 1 = `LUA_CALLINFO_RETURN` (set on every precalled frame),
2 = pcall marker (set and cleared by 0x254DA60 at ci+0x2C), 4 = native frame (set when
`Proto+0x60` and `Proto+0x68` are both nonzero).

Closure layout as used by `luaD_call`: `Proto*` at +0x18, `isC` byte at +0x06,
cached maxstacksize byte at +0x03 (fixed up by walking `Proto+0xD0` parents when the
global at 0x7FF6602E74E0 is set), `cont` at +0x20 (p-f encoded, decode is
`stored ^ (closure+0x20)`), `f` (lua_CFunction, called as `int f(L)`) at +0x28.

Proto offsets used on the frame path: `codeentry` +0x20, `provider` +0x28 (p-f encoded),
`maxstacksize` byte +0x03, `numparams` byte +0x04, `is_vararg` byte +0x05,
`code` +0x78, `sizecode` +0xAC.

## 2. lua_newthread / luaE_newthread

### 2.1 The two copies

There is no separate `luaE_newthread` function in this image. The whole body is inlined twice:

| RVA | Symbol guess | Who calls it | Notes |
| --- | --- | --- | --- |
| 0x58F7DC0 | `luaB_cocreate` | engine C-function dispatch for `coroutine.create` | entry in the coroutine table at 0x6A9DE60 (name "create"), table at 0x6A9DEE0 is the second Luau copy and points at the same function |
| 0x41D73E0 | engine thread factory (`Lua::createThread` shape) | 0x41D45F0, 0x41D4990, 0x41D50A0, 0x40FA370, 0x40FC480, 0x40FC600, 0x3394340, 0x34AA950 | 1588 bytes, returns a 16 byte shared handle in `out`, pops the thread value it pushed |

Both call into the same core helpers, so both describe the same `lua_State` layout:
0x254BD80 (GC check), 0x254B930 (stack room), 0x2551BB0 (throw), 0x2575E10 (GC step),
0x25851A0 (OOM error), 0x25A8D20 / 0x25A96D0 (sized allocation through the GC allocator),
0x254C200 (`lua_xmove`).

### 2.2 Signature and calling convention

    // 0x41D73E0
    // __fastcall: rcx = out (pointer to 16 writable bytes), rdx = parent lua_State*
    // returns rax = out
    void* __fastcall CreateThread(void* out16, lua_State* parent);

Post-call the 16 bytes at `out` hold `{ handle_object, control_block }`:
the control block is the 80 byte allocation made by 0x40EF2E0, the lua_State pointer sits at
`control_block + 0x40`, and the small handle object at `control_block + 0x18` has the
state at `handle + 0x28` (that is how 0x41D45F0 reads it back:
`*((QWORD*)handle + 5)`). Keep the pair alive, or leak it deliberately, for as long as the
thread runs. The control block owns a refcount at +0x08, so do not copy it into a raw pointer
without holding a reference.

The second copy, 0x58F7DC0, is the plain "push a thread and return it" form:
`__fastcall(lua_State* L)`, no second argument, returns the new `lua_State*` in rax,
leaves the thread value on the parent stack, then moves argument 1 into the child with
0x254C200 and returns 1.

### 2.3 Exact post-conditions on the new state

Instruction order from 0x41D73E0 (the 0x58F7DC0 copy is identical apart from the wrapper):

1. `luaC_checkGC(parent)` and one GC step tick.
2. Push barrier bookkeeping on the parent: `if (*(u8*)L & 4) { link L into g+0x50 list }`.
3. Stack room: `if (L->top + 16 > L->ci->top) luaD_growstack(L, 1)` (0x254B930).
4. Allocate 136 bytes for the state, zero bytes 0x00..0x87 in full.
5. `L1->tt = 9` at +1, colour at +0, `memcat = parent->memcat` at +2.
6. `L1->global = parent->global` at +0x68, `L1->byte4 = parent->byte4`.
7. Allocate 384 bytes for the CallInfo array: `base_ci = block`, `ci = block`,
`size_ci = 8`, `end_ci = block + 336` (`block + 42*8`).
8. Allocate 720 bytes for the value stack (45 TValues): `stack = block`, 45 type tags zeroed,
`stacksize` at +0x10 encoded as described in section 1.
9. `top = stack`, `stack_last = stack + 640` (40 slots).
10. `base_ci->p = 0`, `base_ci->func = stack`, `stack[0] = nil`, `top = stack + 16`,
    `base_ci->base = stack + 16`, `L1->base = stack + 16`, `base_ci->top = stack + 336`,
    `base_ci->savedpc = 0`, `base_ci->nresults = 0`, `base_ci->flags = 0`.
11. `L1->byte[0x50] = parent->byte[0x50]`.
12. `L1->status = parent->status` at +6.
13. Push: `*(u64*)L->top = L1; *(u32*)(L->top+0x0C) = 9; L->top += 16`.
14. Notification hook: `if (g->ptr[0x658]) g->ptr[0x658](parent, L1)`.
15. Engine copy only: build the 80 byte handle (0x40EF2E0), store the state at
    `control+0x40`, do one GC tick on the child, `child->top -= 16`, return the handle.

Resulting field table for a fresh thread (this is exactly what the engine produces):

| Field | Value | Notes |
| --- | --- | --- |
| tt (+1) | 9 | thread tag |
| colour (+0) | `g->byte[0x58] & 3` | whatever the collector handed out |
| memcat (+2) | parent memcat | |
| status (+6) | parent status | 0 for a healthy parent |
| stacksize (+0x10) | `(i32)L1 + 0x10 + 45` | self-relative, see section 1 |
| size_ci (+0x14) | 8 | |
| end_ci (+0x18) | base_ci + 0x150 | 8 slots |
| base_ci (+0x20) | ci array block | |
| nCcalls (+0x30) | 0 | |
| nny (+0x32) | 0 | |
| errorJmp (+0x38) | 0 | available for our own protected call |
| openupval (+0x40) | 0 | |
| security (+0x48) | **0** | the engine does not fill it here |
| inherited (+0x50) | parent value | one qword |
| ci (+0x58) | base_ci | |
| stack_last (+0x60) | stack + 640 | 40 slots usable before growth |
| global (+0x68) | parent global | shared |
| stack (+0x70) | 45 slot block | |
| base (+0x78) | stack + 16 | |
| top (+0x80) | stack + 16 | |

### 2.4 What this means for us

A brand new engine thread is a complete, self-consistent Lua state for execution purposes:
ci array, value stack, nCcalls and status are all valid. Two things are missing for engine
API calls: the security object at +0x48, and any Proto provider on the chunk (section 3).

## 3. RobloxExtraSpace and the privilege model

### 3.1 What is proven

0x4120150 is the engine's "capabilities of this thread" resolver:

    caps(L):
        P  = *(QWORD*)(L + 0x48)          // security object, dereferenced without a null check
        base = *(QWORD*)(P + 0x48)        // thread base capability mask
        for (ci = L->ci; ci > L->base_ci; ci -= 0x30):
            if (ci->func tag == 7 and closure->isC == 0):
                provider = closure->p + 0x28   // p-f encoded
                if (provider + *provider != 0) return *provider & base
        return base

0x41204B0 is the same walk from a thread holder (`holder->L` at `holder+0x18`), with the
same `[L+0x48] + 0x48` base mask. The fallback provider when `Proto+0x28` decodes to null
is the global at 0x8CDD0E8, which is zero in this build.

Live consequence, already recorded in `docs/REAL-ENGINE-EXECUTION-PROOF.md`: loader built chunks
have `Proto+0x28` null, so `caps` collapses to 0 and the Instance `__newindex` guard
(0x410F5E0) reports Basic missing. Stamping `Proto+0x28` and ORing Basic into the base mask is
what turned real property writes, LocalPlayer access and CFrame moves on. That also proves
`[L+0x48]` is non-null on the live main thread, so the base mask exists at runtime.

### 3.2 What is not the identity

The module header (LunarModule lineage) says identity lives at extra space `+0x48` and
capabilities at `+0x80`. For this build `+0x48` is the base capability mask, which is
why writing 8 there had no effect on the gate and only risked poisoning the mask. Treat the
old `identity@0x48 / caps@0x80 / scriptContext@0x58` triple as build-stale.

The numeric identity itself was not located in this pass. The security paths that are
reachable from Lua in this build (0x410F5E0, 0x4120150, 0x41204B0, 0x411FEF0 for instance
ancestry) are all capability based. No store of a small identity value into the object at
`[L+0x48]` was found. Confidence that identity gating is dead on the paths we exercise:
**high**. Confidence about the rest of the engine: **open**.

### 3.3 How the engine attaches it

`lua_newthread` does not attach it. That is proven: the state is zeroed end to end and the only
cross-thread copy is `+0x50`. The attaching call is therefore in the script startup path,
after thread creation. Two places were checked and neither writes `L+0x48`:

- 0x41D45F0 (create thread, push script handle, schedule) writes no field at +0x48
- 0x40EDAF0 (push a C closure or a value for the script object) writes no field at +0x48

So the attach happens deeper, most likely in the scheduler job. It was not found in this
pass. What can be said with confidence: the engine never runs a script on a thread whose
`+0x48` is null, because 0x4120150 dereferences it unconditionally.

### 3.4 Practical rule for a fresh thread

Do not invent the object. Either of these is safe:

1. **Inherit (recommended).** Copy the qword from a thread that already has one:
   `*(u64*)(L2+0x48) = *(u64*)(sourceL+0x48)`, where `sourceL` is the main thread or any
   live engine script thread. Keep the source alive for the duration. This shares the base
   mask, so OR in the bits you need only if the mask is missing them, exactly as the current
   patch does. This is what makes the existing POST / PLAYER / MOVED evidence work; a fresh
   thread simply has to be given the same pointer instead of relying on inheritance that the
   engine does not perform.
2. **Allocate a real GC userdata** if you want an independent object, using the engine's own
   allocator so the collector owns it:

        // 0x254FC70  void* __fastcall lua_newuserdata(lua_State* L, size_t size, u8 classId)
        // header is 16 bytes, payload starts at +0x10, tag 8 written at +1,
        // size written at +4, metatable slot at +8 (self-relative null encoding),
        // class byte at +3, value pushed on L->top with tag 8.
        // returns u + 0x10, the payload pointer.

   Then set `*(u64*)(payload + 0x38) = mask` so that `[payload+0x48]` (the engine's read) is
   the mask, and store `payload - 0x10` or `payload` into `L2+0x48` depending on which of
   the two the engine expects. That last choice is **open**: 0x4120150 adds 0x48 to the
   pointer it loads, and the live evidence only tells us the sum is the mask. Probe it once
   against a known thread (read `[L+0x48]`, walk to a plausible nonzero mask at +0x48,
   compare with the mask the guard reports) before committing.

Never point `+0x48` at module heap memory: the thread is a GC object and the collector will
walk it.

### 3.5 One-time runtime probe for the two slots

Both slots are readable from any live thread, so the ambiguity is settled once at init and
the result cached:

    void* P = *reinterpret_cast<void**>(reinterpret_cast<unsigned char*>(L) + 0x48);
    void* Q = *reinterpret_cast<void**>(reinterpret_cast<unsigned char*>(L) + 0x50);
    uint64_t maskP = P ? *reinterpret_cast<uint64_t*>(static_cast<unsigned char*>(P) + 0x48) : 0;

Interpretation:

- `P == nullptr` means this thread has no security object and must not be used for engine calls.
- `maskP` with high bits set (the module has seen `0x803FFFFFFFFFFF00` from the engine mask
  constant) confirms `P` is the security object and its `+0x48` is the base capability mask.
- `Q` is whatever the engine inherits into child threads from `L+0x50`. If `Q == P` the two slots
  alias on this build and only one pointer has to be maintained.

## 4. precall inside luaD_call (0x254D090)

`luaD_call` spans 0x254D090..0x254DA53 and contains the whole precall inline. There is no
separate `luaD_precall` call on this path. Entry: `__fastcall(lua_State* L, StkId func, int nresults)`.

### 4.1 Order of operations

1. `if (nresults + 1 < 0) ...` stack room check for MULTRET results,
   `luaD_growstack(L, -nresults-1)` at 0x254B930 when needed.
2. `func = L->top - 16*(nargs+1)` where nargs is derived from the call, so the closure must
   already be on the stack at `L->top - 16`.
3. `L->nCcalls += 1`; at 200 raise "C stack overflow" (0x2586610), at 225 or more
   `luaD_throw(L, 5)` (0x2551BB0).
4. If `L->ci != L->base_ci`: inspect the current closure, and if it is a C closure with a
   non-null continuation, bump `nny`.
5. Type check: `if (*(u32*)(func+0x0C) != 7) luaG_typeerror(...)` (0x254D18C, helper 0x2571150).
6. **ci growth**, see 4.2.
7. Fill the new frame:
   - `ci = L->ci; L->ci = ci + 0x30`
   - `ci->func = func`
   - `ci->p = closure->p` (+0x18), with the parent chain fixup of the cached
     maxstack byte when the global at 0x7FF6602E74E0 is set; 0 for C closures
   - `ci->base = func + 0x10`
   - `ci->top = L->top + 16*maxstack` (maxstack from closure+3 after the fixup)
   - `ci->savedpc = 0`, `ci->nresults = 0`, `ci->flags = 0`
   - `L->base = func + 0x10`
8. Stack room for the frame: `if (L->stack_last - L->top <= 16*maxstack) luaD_growstack(...)`.
9. C closure: call `((int(*)(lua_State*))closure->f)(L)` at closure+0x28, then
   `luaD_poscall` (0x2554EB0).
10. Lua closure:
    - `ci->savedpc = Proto->code` = `*(u64*)(p+0x78)` (never p+0x20, which is the field holding it)
    - `if (p->[0x60] && p->[0x68]) ci->flags |= 4` (native frame)
    - `ci->flags |= 1` (`LUA_CALLINFO_RETURN`)
    - nil-fill fixed parameters: for `t = L->top; t < base + 16*p->numparams; t += 16` write
      `*(u32*)(t+0x0C) = 0`
    - `L->top = p->is_vararg ? base + 16*numparams : ci->top`
    - temporary barrier: save `allowhook`, set it, unlink the thread from the GC chain if needed
    - dispatch: `if (L->status != 0) luau_resume(L, p, ci) else luau_execute(L, p, ci)`
      (0x258E8D0 / 0x259B710)
    - `luaD_poscall(L, ci - stack)` (0x2554EB0)
11. Tail: fix `L->top` from the saved `func - stack` offset, decrement `nCcalls`, GC step.
12. Return path: if `*(u8*)(L+3)` is 1, 6 or 127 return -1; otherwise call the enclosing
    closure's continuation `cont(L, 0, 0xFFFF)`. On a fresh thread the enclosing frame is
    `base_ci`, whose `func` points at a nil slot, so that continuation would be a null
    call. **Set `*(u8*)(L+3) = 127` before calling `luaD_call` to take the -1 path.**

### 4.2 ci array growth, exactly

Growth runs only when `L->ci == L->end_ci` (compare at 0x254D1C0). The block at
0x254D1C7..0x254D423 does:

    old = L->size_ci                        // i32 at L+0x14
    if (old >= 22500) luaD_throw(L, 5)      // LUA_ERRERR, no recovery
    if (old < 20000) new = (2*old < 20000) ? 2*old : 20000
    else             new = 22500
    bytes_old = 48*old, bytes_new = 48*new
    if (bytes_new > 0x555555555555555) luaD_throw(L, 4)
    block = g->alloc(g->ud, old_block, bytes_old, bytes_new)   // or the size-class path
    memcpy(block, old_block, 48*min(old,new))
    g->totalbytes += bytes_new - bytes_old
    g->memcatbytes[L->memcat] += bytes_new - bytes_old
    if (g->ptr[0x668]) g->ptr[0x668](L, block, bytes_old, bytes_new, memcat, 16, 0)
    ci_offset = (char*)L->ci - (char*)old_block
    L->base_ci = block
    L->size_ci = new
    L->end_ci  = block + bytes_new - 48
    L->ci      = block + ci_offset

So the sequence for a fresh thread is 8, 16, 32, ... 16384, then 20000, then 22500, then error.
With `size_ci = 8` and 48 byte entries, `end_ci = base_ci + 336`, which is what the engine
writes at 0x41D76F0 (`mov [rdi+18h], rax` with rax = block + 42*8).

### 4.3 Why the hand-built frame corrupted the client

The module wrote a frame at `L->ci + 0x30` unconditionally. `L->end_ci` is
`base_ci + (size_ci-1)*0x30`, so when the main thread sits at `ci == end_ci` the write
lands 0x30 bytes past the end of the ci allocation. On a 48 byte granularity heap that
corrupts the neighbouring block, and the corruption only shows up when the allocator next
hands that block out, which is exactly the "runs fine, dies seconds later" profile.

Second defect, same attempt: the tail continuation. A hand-built frame that returns through
RETURN pops to the parent frame and, since `L+3` was not 127, `luaD_call` would have
called the parent continuation.

The fix is not to reproduce the growth logic by hand. It is to let `luaD_call` do it, on a
thread we own.

### 4.4 Answer to the safety question

`luaD_call` on a freshly created engine thread is safe when:

- `base_ci`, `size_ci = 8`, `end_ci = base_ci + 0x150` (true after 0x41D73E0)
- `nCcalls == 0` and `nny == 0` (true after 0x41D73E0)
- the closure TValue is on the stack with tag 7 at `func+0x0C`
- `*(u8*)(L+3) = 127` so the tail returns -1 instead of calling a continuation
- `L->status == 0` (otherwise the resume path runs)
- the thread has a valid `+0x48` if the chunk touches capability gated engine functions

It grows the ci array correctly, keeps `nCcalls` balanced on the normal path, and pops its own
frame. On an error path the throw bypasses the tail, so `nCcalls` leaks by one and the frame
stays installed: wrap the call in `luaD_rawrunprotected` and discard the thread on error.

## 5. Recommended per-script sequence

Target: one engine managed thread per script, engine built frame, no writes to the main
thread, cleanup that cannot leak into the parent.

    // RVAs
    //   0x41D73E0  createThread(out16, parent)
    //   0x4123AB0  loader / closure builder (see docs/REAL-EXECUTION-PATH.md for the blob format)
    //   0x254D090  luaD_call(L, func, nresults)
    //   0x2551B80  luaD_rawrunprotected(L, f, ud) -> status
    //   0x2551BB0  luaD_throw(L, code)
    //   0x254DA60  lua_pcall(L, nargs, nresults, errfunc), luaD_pcall inlined
    //   0x2554EB0  luaD_poscall
    //   0x254FC70  lua_newuserdata(L, size, classId)

    struct CallS { void* func; int nresults; };

    static int __fastcall CallThunk(lua_State* L, void* ud)
    {
        CallS* c = static_cast<CallS*>(ud);
        LuaDCall(L, c->func, c->nresults);   // 0x254D090
        return 0;
    }

    bool RunScriptOnEngineThread(lua_State* parent, const std::vector<uint8_t>& blob)
    {
        // 1. create the thread, engine owned
        uint64_t handle[2] = {0, 0};
        CreateThread(handle, parent);                       // 0x41D73E0
        lua_State* L2 = *reinterpret_cast<lua_State**>(
            reinterpret_cast<unsigned char*>(handle[0]) + 0x28);
        if (L2 == nullptr)
            return false;

        // 2. privilege: the engine does not attach the security object here
        if (*reinterpret_cast<void**>(reinterpret_cast<unsigned char*>(L2) + 0x48) == nullptr)
            *reinterpret_cast<void**>(reinterpret_cast<unsigned char*>(L2) + 0x48) =
                *reinterpret_cast<void**>(reinterpret_cast<unsigned char*>(parent) + 0x48);
        void* sec = *reinterpret_cast<void**>(reinterpret_cast<unsigned char*>(L2) + 0x48);
        if (sec == nullptr)
            return false;                                   // do not run without it
        uint64_t& base_mask = *reinterpret_cast<uint64_t*>(
            reinterpret_cast<unsigned char*>(sec) + 0x48);
        base_mask |= kBasic | kPlayers;                     // only if the probe says they are missing

        // 3. load the closure on this thread, engine loader
        if (!PushClosure(L2, blob))                         // 0x4123AB0, leaves tag 7 on top
            return false;
        void* func = *reinterpret_cast<void**>(reinterpret_cast<unsigned char*>(L2) + 0x80) - 0x10;

        // 4. stamp the per chunk capability provider if the loader left it null
        StampProtoProvider(func);                           // module's existing recipe, Proto+0x28

        // 5. preconditions
        unsigned char* b = reinterpret_cast<unsigned char*>(L2);
        void* base_ci = *reinterpret_cast<void**>(b + 0x20);
        void* end_ci  = *reinterpret_cast<void**>(b + 0x18);
        if (base_ci == nullptr || end_ci == nullptr)
            return false;
        if (*reinterpret_cast<uint32_t*>(static_cast<unsigned char*>(func) + 0x0C) != 7)
            return false;                                   // not a function value
        *reinterpret_cast<uint16_t*>(b + 0x30) = 0;         // nCcalls
        *reinterpret_cast<uint16_t*>(b + 0x32) = 0;         // nny
        b[3] = 127;                                         // outermost call marker

        // 6. run through the engine's own precall + interpreter, protected
        void* saved_ci   = *reinterpret_cast<void**>(b + 0x58);
        void* saved_base = *reinterpret_cast<void**>(b + 0x78);
        void* saved_top  = *reinterpret_cast<void**>(b + 0x80);
        CallS c{func, 0};
        int status = RawRun(L2, &CallThunk, &c);            // 0x2551B80

        if (status != 0)
        {
            // error object sits at the saved top slot
            const char* msg = ReadLuaString(saved_top);
            Log("script error %d: %s", status, msg ? msg : "?");
            // do not reuse this state; keep it alive or hand it to the GC
            return false;
        }

        // 7. cleanup: nresults = 0, so luaD_call already reset top to func
        *reinterpret_cast<void**>(b + 0x58) = saved_ci;
        *reinterpret_cast<void**>(b + 0x78) =
            *reinterpret_cast<void**>(static_cast<unsigned char*>(saved_ci) + 0x10);
        *reinterpret_cast<void**>(b + 0x80) = saved_top;
        b[3] = 0;
        return true;
    }

Notes on the sequence:

- Step 2 is the only privilege work. The engine copies `+0x50` for us; `+0x48` is ours to fill.
- Step 3 must target L2, not the parent. The loader returns status 0 and pushes a tag 7 value.
- Step 4 keeps the existing proven recipe. Without it, capability gated properties stay locked
  even though the thread has identity.
- Step 6 with `nresults = 0`: `luaD_call` pops the frame, discards results and
  resets `L->top` to the func slot. With `nresults = -1` results would stay above `func`
  and the marker path still resets top, so prefer 0.
- Never write to `parent->top`, `parent->ci` or `parent->base`. The only parent mutation is
  the transient TValue push inside 0x41D73E0, which that function pops itself.
- If a script must yield or call `task.wait`, do not call `luaD_call` directly: yielding
  inside a C call boundary is the case the `nny` counter guards. Route those through the
  engine scheduler (0x41D21D0 resume) or refuse to run them.
- `lua_pcall` (0x254DA60) looks convenient but its tail invokes the continuation of the
  enclosing closure, decoded from `ci->func` of the *current* frame. On a fresh thread that is
  `base_ci` with a nil closure, so any return path tries to call through null. Use
  `luaD_rawrunprotected` plus `luaD_call` instead, as above, unless the call is made from inside a
  real engine C closure frame.

## 6. Preconditions checklist before every run

1. `L2` non-null, `L2->global == parent->global`.
2. `base_ci` non-null, `end_ci == base_ci + 0x30*(size_ci-1)`.
3. `L2->stack` non-null, `stack_last >= stack + 0x280`.
4. `*(u32*)(func+0x0C) == 7` and `*(u64*)(closure+0x18)` non-null (Proto).
5. `*(u64*)(proto+0x78)` non-null and `*(u32*)(proto+0xAC) > 0`, and the first word's low byte
   dispatches (see `docs/INTERPRETER-ENTRY.md` section 5).
6. `nCcalls == 0`, `L2->status == 0`, `L2->byte[3] == 127`.
7. `[L2+0x48]` non-null and `[[L2+0x48]+0x48]` non-zero before touching engine APIs.
8. `Proto+0x28` stamped, otherwise every capability gate resolves to zero.

## 7. Open items and confidence

| Item | State |
| --- | --- |
| lua_State layout and newthread post-conditions | proven, this document |
| CreateThread signature and handle layout | proven for 0x41D73E0; the control block internals are high |
| ci growth and precall order | proven |
| `[L+0x48]` object identity | role proven (base cap mask at +0x48), C++ type open |
| numeric identity field | open; no writer or reader found on the reachable paths |
| engine attach point for the security object | open; proven absent from newthread and from 0x41D45F0 / 0x40EDAF0 |
| `+0x50` semantics | open; proven inherited by both newthread copies |
| `L+0x03` call status values | high: 1, 6, 127 short circuit the tail, 127 is written by the pcall thunk at 0x254E52D |
| yielding scripts on a fresh thread | open; expected to fail through the nny guard |