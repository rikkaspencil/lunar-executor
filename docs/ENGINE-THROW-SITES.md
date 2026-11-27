# Engine throw sites reachable from luaD_call

Client: version-2c6fd5e09aaf4cfa, dump host-52320.pe (flat image, file offset == RVA).
IDA imagebase 0x7FF658180000, so live address = base + RVA. Everything below is an image RVA
read offline from the dump. No live client was touched for this pass.

Related: docs/ENGINE-OPCODE-MAP.md, docs/REAL-EXECUTION-PATH.md, docs/OFFSETS.md.

## 1. Verdict

The engine does not use setjmp/longjmp for Lua errors in this build. Every Lua error, at every
severity, becomes a C++ throw of `lua_exception` from exactly one place:

    luaD_throw            RVA 0x2551BB0
    _CxxThrowException    RVA 0x2551BD0 (inside luaD_throw), CRT at 0x5E066F0

`luaD_call` (0x254D090) installs no error frame. Its only protection is whatever the caller
already has. The engine's own protection is `luaD_rawrunprotected` (0x2551B80, a try/catch
trampoline) reached through `luaD_pcall` (0x254DA60).

Consequence: an escape with exception code 0xE06D7363 and ThrowInfo 0x80CDCB0 means
"a Lua error was raised on an unprotected call path". It is not itself evidence that the
closure, the proto or the thread failed a validation check. The specific cause is carried in
the exception object: `status` at +0x20 and `L` at +0x18. `what()` then gives the text.

The status values that can come out of this path:

| status | meaning | produced by |
| --- | --- | --- |
| 2 | LUA_ERRRUN | luaG_runerror, the "stack overflow" / "C stack overflow" family, type errors |
| 4 | LUA_ERRMEM | stack or Ci array reallocation failure, size cap exceeded |
| 5 | LUA_ERRERR | nCcalls >= 225, or error while handling an error |
| other | not produced here | lua_exception::what() reports "unexpected exception status" |

## 2. The thrown object

### 2.1 Producer

    02551BB0  sub     rsp, 58h
    02551BB4  mov     r8d, edx                  ; status
    02551BB7  mov     rdx, rcx                  ; lua_State*
    02551BBA  lea     rcx, [rsp+20h]            ; 56 byte exception object
    02551BBF  call    sub_7FF65A6D1A10          ; lua_exception ctor
    02551BC4  lea     rdx, stru_7FF66024DCB0    ; ThrowInfo, RVA 0x80CDCB0
    02551BCB  lea     rcx, [rsp+20h]
    02551BD0  call    _CxxThrowException

There is no branch, no flag, no state test. If luaD_throw is reached, it throws.

### 2.2 Object layout (ctor 0x2551A10, size 0x38)

| offset | value |
| --- | --- |
| 0x00 | vftable 0x5F1CC9F0 (RVA 0x704C9F0, slot 1 = what()) |
| 0x08 | std::string (SSO, zeroed by the ctor) |
| 0x18 | lua_State* L |
| 0x20 | int status |

### 2.3 what() at 0x2551A30

| status | what() returns |
| --- | --- |
| 2 | the Lua error string at L->top-1 (TString data at +0x18), else "lua_exception: runtime error" (RVA 0x72C93C0) |
| 3 | "lua_exception: syntax error" (0x72C93A0) |
| 4 | "lua_exception: not enough memory" (0x72C9378) |
| 5 | "lua_exception: error in error handling" (0x72C9350) |
| default | "lua_exception: unexpected exception status" (0x72C9228) |

For status 2 the pointer is the engine's own message, so it carries the chunk name and line for
a script error, for example [string "=Lunar"]:1: attempt to index nil.

### 2.4 ThrowInfo

RVA 0x80CDCB0, parsed from the dump:

    0x80CDCB0  attributes 0, pmfnUnwind 0x006CA750, pForwardCompat 0,
               pCatchableTypeArray 0x080CDC98
    0x80CDC98  count 2, entries 0x080CDC70, 0x080CBB98
    0x80CDC70  properties 0, pType 0x081BFAF8  ->  ".?AVlua_exception@@"
    0x80CBB98  properties 0, pType 0x081BBB98  ->  ".?AVexception@std@@"

