# The parallel property-write guard

Status: offline static analysis of the flat dump only. No live client was touched.
Image: `<home>\AppData\Local\Temp\executor-dump\host-52320.pe`
(flat image, file offset == RVA, imagebase 0x7FF658180000). IDA session `host-52320-flat.pe`.
All addresses are RVAs unless written as absolute VAs.

Related documents: `docs/SECURITY-OBJECT.md`, `docs/CAPABILITY-RESOLUTION.md`,
`docs/ENGINE-THROW-SITES.md`.

Confidence markers: **proven** (disassembly read end to end, every branch accounted for),
**high** (more than one independent site agrees), **medium** (one site, or semantics
inferred from shape), **open** (not resolved in this pass).

## 0. Answers in one line each

| Question | Answer |
| --- | --- |
| Guard that raises "Property %s.%s is not safe to write in parallel" | **0x4109BE0**, a noreturn-on-failure helper called from the instance property setter. Siblings: 0x4109D80 (function call) and 0x4109F20 (event access). |
| Exact "parallel" condition | `G = *(QWORD*)(*(QWORD*)(*(QWORD*)(L+0x48) + 0x18) + 8); parallel = G && *(BYTE*)(G + 0x55D)`. Nothing else decides parallel/serial. |
| Which object is that | Not the `lua_State`, not the security object, not the identity enum, not the capability mask. It is a third object reached through the security object: a per-context phase and write-lock block, at `[B+0x100]` where `B = [[L+0x48]+0x18]+8`. |
| What a thread needs for the serial path | A security object whose `+0x18` points at a context whose `+0x100` block is null or has `+0x55D == 0`. The Actor shared_ptr at `+0x78` only matters for LocalSafe properties. |
| Minimal safe patch | 1 byte: `*(uint8_t*)(base + 0x4109BE0) = 0xC3` (return before the check). Optional second and third byte for calls and events. Data-only alternative in section 8.2. |
| Why the earlier scan found no reference | There is no offset table and no formatter pool. The anchor RVA `0x742FFE9` lands **25 bytes inside** the LocalSafe string, so nothing can ever reference it. String starts are listed in section 2. |

## 1. What was wrong with the earlier string hunt

The message family is a set of ordinary NUL terminated literals in `.rdata`, one
every 0x30 to 0x38 bytes with zero padding between them. There is no struct-of-strings,
no message id table, and no indirection of any kind.

The anchor given in the task, `0x742FFE9`, is not the start of any string. The string it
belongs to starts at `0x742FFD0`:

    "LocalSafe property %s.%s is not safe to write in parallel from script that is not part of the same Actor"

    0x742FFD0 + 25 == 0x742FFE9, which is the space before "is not safe to write".
    A scan for references to 0x742FFE9 is guaranteed to return zero, forever.

The references themselves are plain `lea rcx,[rip+disp32]` in tiny cold functions that
raise the error. They are not inlined into the parent handler, so IDA gives each one its
own `sub_xxx` name, which is why a scan anchored at a call site in the parent handler
would also have missed them.

A raw scan that reads every 4 byte little endian value `v` at file offset `p` and tests
`p + 4 + v` against the exact string starts finds all of them in one pass. That is the
recipe used here and it is reproduced in section 10.

## 2. String table (exact starts)

| RVA | Text |
| --- | --- |
| 0x742FBF0 | `Property %s.%s is not safe to read in parallel` |
| 0x742FFD0 | `LocalSafe property %s.%s is not safe to write in parallel from script that is not part of the same Actor` |
| 0x7430040 | `Object of type %s must be part of an Actor for LocalSafe property %s.%s to be writable in parallel` |
| 0x74300A8 | `Property %s.%s is not safe to write in parallel` |
| 0x74300E0 | `LocalSafe function %s.%s is not safe to call in parallel from script that is not part of the same Actor` |
| 0x7430150 | `Object of type %s must be part of an Actor for LocalSafe function %s.%s to be callable in parallel` |
| 0x74301B8 | `Function %s.%s is not safe to call in parallel` |
| 0x74301E8 | `Event %s.%s is not safe to access in parallel` |
| 0x7430218 | `Callback %s.%s is not safe to access in parallel` |

The same region also holds the three non-parallel variants that share the descriptor fields
and are worth knowing about, because they sit on the same code path:

