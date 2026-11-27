# Script attach path: using the engine's own script/thread setup instead of a fabricated thread

Status: offline static analysis only. No live client was touched.
Input image: `<home>\AppData\Local\Temp\executor-dump\host-52320.pe`
(flat image, file offset == RVA, base 0x7FF658180000, sha256 F18B5725...2CC0F6 as recorded in
`docs/CAPABILITY-RESOLUTION.md`). IDA session `host-52320-flat.pe`.
All addresses below are RVAs unless written as absolute VAs.

Scope: answer four questions.

1. What 0x41D45F0 and the surrounding scheduler code do, what objects they need, and where the
   resulting thread gets its capabilities and security object.
2. Whether a module can push a loader-built closure through that path, or whether a real
   `Script` / `LocalScript` Instance is required.
3. What the resume entry 0x41D21D0 needs to run a closure as a script.
4. A recommended RVA-level sequence, with fallbacks and confidence.

## 0. Verdict

| Question | Answer | Confidence |
| --- | --- | --- |
| Does 0x41D45F0 accept a closure argument? | No. Its four arguments are (worker facet pointer, out result handle, weak-ptr callback/script holder, argument array). No closure parameter exists anywhere in the signature. | high |
| Can a module call it with a loader closure and get a privileged script thread? | No. The callee decides what to run: it reads a value out of the Lua registry at `Script+0x34` and resumes that. A loader closure never enters this path. | high |
| Is a real Script Instance required? | Yes, for 0x41D45F0 specifically: an engine object with `lua_State*` at +0x28, a weak-reference holder at +0x10/+0x18, and a live registry slot at `+0x34`. We have no verified path to build one offline. | high for the requirement, low for any build recipe |
| Where does a thread's security object and capability mask come from? | A global hook installed at `global_State+0x658`: RVA 0x41B75E0. On every thread creation it allocates a 184 byte context, copies the parent's, sets `ctx+0x48 = caps(parent)`, and stores `ctx` at `child_lua_State+0x48`. | high |
| Can 0x41D21D0 be called directly by a module? | Yes, if the thread is a real engine thread (non-null `L+0x48`) with the function and its arguments already on the stack, plus the facet pointer derived from that same thread. | medium-high |
| Is there a cleaner path than fabricating a thread and security object? | Yes: create the thread with the engine factory 0x41D73E0 from a privileged parent, let the hook allocate the real security context, and only stamp `Proto+0x28` as already documented. No hand-built security object and no borrowed pointer. | medium-high |