So the throw is catchable as `lua_exception&` (preferred, it carries the status) or as
`std::exception&`.

Dump detail worth knowing: the PE section table understates .rdata (it ends at RVA 0x80D8000 in
the header) while the RTTI lives at 0x081BFAF8 and beyond, inside the file. That is why IDA
returns 0xFF bytes and zero xrefs for those descriptors; read them from the file at the same
offset, RVA == file offset. Also note ExceptionInformation[2] is the ThrowInfo, not a
type_info; the lua_exception descriptor is one pointer deeper, through the catchable array.

## 3. luaD_call anatomy

    int luaD_call(lua_State* L, int nargs);        RVA 0x254D090, size 0x9C3

The function and its arguments are already on the Lua stack. The callee slot is derived, not
passed:

    0254D09E  mov     rbx, rcx                   ; L
    0254D0A1  movsxd  rdi, edx                   ; nargs
    0254D0FC  mov     rsi, [rbx+80h]             ; L->top
    0254D103  shl     rax, 4                     ; (nargs+1)*16
    0254D107  sub     rsi, rax                   ; func = L->top - 16*(nargs+1)

So with only the closure on the stack the value is nargs = 0. If a pointer is passed instead of
an argument count, the low 32 bits of a heap address are usually negative, which enters the
overflow guard in 3.1.

### 3.1 Entry guard: absurd nargs, "stack overflow", status 2

    0254D0B4  lea     eax, [rdi+1]
    0254D0B7  test    eax, eax
    0254D0B9  jns     short 0x254D0E3           ; (nargs+1) >= 0, normal path
    0254D0BB  mov     edx, edi
    0254D0BD  not     edx                       ; ~nargs
    0254D0C2  shl     rax, 4
    0254D0C6  add     rax, [rbx+80h]            ; L->top + 16*(~nargs)
    0254D0CD  cmp     rax, [rcx+18h]            ; ci->top
    0254D0D1  jbe     short 0x254D0E3
    0254D0D6  call    sub_7FF65A6CB930          ; luaD_checkstack(L, ~nargs)
    0254D0DB  test    eax, eax
    0254D0DD  jz      0x254D99C                 ; fail

    0254D99C  lea     rdx, aStackOverflow        ; "stack overflow", RVA 0x72C9108
    0254D9A6  call    sub_7FF65A7051A0          ; luaG_runerror(va)
    0254D9AE  call    sub_7FF65A6CFC60          ; luaD_throw(L, 2)

`luaD_checkstack` (0x254B930) returns 0 when the request is over 8000 slots, or when
(current used + n) is over 8000, or when its internal reallocation fails. Condition summary:
`(int)(nargs+1) < 0` AND `L->top + 16*(~nargs) > L->ci->top` AND checkstack fails.

### 3.2 Entry guard: nCcalls, two exits

    0254D112  movzx   eax, word ptr [rbx+30h]    ; L->nCcalls (u16)
    0254D116  inc     ax
    0254D12E  mov     [rbx+30h], ax
    0254D132  cmp     ax, cx                     ; cx = 200
    0254D135  jb      0x254D14B
    0254D137  jz      0x254D9B4                 ; == 200
    0254D13D  mov     ecx, 0E1h
    0254D142  cmp     ax, cx
    0254D145  jnb     0x254D9DB                 ; >= 225

    0254D9B4  lea     rdx, aCStackOverflow       ; "C stack overflow", RVA 0x72C9210
    0254D9D5  call    sub_7FF65A706610          ; luaG_runerror, noreturn
    0254D9DB  mov     edx, 5
    0254D9E3  call    sub_7FF65A6D1BB0          ; luaD_throw(L, 5)

The increment is unconditional and the matching decrement lives in the epilogue, which a throw
never reaches. Only luaD_pcall restores nCcalls (see 6.2). Repeated failed calls on the same
thread ratchet nCcalls up until every call fails at entry.