| RVA | Text |
| --- | --- |
| 0x742FE90 | `{} {}.{} is not safe for use in AuroraScripts and may cause mispredictions` |
| 0x742FEE0 | `Writing to {}.{} is not allowed for simulation callbacks` |
| 0x742FF20 | `Writing to {}.{} is not allowed for simulation callbacks on Instances in the DataModel` |

## 3. The three raisers

Each raiser is a leaf function, formatted with printf style `%s`, ending in an `int3` pad
with no return path after the error call. All three reach the same gate.

| RVA | Range | Raises |
| --- | --- | --- |
| **0x4109BE0** | 0x4109BE0..0x4109D71 | property write (3 messages) |
| 0x4109D80 | 0x4109D80..0x4109F11 | function call (3 messages) |
| 0x4109F20 | 0x4109F20..0x4109F7B | event access (1 message) |

The "Callback %s.%s is not safe to access in parallel" case has no separate raiser: it is
inlined in the setter at 0x411A673 and again near 0x411ADxx, inside the `kind == 4` branch.
That branch has no actor comparison and no LocalSafe variant.

The error is not a Lua error. The shared printer is:

    0x4973AA0  void __noreturn f(char* fmt, ...)
               va_start; build std::string; CxxThrowException(&obj, &TI for .?AVruntime_error@std@@)

So the observable failure is a C++ `std::runtime_error` (SEH code 0xE06D7363, throw info for
`std::runtime_error`), not a `lua_exception` with status 2. That is a useful discriminator
when triaging a crash dump: a parallel guard hit and a Lua runtime error look nothing
alike.

Two helpers used by all three raisers:

    0x6F6F50  char* TStringToCStr(TString* s)   { return s->len < 0x10 ? (char*)s : *(char**)s; }
    0x4973AA0 the throwing formatter above

## 4. The gate, proven

`0x4109F20` is the cleanest witness because it does nothing except the gate and one
message. Full body:

    4109F20  sub     rsp, 28h
    4109F24  test    rcx, rcx                    ; rcx = lua_State* L
    4109F27  jz      short loc_...F2F
    4109F29  mov     rax, [rcx+48h]              ; S = L->security
    4109F2D  jmp     short loc_...F31
    4109F2F  xor     eax, eax
    4109F31  mov     rax, [rax+18h]              ; A = S->[0x18]      no null check
    4109F35  mov     rcx, [rax+8]                ; B = A->[0x8]       no null check
    4109F39  mov     rax, [rcx+100h]             ; G = B->[0x100]
    4109F40  test    rax, rax
    4109F43  jz      short loc_...F4E            ; G == 0      -> serial, return
    4109F45  cmp     byte ptr [rax+55Dh], 0
    4109F4C  jnz     short loc_...F53            ; G[0x55D] != 0 -> parallel, throw
    4109F4E  add     rsp, 28h
    4109F52  retn
    4109F53  mov     rcx, [rdx+8]                ; descriptor name TString
    4109F57  call    sub_7FF658876F50
    4109F5C  mov     rcx, [rdx+30h]
    4109F60  ...
    4109F6F  lea     rcx, aEventSSIsNotSa        ; "Event %s.%s is not safe to access in parallel"
    4109F76  call    sub_7FF65CAF3AA0

So the whole "am I parallel" question is one byte:

    parallel(L) == (*(BYTE*)(*(QWORD*)(*(QWORD*)(*(QWORD*)(L + 0x48) + 0x18) + 8) + 0x100) + 0x55D) != 0

with two null guards: `G == 0` means serial, and `G[0x55D] == 0` means serial.

### 4.1 The chain is the same in 40 places

The four instruction shape above appears at least 40 times in `.text`, always reached from
`[L+0x48]`, always reading the same byte. Representative sites:

| Site | Context |
| --- | --- |
| 0x40C5647 | property write helper, also reads `[L+0x48]+0x78` |
| 0x40F46FC | `ConnectParallel` validator |
| 0x40F4F6F | `ConnectParallel` validator |
| 0x4109C15 | write raiser 0x4109BE0 |
| 0x4109DB5 | call raiser 0x4109D80 |
| 0x4109F39 | event raiser 0x4109F20 |
| 0x411A673 | callback branch of the setter |
| 0x41AC0AC | `Invalid access` validator 0x41AC050 |
| 0x41CD402 | generic access helper |

None of them ever reads a vtable from `G`. `G` is a plain data structure. That is why there is
no RTTI name to recover even though this image does carry RTTI (contrary to an earlier
note in `docs/SECURITY-OBJECT.md`: `.?AV...` descriptors do exist above RVA 0x81BFAF8).