The single most important finding: **the security object is not created by the thread factory
and not by the script startup code. It is created by a callback installed in the global state.**
That closes the open item recorded in `docs/ENGINE-THREAD-DESIGN.md` section 3.3 ("the attach
happens deeper, most likely in the scheduler job. It was not found in this pass").

## 1. The 0x41D45F0 family

0x41D45F0 is not "create a thread, push a script, schedule". It is one of four entry points for
invoking an engine callback, distinguished only by which flavour of the same error string they
use. Each string is unique to its function, so the mapping is exact:

| RVA | Unique fatal string | Role |
| --- | --- | --- |
| 0x41D45F0 | "Script that implemented this callback has been destroyed while calling in a new thread" (0x7436A90) | invoke a callback in a new thread (the subject of this doc) |
| 0x41D4990 | "Script that implemented this callback has been destroyed while calling callback" (0x7436A40) | invoke a callback on the current or a supplied thread |
| 0x41D50A0 | same string as 0x41D4990 | invoke a callback, second variant |
| 0x41D62C0 | "Script that implemented this callback has been destroyed while calling async callback" (0x74367E0) | invoke an async callback |

The string "Callbacks cannot yield" (0x7436838) is thrown by 0x41D4990 and 0x41D50A0 when the
resume comes back with status 1, which confirms these are synchronous callback calls.

### 1.1 Signature of 0x41D45F0

```c
// __fastcall, 580 bytes, three refcounted temporaries, throws std::runtime_error on status 2
void* __fastcall ScriptCallbackInvokeInNewThread(
    void*     workerFacetPlus9E8,  // rcx, a1: a facet pointer plus 0x9E8 (see 3.5)
    void*     outResult16,         // rdx, a2: 16 byte out handle (callback result)
    void*     scriptWeakHolder,    // r8,  a3: object whose +0x10/+0x18 is a std::weak_ptr
    void*     argumentArray);      // r9,  a4: { begin, end } of 80 byte argument records
```

Call-site check: 0x3E4C8F3 does `rax = facetLookup(); if (*(int*)(rax+0x15E8) >= 3) skip;`
`rcx = rax + 0x9E8`, `r8 = holder`, `r9 = zeroed {begin,end}`, then the call. The
`+0x9E8` base and the `+0x15E8` state check match what 0x41D21D0 re-derives internally
(`v9 = a1 - 2536`), so a1 is definitely facet + 0x9E8.

### 1.2 What it does, instruction order

1. `lock(scriptWeakHolder)` via 0xC06050 (`weak_ptr::lock`, reads object at +0x10, control block
   at +0x18). Empty result, or result with `+0x28 == 0`, throws the "destroyed while calling in
   a new thread" message.
2. `CreateThread(out16 = &local, parent = *(lua_State**)(locked + 0x28))` at 0x41D73E0.
3. `0x40EDAF0(newThread, scriptWeakHolder)` pushes one value onto the new thread:
   - lock fails: pushes nil;
   - the locked script's `global_State` differs from the new thread's: pushes a poison C closure
     whose body 0x40ED100 raises "Attempt to load a function from a different Lua VM";
   - otherwise: `lua_rawgeti(newThread, LUA_REGISTRYINDEX, *(u32*)(locked + 0x34))` and copies that
     TValue onto the stack. 0x40EC810 reads that `+0x34` id. **This is the callable that the
     resume executes. It comes from the script's registry slot, not from the caller.**
4. Builds a result buffer (16 bytes, zeroed) and a variant wrapper (vtable off_65F2A00E0, tag 2).
5. `0x40892A0(argumentArray, newThread)` marshals the 80 byte argument records onto the thread and
   returns the count. An empty array returns 0 immediately. That count is passed as the resume
   `nargs`.
6. `0x41D21D0(facetPlus9E8, &status24, &threadHandle16, nargs, 0, 0)`.
7. Status translation: code 0 means `nresults = (L->top - L->base) / 16` and the results are moved
   into the out object (0xF91030); code 1 means zero results; code 2 throws `std::runtime_error`
   built from 0x41FC930; the out handle is returned in a2.

Nothing in that sequence reads a closure from the caller, so there is no injection point.

### 1.3 Required objects

| Object | Requirement | Where read |
| --- | --- | --- |
| scriptWeakHolder (a3) | std::weak_ptr pair at +0x10 (object) and +0x18 (control block); locked object must be non-null and have `+0x10 != 0` | 0xC06050 |
| locked script | `lua_State*` at +0x28, integer registry id at +0x34 | 0x41D45F0 steps 2 and 3, 0x40EC810 |
| parent Lua state | same `global_State` as the calling VM, non-null `+0x48` security context | 0x41D73E0, hook 0x41B75E0 |
| argument array (a4) | 80 byte records, `begin == end` is legal | 0x40892A0 |
| worker facet (a1) | facet + 0x9E8, with `facet+0x15E8 < 3` | caller check, 0x41D21D0 |

### 1.4 What it never does

- It never writes `L+0x48` itself (already recorded in `docs/ENGINE-THREAD-DESIGN.md`; confirmed
  again here, zero stores to `+48h` in the function).
- It never sets `Proto+0x28`. The per-chunk capability provider is whatever the script's own
  compiled Proto carries.
- It never accepts a Proto, Closure, or function TValue from the caller.

## 2. Where the security object and the capabilities actually come from

### 2.1 The hook is installed in the global state

0x41D73E0, the thread factory, ends with:

```asm
; r10 = new lua_State, a2 = parent lua_State
mov  rax, [a2+104]          ; a2->global_State  (L+0x68)
mov  rcx, [rax+0x658]       ; thread-created hook
test rcx, rcx
jz   short skip
mov  rdx, r10               ; child
mov  rcx, a2                ; parent
call rcx                    ; hook(parent, child)
```

The hook slot is written during VM setup at 0x41B7B2B:

```asm
041b7af0  mov  rax, [rbx+68h]            ; global_State
041b7af4  lea  rdx, sub_7FF65C42CC40    ; debug/interrupt hook at +0x4A8
041b7afb  mov  [rax+4A8h], rdx
041b7b02  mov  [rax+600h], rcx
...
041b7b24  lea  rcx, sub_7FF65C3375E0    ; hook body, RVA 0x41B75E0
041b7b2b  mov  [rax+658h], rcx
```

So `global_State+0x658 = 0x41B75E0`, and the factory calls it with (parent, child).

### 2.2 The hook body, 0x41B75E0

```asm
041b75e0  mov  [rsp+arg_8], rbx
041b75ec  mov  rdi, rdx              ; child lua_State
041b75ef  mov  rsi, rcx              ; parent lua_State
041b75f8  call 0x4954E70             ; scope lock
041b7603  test rsi, rsi
041b7606  jz   freePath
041b7608  mov  rbp, [rsi+48h]        ; parent security context
041b760c  mov  ecx, 0B8h             ; 184 bytes
041b7611  call 0x4956040             ; allocate
041b7620  mov  rdx, rbp
041b7623  mov  rcx, rax
041b7626  call 0x4130580             ; context copy-ctor(dst, parentCtx), returns dst
041b762b  mov  r10, rax
041b762e  mov  rcx, rsi
041b7631  call 0x4120150             ; caps(parent) = effective capability mask
041b7636  mov  [r10+48h], rax        ; ctx->capMask = caps(parent)
041b763a  mov  [rdi+48h], r10        ; child->security = ctx
041b763e  jmp  unlock
freePath:
041b7645  mov  rdi, [rdi+48h]
041b7649  test rdi, rdi
041b764c  jz   unlock
041b764e  mov  rcx, rdi
041b7651  call 0x4130800             ; context destructor
041b765a  call 0x4955AC0             ; free
```

Consequences that matter for us:

1. Every engine-created thread gets a **fresh** 184 byte security context, not a shared pointer.
2. Its capability mask is `0x4120150(parent)`, that is, the parent's *effective* capabilities
   (base mask AND the parent frame's Proto provider), not a default mask and not the raw base.
3. The context is plain C++ heap memory (0x4956040 / 0x4955AC0), not a GC object, so it can be
   allocated and freed with engine functions only.
4. If the parent has no context, the hook dereferences null at 0x4130580. **A parent thread with
   `L+0x48 == 0` must never be used to create a child.**
5. `parent == 0` is the teardown path: it frees the child's existing context.

### 2.3 Context layout, from 0x4130580 (the copy constructor)

The constructor zeroes the first 0x28 bytes, then copies from the source:

| Offset | Field | Note |
| --- | --- | --- |
| +0x18 | refcounted sub-object | `++**(u32**)(std::move(src+0x18))`, the "facet/worker" side; 0x41D21D0 uses `*(ctx+0x18)+8` to reach the facet |
| +0x28 | source +0x28 | 8 bytes |
| +0x30, +0x38 | source +0x30 (16 bytes) | copied as one OWORD |
| +0x40 | source +0x40 | |
| +0x48 | source +0x48 | capability mask, then overwritten by the hook with `caps(parent)` |
| +0x60 | hash table copy | 0x49743950 style copy, with an intrusive list splice |
| +0x68 / +0x70 | refcounted pair | |
| +0x78 / +0x80 | refcounted pair | |
| +0x88 / +0x90 | refcounted pair | |
| +0x98 | source +0x98 | pending work pointer, used by the resume wrapper |
| +0xA0 / +0xA1 | source | flags |
| +0xA2, +0xA3, +0xA4 | 256 / source / 0 | |
| +0xA8 (16 bytes) | source +0xA8 | |
| +0xB0 | source +0xB0 | |

Total 0xB8. `0x41D4840(dstL, srcL)` is the field-wise update of an existing context: it reads
`*(dstL+0x48)` and `*(srcL+0x48)`, copies the same field set, and writes
`ctxDst->+0x48 = ctxSrc->+0x48` at 0x41D4919. It requires both threads to already have a context
(null destination crashes), which is why the engine only calls it on pooled threads or on threads
created earlier, never on a fresh factory result.

### 2.4 The thread pool helper

0x41D7A20 (440 bytes) is the "thread for this script" accessor:

- `L_src = *(lua_State**)(*(u64*)holder + 0x28)`;
- `ctx = *(u64*)(L_src + 0x48)`;
- pops a 16 byte thread handle from the vector at `*(ctx+0x18)+0x28` when non-empty, then
  `0x41D4840(pooledL, L_src)` to stamp the pool thread with the script's identity;
- otherwise calls 0x41D73E0 and returns the fresh handle.

This confirms the design intent: pooled threads are re-stamped with 0x41D4840, fresh threads get
their context from the hook.

## 3. The resume entry, 0x41D21D0

Recorded in `docs/OFFSETS.md` and `docs/IDA-VERIFY.md` as `ScriptContextResume` with medium
confidence and a competing candidate 0x49E7330. This pass adds independent support for 0x41D21D0:
it is the callee of all four callback-invocation entry points, and it calls 0x41D3540, which
calls 0x41D3D10, which calls the actual VM resume 0x25577C0 (`lua_resume`). 0x49E7330 has none
of those call relationships.

### 3.1 Signature

```c
// __fastcall, 4276 bytes
void* __fastcall ScriptContextResume(
    void*   workerFacetPlus9E8,  // rcx: facet + 0x9E8
    void*   outStatus24,         // rdx: { int code; void* handle; int sub; }
    void*   threadHandle16,      // r8 : { object; control } with object+0x28 == lua_State*
    int     nargs,               // r9d
    uint8_t useName,             // stack: nonzero enables the pending-name path
    void*   nameStringRef);      // stack: StringRef* { char* data; size_t size; }
```

### 3.2 Preconditions

1. `threadHandle16` non-null, `*threadHandle16` non-null, `handle->object+0x28` a non-null
   `lua_State*`.
2. `L+0x48` non-null. The wrapper reads it into `v122` and 0x41D3540 then dereferences
   `*(v122+0x18)` unconditionally. A thread with a null context does not "fail gracefully", it
   faults.
3. `facet = *(u64*)(*(u64*)(L+0x48) + 0x18); facet = *(u64*)(facet + 8);` and the caller passes
   `facet + 0x9E8`. `facet+0x15E8` must be less than 3 (0x41AC050 style assertion, and every
   engine caller checks it before calling).
4. The thread must have work on it: the early-out at 0x41D2404 returns status 0 when
   `ci == base_ci && base == top && status(+3) == 0`. In practice `base != top` because a
   function has been pushed.
5. `nargs >= 0` and there must be `nargs` values above the function on the stack. The primitive
   0x25577C0 computes the function slot as `top - 16*nargs`.
6. Thread status at `L+3` must be 0 for a normal resume; 1 or 6 (yielded) takes the "cannot
   resume" path, which for a callback becomes a throw.
7. The thread must belong to the same VM/facet as the caller; the factory hook guarantees this if
   the parent did.

### 3.3 Status code, 24 bytes out

| code | meaning | extras |
| --- | --- | --- |
| 0 | completed | +8 result handle, sub 0 |
| 1 | yielded / blocked | +8 result handle, sub 1 or 6 |
| 2 | error | +8 error object handle, converted to `std::runtime_error` by 0x41D45F0 |
| 5 | stack overflow or preparation failure | early returns inside 0x41D3D10 |

### 3.4 Inner chain

```
0x41D21D0  facet validation, telemetry scope, status translation
  0x41D3540  profiler/timing wrapper, "FLog::ScriptContext" scope, pending-name log
    0x41D3D10  clears the pending slot, sets the script name, hooks, depth counter (limit 200) at a7
      0x25577C0  lua_resume(L, from = 0, nargs)
        0x2557610  resume precondition check
        0x2551B80  frame reset / error recovery
        0x25576C0  resume-with-status
```

0x41D3D10 also supports a "no-yield" path (`a5 != 0` builds an execution scope and can refuse to
resume when the thread is in the wrong state), which is how the engine prevents callbacks from
yielding.

### 3.5 Deriving the facet from a thread

```c
uint64_t ctx   = *(uint64_t*)(L + 0x48);        // security context
uint64_t sub   = *(uint64_t*)(ctx + 0x18);      // refcounted sub-object
uint64_t facet = *(uint64_t*)(sub + 8);         // worker facet
void*    a1    = (void*)(facet + 0x9E8);        // argument expected by 0x41D21D0
```

That is exactly the sequence 0x41D4990 uses before its own call, so it is not a guess.

## 4. Can a module call this path with a loader-built closure?

### 4.1 No, and here is why the answer is structural

- The function has no closure parameter (section 1.1). The callable is fetched from the registry
  at `Script+0x34` (section 1.2 step 3).
- The parent state, and therefore the security context that the child inherits, comes from the
  locked script object at `+0x28`. A module cannot supply that state and keep the object alive
  across the weak_ptr lock without owning a real script object.
- The argument records are marshalled by 0x40892A0 from engine structures, not from a raw TValue.

So the "attach our closure through the engine's script setup" idea does not work through
0x41D45F0. The engine never asks the caller what to run.

### 4.2 What a real Script Instance would need

To satisfy 0x41D45F0, an object must present all of the following at once:

| Field | Value |
| --- | --- |
| +0x10 | non-zero validity token checked by the weak lock |
| +0x18 | valid std::weak_ptr control block that keeps the object alive |
| +0x28 | live `lua_State*` of the script's thread, in the same VM |
| +0x34 | integer id whose registry slot holds the callable |
| behind it | an Instance with ClassDescriptor name "Script" or "LocalScript", a valid `+0x18` descriptor pointer, a parent in the DataModel tree, and engine-side bytecode linking |

### 4.3 Creating one: what exists and what does not

- Instance allocation: not covered. `docs/REAL-OBJECT-BINDING.md` section 10 states
  `Instance.new` "needs the reflection factory plus a valid parent and a script identity. Not
  covered by any RVA in this report. Do not fake it with a hand-built object". Nothing in this
  pass changes that. Confidence that a module can build a legal Script instance offline: **low**,
  and I would not ship it.
- Bytecode attachment: a Script's compiled chunk is produced by the engine linker, not by a field
  write we can prove. The deserializer 0x25781D0 leaves `Proto+0x28` null (already proven in
  `docs/CAPABILITY-RESOLUTION.md` section 6), so even a real Script fed from a dumped chunk would
  run with a zero provider unless the linker is the one that stamps it.
- Registry slot at `+0x34`: set by engine script startup. Offline we cannot show what value it
  takes or when, so we cannot fabricate a holder that survives the registry lookup.

Verdict: a real instance is required and we have no verified build path. Do not plan around it.

### 4.4 The closest thing that does accept a live closure

0x426F400 (1620 bytes) prepares a callback invocation and does accept a live closure:

- locks a script holder, pops or creates a thread through the same pool logic as 0x41D7A20;
- on the pooled path calls `0x41D4840(pooledL, scriptL)` to stamp the script identity;
- `0x40EDAF0(threadL, holder)` pushes the script-bound value;
- checks stack room for `nargs + 1`, then moves the callable and arguments from the *caller's*
  state onto the new thread (value transfer 0x40D9EF0), and returns an invocation descriptor.

It still needs the same weak-ptr script holder as its third argument, so it is not usable either
without a real script. Its value is as confirmation that the engine's only closure-accepting path
is gated on a script holder, not on a closure.

## 5. Recommended sequence

The workable "engine identity" path is not 0x41D45F0. It is: create the thread with the engine
factory so the engine itself builds a real security context, then run the loader closure on that
thread through the engine resume. Only the per-chunk provider remains manual, and that mechanism
is already documented and validated.

### 5.1 Steps

1. Pick a privileged parent thread `L_p`. It must already have `L_p+0x48 != 0`. Use the module's
   current engine thread only after its caps resolve to what you want, because the child inherits
   `caps(L_p)`, which is the *effective* mask (base AND the parent frame's Proto provider). If the
   parent frame is a loader chunk with a null provider, the child gets 0.
2. Create the child with 0x41D73E0 (`out16`, `L_p`). The hook 0x41B75E0 runs automatically:
   fresh 184 byte context, mask = `caps(L_p)`, stored at `child+0x48`.
3. Read `child = *(lua_State**)(out16.object + 0x28)` and assert `*(u64*)(child+0x48) != 0`.
4. Push the loader closure onto `child` with the existing loader path. Leave it at the bottom of
   the fresh stack.
5. Stamp `Proto+0x28` with the module's MaxCapabilities qword using the p-f encoding from
   `docs/CAPABILITY-RESOLUTION.md` section 8. This is still required: effective caps are
   `base & provider`, and the loader leaves the provider null.
6. Resume. Two options:
   - minimal: `0x25577C0(child, 0, nargs)` = `lua_resume(child, from = 0, nargs)`;
   - full engine path: `0x41D21D0(facet + 0x9E8, &status24, &handle16, nargs, 0, 0)` with the facet
     derived per 3.5, which gives the engine's own validation, name scoping and status mapping.
7. Keep the 16 byte handle pair alive for the thread's lifetime, or leak it deliberately.

### 5.2 Snippet

```cpp
// RVAs, base 0x7FF658180000
constexpr uintptr_t kCreateThread   = 0x41D73E0; // (Handle16* out, lua_State* parent) -> out
constexpr uintptr_t kCaps           = 0x4120150; // (lua_State* L) -> uint64_t
constexpr uintptr_t kAlloc          = 0x4956040; // (size_t) -> void*
constexpr uintptr_t kFree           = 0x4955AC0;
constexpr uintptr_t kCtxCtor        = 0x4130580; // (void* dst, void* srcCtx) -> dst
constexpr uintptr_t kCtxDtor        = 0x4130800;
constexpr uintptr_t kCtxFieldCopy   = 0x41D4840; // (lua_State* dst, lua_State* src)
constexpr uintptr_t kLuaResume      = 0x25577C0; // (L, from, nargs) -> int
constexpr uintptr_t kScriptResume   = 0x41D21D0; // (facet+0x9E8, Status24*, Handle16*, nargs, u8, StringRef*)

struct Handle16 { void* object; void* control; };
struct Status24 { int code; void* handle; int sub; };

// 1..3: engine-created thread with an engine-built security context
static lua_State* CreateScriptChild(lua_State* parent)
{
    if (!parent || !*(void**)((char*)parent + 0x48))
        return nullptr;                        // hook would dereference null

    Handle16 h{};
    ((void*(__fastcall*)(Handle16*, lua_State*))kCreateThread)(&h, parent);
    if (!h.object)
        return nullptr;

    lua_State* child = *(lua_State**)((char*)h.object + 0x28);
    return child;                              // child+0x48 already a real context
}

// Optional: stamp an existing thread from a known good one (engine field copy)
static void AttachFrom(lua_State* dst, lua_State* src)
{
    if (!dst || !src)
        return;

    if (!*(void**)((char*)dst + 0x48))
    {
        void* ctx = ((void*(__fastcall*)(size_t))kAlloc)(0xB8);
        if (!ctx)
            return;
        ctx = ((void*(__fastcall*)(void*, void*))kCtxCtor)(
            ctx, *(void**)((char*)src + 0x48));
        *(uint64_t*)((char*)ctx + 0x48) =
            ((uint64_t(__fastcall*)(lua_State*))kCaps)(src);
        *(void**)((char*)dst + 0x48) = ctx;
    }
    else
    {
        ((void(__fastcall*)(lua_State*, lua_State*))kCtxFieldCopy)(dst, src);
    }
}

// 6..7: run the loader closure that is already on the child stack at base
static int RunOnChild(lua_State* child, Handle16* handle, int nargs, bool fullEnginePath)
{
    if (fullEnginePath)
    {
        uint64_t ctx   = *(uint64_t*)((char*)child + 0x48);
        uint64_t sub   = *(uint64_t*)(ctx + 0x18);
        uint64_t facet = *(uint64_t*)(sub + 8);

        Status24 st{};
        ((void*(__fastcall*)(void*, Status24*, Handle16*, int, unsigned char, void*))kScriptResume)(
            (void*)(facet + 0x9E8), &st, handle, nargs, 0, nullptr);
        return st.code;                        // 0 ok, 1 yielded/rejected, 2 error
    }

    return ((int(__fastcall*)(lua_State*, lua_State*, int))kLuaResume)(child, nullptr, nargs);
}
```

Order that matters: create the child **before** pushing the closure, and stamp the Proto **before**
resuming. The hook resolves the parent's caps at creation time, so a Proto stamp applied to the
parent afterwards does not retroactively fix a child created earlier.

### 5.3 Fallbacks, in order of preference

| Rank | Method | When | Confidence |
| --- | --- | --- | --- |
| 1 | 0x41D73E0 + hook (section 5.1) | always available, engine-native context | medium-high |
| 2 | 0x41D4840 from a live real script thread | only if a privileged script thread is reachable at runtime | medium |
| 3 | allocate 0xB8 + 0x4130580 + 0x4120150 mask, store at `L+0x48` | when the parent has no usable context, or for a thread created before this module loaded | medium; engine functions only, no field guessing except `+0x48` |
| 4 | copy the context pointer from a live thread (current module behaviour) | last resort; shared pointer aliasing, lifetime tied to the source thread | medium, already field-proven |
| 5 | fabricate the context in module heap | never; the collector/teardown paths free it with 0x4955AC0, and 0x41D4840 mutates it | unsafe |
| 6 | 0x41D45F0 with a forged Script instance | not recommended, no verified instance factory or bytecode link path | low |

### 5.4 Failure modes to expect

- Crash at 0x4130580 inside the hook if the parent's `+0x48` is null.
- Crash in 0x41D3540 if the thread's `+0x48` is null and 0x41D21D0 is used. 0x25577C0 does not
  have that dereference, so the minimal resume survives a missing context until the first guard
  call (0x4120150) runs.
- Status 2 from 0x41D21D0 is an error object, not a C++ exception: check the code yourself.
- Status 1 from a callback means "cannot yield" territory; treat it as failure.
- `facet+0x15E8 >= 3` aborts inside 0x41D21D0 with "Invalid facet access". Derive the facet from
  the thread you are about to resume, not from a cached one belonging to another thread.
- A child created from a loader-chunk parent inherits `caps = 0`; stamp the parent's Proto first
  if you want the child to inherit anything.

## 6. Open items

1. `Script+0x34` semantics: the registry id and what value occupies that slot. Not resolved. It
   only matters for the 0x41D45F0 route, which we are not recommending.
2. Whether the engine linker stamps `Proto+0x28` for compiled chunks, and from which object. If it
   does, compiling our source through the engine's own `loadstring` would remove the last manual
   write. Worth one pass, since it is the only remaining gap between our closure and a fully
   engine-built one.
3. Runtime confirmation that `global_State+0x658` is 0x41B75E0 in the live client (read the slot,
  compare with base + 0x41B75E0). Cheap and decisive.
4. The 0x49E7330 candidate for `ScriptContextResume`. This pass weakens it: it is not called by
  any of the four callback entry points.

## 7. Corrections to earlier docs

- `docs/ENGINE-THREAD-DESIGN.md` section 3.3: "the attach happens deeper ... not found in this
  pass". Found: `global_State+0x658` hook, RVA 0x41B75E0, called at the end of 0x41D73E0.
- `docs/ENGINE-THREAD-DESIGN.md` section 3.4 option 2 (allocate a GC userdata for the security
  object) is unnecessary and wrong: the object is a 184 byte plain heap allocation, not a GC
  userdata. Use 0x4956040 + 0x4130580 or the factory hook.
- `docs/REAL-OBJECT-BINDING.md` appendix labels 0x412F350 as `GetLuaStateForInstance`. It is
  not: it takes a facet, calls 0x41B6FE0(facet+0x18) and returns a 64 bit hash of the result at
  +0x288. Do not use it to get a Lua state from an Instance.