### 3.3 Entry guard: callee must be a function

    0254D18C  cmp     dword ptr [rsi+0Ch], 7     ; TValue.tt == LUA_TFUNCTION
    0254D190  jz      0x254D1A7
    0254D19C  mov     rdx, rsi
    0254D19F  mov     rcx, rbx
    0254D1A2  call    sub_7FF65A6F1150          ; luaD_tryfuncTM (__call lookup)

`luaD_tryfuncTM` (0x2571150) has no direct throw of its own; it raises "attempt to call a X
value" through luaG_runerror, which throws status 2. This is the exit that fires when the
nargs arithmetic lands on a non-function TValue.

### 3.4 CallInfo construction (field order matters)

luaD_call writes the frame at 0x254D1B8. The interpreter's CALL handler at 0x259DFxx writes the
same order, quoted here because it is the clearest copy:

    0259DF48  ...  [ci+0x00] = p                ; from cl->l.p, or 0 for C closures
    0259DF15  ...  [ci+0x08] = func             ; the TValue* holding the closure
    0259DF56  ...  [ci+0x10] = func + 16        ; base
    0259DF65  ...  [ci+0x18] = L->top + 16*cl->stacksize
    0259DF69  ...  [ci+0x20] = 0                ; savedpc
    0259DF70  ...  [ci+0x28] = nresults         ; 0 for this entry
    0259DF6D  ...  [ci+0x2C] = flags

### 3.5 CallInfo array growth

    0254D1BD  cmp     rcx, [rbx+18h]             ; L->ci == L->end_ci ?
    0254D1C1  jnz     0x254D423
    0254D1C7  movsxd  rax, [rbx+14h]             ; L->size_ci
    0254D1D1  cmp     eax, 57E4h                 ; 22500
    0254D1D4  jge     0x254D9DB                  ; -> luaD_throw(L, 5)

    0254D3E7  mov     [rbx+14h], r12d            ; size_ci = new size
    0254D3F9  mov     [rbx+18h], rax             ; end_ci = base_ci + (size-1)*0x30
    0254D40C  cmp     r12d, 4E20h                ; 20000
    0254D413  jg      0x254D9E9                  ; -> runerror("stack overflow")

    0254D9E9  lea     rax, unk_7FF65F820538      ; 0x76A0538
    0254DA03  sub     rdx, 3D7430h               ; -> RVA 0x72C9108 "stack overflow"
    0254DA0A  call    sub_7FF65A706610           ; luaG_runerror, noreturn, status 2

Growth rule: new = min(2*size_ci, 20000) when size_ci < 20000, else 22500. So size_ci >= 20000
raises "stack overflow" as a Lua error (status 2), and size_ci >= 22500 throws status 5.

### 3.6 Value stack growth

    requested newsize = f(closure->stacksize), checked against 0x4000000 (64 MiB)
    if newsize_bytes > 0x4000000:
        L->ci   = ci->previous
        L->base = previous->base
        L->top  = previous->top
        luaD_throw(L, 4)                        ; 0x254DA37
    if the allocator returns null:
        luaD_throw(L, 4)                        ; 0x254DA45

    0254DA10  mov     rcx, [rbx+58h]
    0254DA14  mov     edx, 4
    0254DA19  sub     rcx, 30h
    0254DA1D  mov     [rbx+58h], rcx
    0254DA21  mov     rax, [rcx+10h]
    0254DA25  mov     [rbx+78h], rax
    0254DA29  mov     rax, [rcx+18h]
    0254DA30  mov     [rbx+80h], rax
    0254DA37  call    sub_7FF65A6D1BB0

Allocation failure and the size cap share 0x254DA45; the 64 MiB cap uses 0x254DA37 after
unwinding the CallInfo.

### 3.7 Lua closure branch

    cl->isC != 0  -> call cl->c.f, then luaD_poscall
    cl->isC == 0  -> read proto, nil-fill to proto->numparams, set L->top, dispatch

    0254D...  v55 = *(u64*)(closure+0x18)                ; cl->l.p
              for (t = L->top; t < L->base + 16*proto[4]; t += 16) t->tt = 0
              if (proto[5] == 0) L->top = ci->top
              ci->savedpc = *(u64*)(proto + 0x78)        ; code
              L->ci->flags |= 1
              if (L->[6] != 0) sub_258E8D0(L, ...) else sub_259B710(L, ...)