### 4.2 What the same object carries (runtime cross-check)

The `Invalid access` validator at 0x41AC050 takes the context object, asserts that it is the
currently active one, and uses the block at `+0x100` as a write lock:

    if ( *(QWORD*)(B + 0x100) == 0
      || ( *(BYTE*)(*(QWORD*)(B + 0x100) + 0x55D) == 0
           && *(QWORD*)(*(QWORD*)(B + 0x100) + 0x700) != GetCurrentThreadId() )
      || *(QWORD*)(A + 8) != B )
        raise "Invalid access"

So `G = B[0x100]` is a phase plus write-lock block:

| Offset | Meaning | Evidence |
| --- | --- | --- |
| G+0x00.. | opaque | not read on these paths |
| G+0x55D | **parallel phase, this is the guard byte** | proven, section 4 |
| G+0x700 | owning thread id of the write lock | 0x41AC050, compared against a thread id helper; **medium** that the helper is GetCurrentThreadId |

That gives a clean way to verify the model at runtime without guessing: read the chain,
and check that the byte flips to 1 only while the engine is inside a parallel dispatch.

## 5. The write raiser in full

    // RVA 0x4109BE0, void, noreturn on failure
    void CheckParallelPropertyWrite(lua_State* L, Instance* inst, Descriptor* d)
    {
        if (d->parallelSafety_40 == 15)                  // 15 = unrestricted
            return;

        S = *(QWORD*)(L + 0x48);                         // security object, no null check
        A = *(QWORD*)(S + 0x18);                         // no null check
        B = *(QWORD*)(A + 8);                            // no null check
        G = *(QWORD*)(B + 0x100);
        if (G == 0 || *(BYTE*)(G + 0x55D) == 0)          // serial
            return;

        target = ((GetActor_t**)inst)[17](inst);         // shared_ptr<Actor> in/out
        // take a reference on S->actor (+0x80 control block, count at +0x08)
        threadActor = G_ref ? *(QWORD*)(S + 0x78) : 0;

        if (d->parallelSafety_40 != 7)                   // 7 = LocalSafe
            raise("Property %s.%s is not safe to write in parallel", d->owner->name, d->name);

        if (threadActor == 0 || target.ptr != threadActor)
        {
            if (target.ptr == 0)
                raise("Object of type %s must be part of an Actor for LocalSafe property %s.%s "
                      "to be writable in parallel", inst->className, d->owner->name, d->name);
            raise("LocalSafe property %s.%s is not safe to write in parallel from script that "
                  "is not part of the same Actor", d->owner->name, d->name);
        }
        // release both shared_ptrs and return
    }

Disassembly of the decision block, which is the part worth memorising:

    4109BF5  cmp     byte ptr [r8+40h], 0Fh     ; descriptor parallel class
    4109BFA  jz      loc_...CBB                 ; 15 -> return
    4109C00  test    rcx, rcx                   ; L
    4109C05  mov     rdi, [rcx+48h]             ; S
    4109C0D  mov     rax, [rdi+18h]             ; A   (unchecked)
    4109C11  mov     rcx, [rax+8]               ; B   (unchecked)
    4109C15  mov     rax, [rcx+100h]            ; G
    4109C1C  test    rax, rax
    4109C1F  jz      loc_...CBB                 ; G == 0 -> return
    4109C25  cmp     byte ptr [rax+55Dh], 0
    4109C2C  jz      loc_...CBB                 ; serial -> return
    4109C32  mov     rax, [rdx]                 ; instance vtable
    4109C35  lea     rdx, [rsp+var_18]          ; shared_ptr out
    4109C3D  mov     rax, [rax+88h]             ; slot 17
    4109C44  call    __guard_dispatch_icall      ; Instance::GetActor()
    4109C54  mov     rdx, [rdi+80h]             ; S->actor control block
    4109CCB  mov     rax, [rdi+78h]             ; S->actor payload
    4109C88  cmp     byte ptr [rbx+40h], 7       ; LocalSafe?
    4109C8C  jnz     loc_...D49                 ; no -> "Property %s.%s is not safe to write in parallel"
    4109C97  test    rax, rax                   ; thread has no Actor?
    4109C9A  jz      loc_...CE2
    4109C9C  cmp     rdx, rax                   ; target actor == thread actor?
    4109C9F  jnz     loc_...CE2