The two interpreter entries are 0x258E8D0 (older copy) and 0x259B710 (the one Luau_Execute
0x258E0C0 jumps to). Both carry their own inlined copies of the stack and Ci growth throw
blocks; see section 5.

## 4. Throw sites inside luaD_call

| RVA | status | trigger | state read |
| --- | --- | --- | --- |
| 0x254D9AE, after runerror at 0x254D99C | 2 | (int)(nargs+1) < 0, top+16*~nargs > ci->top, checkstack fails | L+0x80 top, L+0x58 ci, ci+0x18 top, L+0x60 stack_last, 8000 slot cap |
| 0x254D9D5 runerror, thrown at 0x2586662 | 2 | nCcalls == 200 | L+0x30 u16 |
| 0x254D9DB | 5 | nCcalls >= 225 | L+0x30 u16 |
| 0x254DA0A runerror | 2 | size_ci >= 20000 after growth | L+0x14 dword |
| 0x254DA37 | 4 | new TValue stack bytes > 0x4000000 | closure+3 stacksize, L+0x60/L+0x70 |
| 0x254DA45 | 4 | allocator null, or Ci realloc size overflow | g+0x28 allocator, g+0x30 ud |

Indirect, reached from luaD_call by call:

| callee | RVA | throws |
| --- | --- | --- |
| luaD_tryfuncTM | 0x2571150 | type error -> runerror -> status 2 |
| luaG_runerror(fmt) | 0x2586610 | always luaD_throw(L, 2) at 0x2586662 |
| luaG_runerror(va) | 0x25851A0 | status 2 |
| luaM_toobig | 0x25A8790 | "memory allocation error" -> status 2 |
| luaD_poscall | 0x2554EB0 | no direct throw |

## 5. Throw sites in the interpreters (depth 2)

Interpreter A, 0x259B710 (the live dispatch path):

| RVA | status | context |
| --- | --- | --- |
| 0x25A7DBA | 4 | CALL frame stack realloc path failed |
| 0x25A7DF0 | 4 | second realloc path in the same block |
| 0x25A7E93 | 4 | realloc failed after runerror at 0x25A7E63 |
| 0x25A7EE9 | 4 | realloc failed after runerror at 0x25A7EB9 |
| 0x25A8111 | 4 | Ci growth failed, obfuscated "stack overflow" message |
| 0x25A81EF | 4 | same block, second site |
| 0x25A82AE | 5 | after runerror at 0x25A82A0, error while handling error |
| 0x25A82EB | 4 | realloc failed after luaM_toobig at 0x25A82BB |

Interpreter B, 0x258E8D0 (reached when L->[6] != 0): 0x259AD8F, 0x259ADC5, 0x259AE68,
0x259AEBE, 0x259B09C, 0x259B17A, 0x259B239 (status 5), 0x259B276.

Sample (0x25A7E68), the pattern for the status 4 sites:

    025A7E63  call    sub_7FF65A706610          ; runerror
    025A7E68  mov     rcx, [r12+58h]            ; L->ci
    025A7E6D  mov     edx, 4
    025A7E72  sub     rcx, 30h                  ; pop frame
    025A7E76  mov     [r12+58h], rcx
    025A7E7B  mov     rax, [rcx+10h]            ; L->base = ci->base
    025A7E84  mov     rax, [rcx+18h]            ; L->top  = ci->top
    025A7E93  call    sub_7FF65A6D1BB0

## 6. The catch side

### 6.1 luaD_rawrunprotected, 0x2551B80

    02551B80  mov     [rsp+arg_0], rcx
    02551B85  sub     rsp, 38h
    02551B89  mov     rax, rdx                  ; f
    02551B8C  mov     rdx, r8                   ; ud
    02551B8F  call    cs:__guard_dispatch_icall_fptr   ; f(L, ud)
    02551B95  xor     eax, eax                  ; status 0
    02551B97  jmp     0x2551B9D
    02551B99  mov     eax, [rsp+38h+arg_8]      ; catch funclet: status
    02551B9D  add     rsp, 38h
    02551BA1  retn

The catch funclet at 0x2551B99 is not visible in the linear decompile; the handler is table
driven through the image's xdata. Behaviourally it converts a thrown lua_exception back into an
int status, which is what luaD_pcall consumes.

### 6.2 luaD_pcall, 0x254DA60

Calls rawrunprotected with a small thunk, and on status != 0: restores the CallInfo, restores
nCcalls from the saved value, materialises the error object with luaD_seterrorobj, and reruns
the error function through rawrunprotected. If that second run also fails, status becomes 4 only
when both failures were 4, otherwise 5. Return value: 0 or a status.

This is the only construct on this path that turns a thrown Lua error back into a status.
lua_call, lua_pcall and everything else in the engine that is allowed to fail goes through it.

### 6.3 Why the exception escapes

If the module calls 0x254D090 directly, or calls Luau_Execute 0x258E0C0 directly, there is no
catch funclet between the throw and the module's C++ frames. A Lua level error of any kind, even
"attempt to index nil", unwinds out of the engine into the loader and terminates the thread or
the process depending on what the loader does with it. A __try/__except handler does see it as
0xE06D7363; a C++ catch clause only catches it if it names lua_exception or std::exception.

## 7. Suspects, checked

1. Closure isC / proto validation. luaD_call checks one thing: the TValue tag at [func+0x0C]
   must be 7. There is no proto validation. isC is read at closure+6; 0 means Lua path. A Lua
   closure with a null or foreign cl->l.p crashes in the dispatcher (access violation), it does
   not throw. So a lua_exception is never the symptom of "proto is not a real Proto".
2. Stack and Ci limits. Real and reachable, sections 3.1 to 3.6. The three independent limits
   are the 8000 slot checkstack cap, size_ci 20000/22500, and nCcalls 200/225.
3. Identity and capabilities (RobloxExtraSpace). Not read by luaD_call. They are read by the C
   functions the chunk calls (instance methods, script APIs) and by some opcode handlers. Those
   raise plain Lua errors, which are status 2. So a capability failure shows up as
   lua_exception status 2 with a Roblox message in what(), from a callee, never from the frame
   setup.
4. Sandbox / script instance requirement. Same shape as 3: it is a Lua error raised by the
   function that needs the Script or the ScriptContext, not a check inside luaD_call.
5. "cannot resume dead coroutine". Not on this path. That message belongs to the resume
   machinery (string block at 0x72C92xx), not to luaD_call or the dispatcher.
6. Stack overflow. Three distinct flavours exist and they are easy to confuse: entry checkstack
   (status 2, 0x254D99C), Ci array cap (status 2, 0x254DA0A), and C call depth (status 2 at 200,
   status 5 at 225). All report "stack overflow" or "C stack overflow" through what(), so the
   text alone does not separate them; the Ci cap only happens when L->ci == L->end_ci and before
   any dispatch.

## 8. Header drift that must be settled before writing any of these structures

The module headers under module/Dependencies/Luau2/VM/src describe a different layout than the
engine code reads. These are not cosmetic. Evidence is in the disassembly quoted above.

| structure | repo header | engine code | evidence |
| --- | --- | --- | --- |
| CallInfo field order | base 0, func 8, top 0x10, p 0x18 | p 0, func 8, base 0x10, top 0x18 | 0x259DF48..0x259DF70 sets [ci]=p, [ci+8]=func, [ci+0x10]=func+16, [ci+0x18]=frame top, [ci+0x20]=savedpc, [ci+0x28]=nresults, [ci+0x2C]=flags |
| lua_State +0x18 | TString* namecall | CallInfo* end_ci (last slot) | 0x254D1BD and 0x259DC8A compare L->ci against [L+0x18] then grow; 0x254D3F9 and 0x259DED9 write base_ci + (size-1)*0x30 there |
| Closure +0x03 | preload | stacksize (max frame) | 0x25A6450 movzx edx, [r11+3] in PREPVARARGS; luaD_call multiplies it by 16 for ci->top |
| Proto +0x04 / +0x05 | is_vararg / numparams | numparams / is_vararg | luaD_call nil-fills to base + 16*proto[4] and tests proto[5] for vararg |