### 5.1 The descriptor fields involved

| Offset | Meaning | Evidence |
| --- | --- | --- |
| d+0x08 | property name (`TString*`) | 0x4109CE2, formatted as `%s` |
| d+0x30 | owning class descriptor, `+0x08` is its name | 0x4109CEB |
| d+0x40 | **parallel safety class: 15 unrestricted, 7 LocalSafe, anything else throw** | proven |
| d+0x41 | `== 1` enables the AuroraScripts misprediction log | 0x410A960 |
| d+0x42 | `== 0` gates the simulation callback message | 0x41095E0 |
| d+0xAC | dword flags, **bit 4** decides whether the raiser is consulted at all | 0x411A40E, 0x411AB92 |

The bit 4 test at the call site is:

    411A40E  mov     eax, [rdi+0ACh]
    411A414  shr     eax, 4
    411A417  test    al, 1
    411A419  jz      loc_...A72D           ; not flagged, skip the guard entirely
    411A422  mov     rdx, [rdx]
    411A425  call    sub_7FF65C289BE0      ; the raiser

So there are two independent reasons a write never reaches the guard: the descriptor is not
flagged with bit 4 at `+0xAC`, or the descriptor says 15 at `+0x40`.

## 6. How a property write reaches the guard

    Instance __newindex                 0x410F5E0
      -> property id from the name      0x410F5E0 body, global table at 0x8483460
      -> class descriptor hash          desc+0x1E8 count, +0x1F0 index, +0x1F8 entries, +0x200 mask
      -> entry { descriptor*, kind }    entry is 16 bytes, kind at +0x08
      -> setter                         0x411A3E0 (kind 0 non-callback), 0x411AB60 (variant)
      -> descriptor bit test            0x411A414
      -> raiser                         0x4109BE0

The global table at `0x8483460` is an array of qword member descriptor pointers indexed by
property id:

    410F93D  mov     edx, [rsp+var_E8]           ; property id
    410F941  mov     rax, [rbx+1F0h]             ; index array
    410F948  mov     r9d, [rax+rdx*4]
    410F94C  mov     eax, [rbx+200h]             ; mask
    410F952  and     r9, rax
    410F955  shl     r9, 4                      ; * 16
    410F959  add     r9, [rbx+1F8h]              ; entries
    410F96F  call    sub_7FF65C29A3E0           ; setter

The setter then does the capability work (0x410F5E0 has the "lacking capability" path), the
bit 4 test, the raiser, and finally `sub_7FF65C2AEED0(L, instance, 0)` to commit.

There is **no** parallel branch anywhere in 0x410F5E0. The handler does not ask "am I
parallel" and does not choose between a serial and a parallel implementation. The single
decision point for property writes is inside 0x4109BE0.

## 7. Q2: what makes a thread serial

The guard reads exactly four things, in this order:

1. `d->parallelSafety_40`, a static property attribute.
2. `G`, reached from the thread's own `[L+0x48]`.
3. `G->byte_55D`.
4. For LocalSafe only: `S->actor` (a `shared_ptr<Actor>` at `S+0x78` payload and
   `S+0x80` control block) against `Instance::GetActor()`.

It does **not** read `S+0x30` (identity), `S+0x48` (capability mask), or `S+0xA1`. Writing
identity 8 or a full mask changes nothing here. That is the trap this guard sets for the
old module recipe: the fields the module already knows how to set are irrelevant, and the
field that decides the outcome is three pointer hops away.

So the serial path needs:

    S != 0                          and  *(QWORD*)(S + 0x18) != 0        (else fault, not throw)
    A = *(QWORD*)(S + 0x18)         and  *(QWORD*)(A + 8)      != 0
    B = *(QWORD*)(A + 8)            and  ( *(QWORD*)(B + 0x100) == 0
                                        or *(BYTE*)(*(QWORD*)(B+0x100) + 0x55D) == 0 )

Concretely, a thread counts as a serial script context when its security object points at a
context whose phase block is not in the parallel write phase. That state is not attached to
the thread by any identity value, capability bit, or actor pointer. It is a property of the
context the thread was bound to.

### 7.1 Explaining the LocalSafe variants

For a descriptor with `+0x40 == 7` the gate is not the whole story. Passing requires:

    S->actor != 0  &&  Instance::GetActor(target) == S->actor