If any module code reads a CallInfo or writes a Proto field on engine owned memory, it must use
the engine order, not the header order. The two layouts have the same size, so the static
asserts do not catch the swap.

Also: a global byte at RVA 0x81674E0 is nonzero (0xFF) in this dump. When it is nonzero and
proto+0xD0 is nonzero, luaD_call walks a proto chain at +0xD0 and copies byte 3 of the last
element into the closure's stacksize. For a loader built proto +0xD0 should be 0; if our own
code ever stores something else there, the frame size is silently rewritten.

## 9. Prioritised list, most likely first

P1. Unprotected call. This is a mechanism, not a precondition: no luaD_pcall, no catch. Any Lua
    error at all escapes. Confidence: certain, it is the only way an 0xE06D7363 with ThrowInfo
    0x80CDCB0 can reach the module.
    Action: run the closure through luaD_pcall (0x254DA60) instead of luaD_call, or wrap the
    direct call in try/catch(lua_exception) and read status plus what(). Read those before
    changing any state.

P2. Second argument is not a count. If the call was written against stock Luau's
    luaD_call(L, StkId func, int nResults), rdx carries a heap pointer, (int)(nargs+1) is
    negative for the usual 0x1Axxxxxxxx allocation, the guard at 0x254D0B4 is taken, ~nargs
    exceeds the 8000 slot cap, and the engine raises "stack overflow" (status 2) from 0x254D99C
    before touching the closure at all. This matches "throws immediately, no output".
    Required: rdx = argument count (0 with only the closure on the stack), and
    L->top - 16*(nargs+1) must land exactly on the closure TValue.

P3. nCcalls poisoned by earlier attempts. L+0x30 is a u16 that luaD_call increments and only
    luaD_pcall restores. Every escaped attempt leaks one. At 200 the next call raises "C stack
    overflow" (status 2), at 225 it throws status 5 from 0x254D9DB. After about 200 failures the
    thread is permanently unusable, which looks like "the loader closure now always throws".
    Required: L+0x30 equal to the value on a healthy engine script thread (small, 0..10), and
    reset after any caught lua_exception, or always go through luaD_pcall.

P4. Thread frame fields do not describe a growable frame. The fields to check are L+0x18
    (end_ci == base_ci + (size_ci-1)*0x30), L+0x58 (ci inside the array) and L+0x60
    (stack_last above L->top). A stale end_ci of 0 makes every call take the Ci growth branch;
    with size_ci >= 20000 that is a "stack overflow" throw; with size_ci >= 22500 it is
    status 5. A ci->top below L->top triggers the entry guard. A stack_last below L->top makes
    checkstack fail and turns any call into "stack overflow".
    Required: the whole block in section 10.

P5. Closure slot contents. If nargs is right but the loader left something other than the
    closure on top, the tag check at 0x254D18C sends it to luaD_tryfuncTM and the error is
    "attempt to call a nil value" or similar, status 2. Cheap to rule out: read the TValue at
    func, expect tt == 7 and a non null value, then read closure+6, expect 0.

P6. Identity, capability, sandbox. Not on the frame path. If what() names a capability or a
    Script, the throw came from a callee during dispatch, and the fix is in the
    RobloxExtraSpace fields (identity +0x48, capabilities +0x80, scriptContext +0x58, script
    weak_ptr +0x68), not in luaD_call.

## 10. Required state for a clean luaD_call

lua_State (offsets confirmed against the engine code in this document):