`Instance::GetActor()` is vtable slot 17, offset `+0x88`, returning `shared_ptr<Actor>`.
This is confirmed by an RTTI descriptor for the bound function at RVA 0x8336210:

    .?AV?$BoundFuncDesc@VInstance@RBX@@$$A6A?AV?$shared_ptr@VActor@RBX@@@std@@XZ$0A@

The "thread Actor" side of the comparison is proven twice, independently, by the
`ConnectParallel` validator at 0x40F4960, which compares `*(QWORD*)(S+0x78)` against
`sub_7FF65C27B680(scriptInstance)` (RVA 0x40FB680, "the script's Actor") and emits:

    0x742F260  "The currently executing script thread is associated with an Actor that is different from the script's Actor"
    0x742F340  "The currently executing script thread is associated with an Actor however the script is not parented to an Actor"
    0x742F420  "The currently executing script thread is not associated with an Actor even though the script is parented to an Actor"

So the engine itself models "thread Actor" at `S+0x78` and "script Actor" as the Instance's
Actor. The write guard uses the first against the Instance's Actor.

### 7.2 A hazard worth flagging

`0x4109BE0` dereferences `[S+0x18]` and `[A+8]` with **no null check**, and only `G` at
`+0x100` is checked. `CopySecurity` (0x41D4840) does not copy `+0x18`, and it does not
copy the Actor pair at `+0x78` either.

Consequence for the module: if you hand build a security object, or clone one and zero the
tail, and you leave `+0x18` null, the first property write from that thread faults at
0x4109C11 (`mov rcx,[rax+8]` on a null A). It will not raise a message, it will access
violate. `+0x18` must be copied from a live engine thread as an uncounted alias, exactly
like the `+0x48` share recommended in `docs/SECURITY-OBJECT.md` section 6.1.

## 8. Q3: the minimal safe patch

### 8.1 Recommended: one byte per raiser

The raisers exist only to throw. Nothing they do has a side effect that the caller needs:
every refcount taken inside the gated block is also released inside it, and the function is
declared noreturn on the failure path. So returning at entry is behaviourally identical to
"this write is allowed", and it cannot unbalance the stack because the first instruction is
a homed store into the caller's shadow space, not a push.

    // property writes (covers all three write messages)
    *(uint8_t*)(base + 0x4109BE0) = 0xC3;   // ret

    // optional, same reasoning:
    *(uint8_t*)(base + 0x4109D80) = 0xC3;   // Function %s.%s is not safe to call in parallel
    *(uint8_t*)(base + 0x4109F20) = 0xC3;   // Event %s.%s is not safe to access in parallel

Original first bytes, for verification before and after:

    0x4109BE0: 48 89 5C 24 08 48 89 74 24 10   mov [rsp+8],rbx ; mov [rsp+10h],rsi
    0x4109D80: 48 89 5C 24 08 48 89 74 24 10   identical prologue
    0x4109F20: 48 83 EC 28 48 85 C9 74 ...     sub rsp,28h ; test rcx,rcx

Cost: the check is global to the process. The engine's own parallel scripts would no longer
be stopped from writing a non parallel safe property, so a genuine race that the engine
currently turns into a clean message would instead be a silent race. In practice the only
extra writer is the injected thread, and a sane module does not touch the same Instance
from two threads at once, so the exposure is small. Write the tradeoff into the module's
notes rather than pretending the patch is free.

### 8.2 Data-only alternative, no code patch

Resolve the chain once and clear the byte:

    uint64_t L  = ...;                                   // our thread
    uint64_t S  = *(uint64_t*)(L + 0x48);
    uint64_t A  = *(uint64_t*)(S + 0x18);
    uint64_t B  = *(uint64_t*)(A + 8);
    uint64_t G  = *(uint64_t*)(B + 0x100);
    if (G) *(uint8_t*)(G + 0x55D) = 0;                   // serial for everyone on this context

This leaves all code intact and is trivially reversible, but it has the same process-wide
scope as 8.1 and it depends on the engine not rewriting the byte. No writer of this
specific object was located in this pass (the four `+0x55D` stores found in `.text` belong to
unrelated classes at 0x197Axxx and 0x19FExxx, verified by reading their surrounding code),
so the byte is probably set once at context construction, but treat that as **open** and
re-assert it after each run rather than assuming it sticks.

### 8.3 What not to do