| offset | field | required |
| --- | --- | --- |
| 0x14 | size_ci | < 20000 and consistent with base_ci/end_ci |
| 0x18 | end_ci | base_ci + (size_ci-1)*0x30 |
| 0x20 | base_ci | start of the CallInfo array, non null |
| 0x30 | nCcalls (u16) | small, < 200, ideally the thread's entry value |
| 0x32 | second u16 | left alone; luaD_call touches it for C frames with upvalues |
| 0x38 | RobloxExtraSpace* | not read here, needed later by callees |
| 0x58 | ci | inside [base_ci, end_ci], with ci->top >= L->top |
| 0x60 | stack_last | above L->top, at least 8000 slots above L->top for a big nargs |
| 0x68 | global | engine global_State, allocator at g+0x28, ud at g+0x30 |
| 0x70 / 0x78 / 0x80 | stack / base / top | base == ci->base, top above the last argument |

Closure and Proto at the func slot:

| object | offset | required |
| --- | --- | --- |
| TValue | 0x0C | 7 (LUA_TFUNCTION) |
| TValue | 0x00 | non null Closure* |
| Closure | 0x06 | 0 (Lua closure) |
| Closure | 0x03 | stacksize, sane (1..255) and equal to proto maxstacksize |
| Closure | 0x18 | cl->l.p, the Proto the engine loader built |
| Proto | 0x04 | numparams |
| Proto | 0x05 | is_vararg (0 for a fixed arity chunk) |
| Proto | 0x70 | k (TValue* constants) |
| Proto | 0x78 | code |
| Proto | 0xD0 | 0 unless the proto really is a native or optimised proto |

With those set, the only remaining failure modes are the chunk's own dispatch errors, and those
are handled by P1 (catch and report) rather than by more state.

## 11. Identifying the exact site at runtime

From the exception record, no debugger needed:

    EXCEPTION_RECORD* er;                       // code 0xE06D7363
    if (er->ExceptionCode == 0xE06D7363 && er->NumberParameters == 3) {
        if (er->ExceptionInformation[2] == (ULONG_PTR)(base + 0x80CDCB0)) {
            void* obj        = (void*)er->ExceptionInformation[1];
            int   status     = *(int*)((char*)obj + 0x20);
            void* L          = *(void**)((char*)obj + 0x18);
            const char* text = ((std::exception*)obj)->what();   // vtable slot 1
        }
    }

Mapping status to site:

| status | what() | site family |
| --- | --- | --- |
| 2, text says "stack overflow" | Lua message | 0x254D99C entry guard, or 0x254DA0A Ci cap |
| 2, text says "C stack overflow" | Lua message | 0x254D9B4, nCcalls == 200 |
| 2, text says "attempt to call" | Lua message | luaD_tryfuncTM 0x2571150 |
| 2, any other text | Lua message | a callee during dispatch, read the text |
| 4 | "lua_exception: not enough memory" | 0x254DA37 or 0x254DA45 |
| 5 | "lua_exception: error in error handling" | 0x254D9DB, nCcalls >= 225 |

Two extra discriminators that cost nothing:

- Read L+0x30 before and after the call. If it moved by +1 across a caught throw, P3 is live.
- Read L+0x18 and compare with L->base_ci + (size_ci-1)*0x30. If it differs, P4 is live.

## 12. Reproduce the static pass

    import idaapi, idc, ida_bytes, idautils
    base = idaapi.get_imagebase()
    # the primitive
    print([hex(x.frm-base) for x in idautils.XrefsTo(base+0x2551BB0)])
    # every throw inside luaD_call
    for x in idautils.XrefsTo(base+0x2551BB0, 0):
        if base+0x254D090 <= x.frm < base+0x254DA53:
            print(hex(x.frm-base))
    # ThrowInfo and catchable array
    print(ida_bytes.get_bytes(base+0x80CDCB0, 16).hex())   # 0000000050a76c000000000098dc0c08
    print(ida_bytes.get_bytes(base+0x80CDC98, 12).hex())   # 0200000070dc0c0898bb0c08

RTTI descriptors are outside the section IDA mapped; read them from the file at the same offset
(RVA == file offset): 0x81BFAF8 = ".?AVlua_exception@@", 0x81BBB98 = ".?AVexception@std@@".