Do not repoint `S+0x18` at a private shim context. The `Invalid access` validator at
0x41AC050 compares `[A+8]` against the live context pointer and raises when they differ, and
the same block at `+0x100` carries the write lock whose owner thread id it checks. A shim
gets you past the parallel gate and straight into a different throw.

Do not clone the security object and zero `+0x18`. See 7.2: that is an access violation,
not a message.

Do not bother with identity or the capability mask. They are not read here.

## 9. Validation

Offline, from the dump, no client:

    1. Confirm the anchor is mid string:
         bytes at 0x742FFD0 start "LocalSafe property %s.%s "
         0x742FFD0 + 25 == 0x742FFE9

    2. Enumerate references. For every file offset p and every 4 byte LE value v at p,
       test whether (p + 4 + v) equals one of the exact string starts in section 2.
       Hits for the write message: 0x4109D68 (lea at 0x4109D65).
       No 8 byte absolute pointers to these strings exist anywhere in the image.

    3. Read the three raisers:
         B + 0x4109BE0, B + 0x4109D80, B + 0x4109F20

    4. Confirm the chain count. Search for the four instruction shape
         mov rax,[S+18h] ; mov rcx,[rax+8] ; mov rax,[rcx+100h] ; cmp byte [rax+55Dh],0
       Expect 40 or more sites, all reading `+0x55D` and never a vtable.

    5. Confirm the Actor field independently:
         B + 0x40F4960 reads *(QWORD*)(*(QWORD*)(L+0x48) + 0x78)

    6. Confirm RTTI for the slot 17 bound function:
         read .rdata at 0x8336210, expect ?$BoundFuncDesc@VInstance@RBX@@...shared_ptr@VActor

Runtime, after injection, still no client required to write it:

    A. read the chain, log *(BYTE*)(G + 0x55D) once per frame for 60 frames
       expect 0 while idle, 1 only inside a parallel dispatch window
    B. log *(QWORD*)(S + 0x78). If it is 0 on a thread that is supposed to be an Actor
       thread, the Actor half of the guard is the thing to fix, not the gate
    C. after applying 8.1, confirm *(uint8_t*)(base + 0x4109BE0) == 0xC3
    D. the failure signature to compare against: SEH 0xE06D7363 with throw info for
       .?AVruntime_error@std@@, message text starting "Property " or "LocalSafe property ".
       A Lua error would instead be .?AVlua_exception@@ with status 2.

## 10. Reproducer for the reference scan

    // p and v over the whole file, RVA == file offset
    for (size_t p = 0; p + 4 <= size; ++p) {
        int32_t v = *(int32_t*)(data + p);
        int64_t target = (int64_t)p + 4 + v;          // rip relative: next instruction
        if (is_message_start(target)) report(p, target);
    }

    // is_message_start(t): t in {0x742FBF0, 0x742FFD0, 0x7430040, 0x74300A8,
    //                            0x74300E0, 0x7430150, 0x74301B8, 0x74301E8, 0x7430218}

Using the exact starts is the whole trick. Any anchor inside a string, and any scan that
only looks for 8 byte absolute pointers, finds nothing.

## 11. Confidence summary

| Claim | Confidence |
| --- | --- |
| 0x4109BE0 is the write guard and raises all three write messages | proven |
| Gate is `*(BYTE*)(*(QWORD*)(*(QWORD*)(*(QWORD*)(L+0x48)+0x18)+8)+0x100) + 0x55D` | proven |
| Gate is the only parallel/serial decision for property writes | proven for this handler; 40 sibling sites agree |
| `+0x18` and `[A+8]` are dereferenced without a null check | proven |
| `S+0x78` and `S+0x80` are the thread's `shared_ptr<Actor>` | high (two independent sites) |
| `Instance::GetActor()` is vtable slot 17 at `+0x88` | high (RTTI name plus call shape) |
| descriptor `+0x40` is a parallel safety class, 15 unrestricted, 7 LocalSafe | high (values proven, enum name invented) |
| descriptor `+0xAC` bit 4 selects whether the guard runs | proven |
| `G+0x700` is the write-lock owner thread id | medium |
| Exact C++ class names for the `+0x18` context and its `+0x100` block | open, no RTTI on the hot path and no vtable read |
| Where `S+0x18` is assigned | open |
| Where `S+0x78` (thread Actor) is assigned | open |

The open items do not block the patch: the guard can be neutralised by one byte at
0x4109BE0, and the chain can be read and logged with the offsets above to confirm the
model before committing to the data-only route.
