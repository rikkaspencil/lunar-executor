# Interpreter entry 0x259B710: contract, pre-fetch reads, and the minimal frame

Target: `host-52320.pe`, flat image, RVA == file offset, image base `0x7FF658180000`.
Every address below is an RVA; add the module base at runtime (EA = base + RVA).
Verified in the open IDA database (`host-52320-flat.pe`, image base matches) by linear
disassembly of the function at 0x259B710 and by cross-checking the vendored VM source in
`module/Dependencies/Luau2/VM/src` for semantics only. That tree's CallInfo starts with base,
while the shipped binary starts with p, so every offset here comes from the binary.

## 0. Verdict

| Question | Answer |
| --- | --- |
| Is 0x259B710 a function entry? | Yes. It is the body of `luau_execute`. It reads `L->ci` as its first memory access and never builds the current frame. Frame building happens only later, for callees, inside the OP_CALL in-line precall at 0x259DF05. |
| What does it expect at entry? | `rcx = lua_State*`. Nothing else. `rax`, `rdx`, `r8`-`r11` are dead on entry; it loads them itself. |
| Where does the first pc come from? | `ci->savedpc`, CallInfo+0x20, and from nowhere else. |
| Why slot 94? | The byte fetched at `ci->savedpc` is not a valid opcode. With `savedpc = proto + 0x20` the byte is the *low byte of the codeentry pointer*, and 162 of the 256 byte values dispatch to slot 94, the default bucket that ends in `RtlFailFast(0x25)`. |
| Is direct entry viable? | Yes, with a correct frame and `LUA_CALLINFO_RETURN` set. It installs no error frame, so a Lua error inside the chunk still leaves as a C++ `lua_exception`. |

## 1. What 0x259B710 is

### 1.1 The two front doors

```asm
0258E0C0  cmp     byte ptr [rcx+6], 0        ; L->status
0258E0C4  jnz     sub_7FF65A70E8D0           ; non-zero: resume interpreter 0x258E8D0
0258E0CA  jmp     sub_7FF65A71B710           ; LUA_OK: tail-jump into the interpreter body
```

0x258E0C0 is the exported `luau_execute` wrapper. On a clean thread (status byte at L+0x06
equal to 0) it is a three-instruction preamble that jumps to 0x259B710. It adds exactly one thing:
the status test. Everything said below about 0x259B710 therefore applies to 0x258E0C0 as well,
provided `L->status == 0`.

0x259B710 is the interpreter body. It does not allocate a CallInfo, it does not touch
`L->top`, `L->stack`, `L->end_ci` or `L->nCcalls` before the first instruction executes. It is
a pure consumer of a frame that some caller (luaD_precall, 0x254D7xx; or the OP_CALL in-line
precall, 0x259DF05) already built.

### 1.2 Registers at entry

```asm
0259B710  mov     [rsp-8+arg_0], rcx        ; home slot, rcx is the only input
0259B715  push    rbp
0259B716  push    rsi
0259B717  push    r12
0259B719  lea     rbp, [rsp-2F0h]
0259B721  sub     rsp, 3F0h
0259B728  mov     rdx, [rcx+58h]            ; ci = L->ci
0259B72C  lea     rsi, [rcx+58h]            ; rsi = &L->ci for the rest of the loop
0259B730  mov     r12, rcx                  ; r12 = L
```

After the prologue the loop keeps this mapping, and any hand-made frame must satisfy it:

| Reg | Holds | Loaded at |
| --- | --- | --- |
| r12 | L | 0x259B730 |
| rsi | &L->ci (L+0x58) | 0x259B72C |
| r13 | base = L->base | 0x259B803 |
| r14 | k = p->k | 0x259B825 |
| r15 | pc = ci->savedpc | 0x259B811 |
| r11 | cl = *(void**)ci->func | 0x259B81A |

`rax` is written before it is ever read (0x259B73D). The function is `void`; the leftover
`eax` on some paths is not a status. A `int(__fastcall*)(lua_State*)` typedef is harmless but
the return value is meaningless.

### 1.3 Prologue and first fetch, annotated

```asm
0259B737  test    byte ptr [rdx+2Ch], 4     ; ci->flags & LUA_CALLINFO_NATIVE
0259B73B  jz      short loc_7FF65A71B759
0259B73D  mov     rax, [rcx+68h]            ; g = L->global
0259B741  mov     rdx, [rdx]                ; ci->p
0259B744  mov     rax, [rax+6E8h]           ; g->ecb.enter
0259B74B  call    cs:__guard_dispatch_icall_fptr
0259B751  test    eax, eax
0259B753  jz      loc_7FF65A727D33          ; enter() == 0: return without executing

0259B800  mov     rcx, [rsi]                ; reentry label: ci = L->ci again
0259B803  mov     r13, [r12+78h]            ; base = L->base
0259B80D  mov     rax, [rcx+8]              ; ci->func
0259B811  mov     r15, [rcx+20h]            ; pc = ci->savedpc        <-- the only pc source
0259B81A  mov     r11, [rax]                ; cl = *(void**)ci->func
0259B81D  mov     rax, [rcx]                ; ci->p
0259B825  mov     r14, [rax+70h]            ; k = p->k
0259B82E  jmp     short loc_7FF65A71B850

0259B850  lea     r9, __ImageBase
0259B860  movzx   eax, byte ptr [r15]       ; FIRST INSTRUCTION FETCH
0259B870  add     rax, 0FFFFFFFFFFFFFFF6h   ; opcode - 10
0259B874  cmp     rax, 0F4h
0259B87A  ja      def_7FF65A71B894          ; out of range byte -> default
0259B880  movzx   eax, ds:(byte_7FF65A7285C0 - 7FF658180000h)[r9+rax]
0259B889  mov     ecx, ds:(jpt_7FF65A71B894 - 7FF658180000h)[r9+rax*4]
0259B891  add     rcx, r9
0259B894  jmp     rcx
```

0x259B800 is the reentry label used after a native callback (0x25A7CBF -> 0x259B800), which is
why the `ci` load is repeated there. 0x259B850 is the loop head, 0x259B860 the fetch.

## 2. Every memory read before the first fetch

In execution order. "Offset" is from the structure named in the same row. Nothing else is read
between entry and 0x259B860.

| # | Instruction | Address read | Field | Constraint | If wrong |
| --- | --- | --- | --- | --- | --- |
| 1 | 0x259B728 | `[L+0x58]` | `L->ci` | Non-null, readable, inside `[L->base_ci, L->end_ci]`. The 0x30 bytes below it are the parent frame the chunk returns into, and they must be readable. | AV at 0x259B737, or AV on return |
| 2 | 0x259B737 | `[ci+0x2C]` (byte) & 4 | `LUA_CALLINFO_NATIVE` | Must be 0. Setting it makes the VM call `g->ecb.enter(L, ci->p)`. | Null callback AV, or a silent no-exec if the callback returns 0 |
| 3 | 0x259B73D | `[L+0x68]` | `L->global` | Only touched when bit 2 of flags is set. A live thread already has it. | Read of wild pointer |
| 4 | 0x259B744 | `[g+0x6E8]` | `g->ecb.enter` | Same condition, must be a valid function pointer. | Call through wild pointer |
| 5 | 0x259B803 | `[L+0x78]` | `L->base` | Must equal `ci->base` (func+0x10) and point into the engine value stack. This is the `base` the whole loop indexes. | Registers resolve against another frame; wrong loads/stores, eventual AV |
| 6 | 0x259B80D | `[ci+0x08]` | `ci->func` | Slot address of the closure TValue on the engine stack. | AV or garbage closure |
| 7 | 0x259B811 | `[ci+0x20]` | `ci->savedpc` | Must be `p->code` = `*(u64*)(p+0x78)`, which equals `*(u64*)(p+0x20)` (codeentry) for loader-built protos. Non-null, points at the first instruction word, `sizecode` words valid. | Byte at that address is not a dispatched opcode -> slot 94 -> `RtlFailFast(0x25)` |
| 8 | 0x259B81A | `[func]` | closure value | `*(void**)func` = LClosure*. The entry does not test the tag; `luaD_call` does (`[func+0xC] == 7` at 0x254D18C). | Garbage `cl` in every opcode that reads it |
| 9 | 0x259B81D | `[ci+0x00]` | `ci->p` | Valid Proto built by the engine loader. | AV on the next read |
| 10 | 0x259B825 | `[p+0x70]` | `p->k` | Constants array, or null if the chunk never indexes constants. | AV only on an opcode that uses k |
| 11 | 0x259B860 | `[pc]` | opcode byte | Must map to a dispatch slot other than 94. | `int 29h` at 0x25A7D70 |

### 2.1 What is NOT read before the first fetch

This matters because the current frame wastes effort on some of these and ignores others:

| Field | Offset | When it first matters |
| --- | --- | --- |
| `L->status` | L+0x06 | Only by the 0x258E0C0 wrapper. 0x259B710 never reads it. |
| `L->size_ci` | L+0x14 | Only when a callee frame must grow the CallInfo array (0x259DEDE). |
| `L->end_ci` | L+0x18 | Same place. Not read at entry. |
| `L->base_ci` | L+0x20 | Same place, and by error handling. |
| `L->nCcalls` | L+0x30 | Not by the interpreter at all. `luaD_call` (0x254D090) reads and bumps it. |
| `L->stack_last` | L+0x60 | Only at a call/stack check (e.g. 0x259DF85). |
| `L->stack` | L+0x70 | Only when the value stack is reallocated or a frame is built. |
| `L->top` | L+0x80 | Only at PREPVARARGS, CALL and RETURN. |
| `ci->base` | ci+0x10 | Only on return (0x259ED23) and on stack realloc. The loop uses `L->base` instead. |
| `ci->top` | ci+0x18 | Only at calls and stack checks. |
| `ci->nresults` | ci+0x28 | Only on return (0x259ED31). |

So the entry cannot fail because of `nCcalls`, `end_ci`, `stack_last` or `ci->top`. Those are
still required for the chunk to finish cleanly, but they are not why the first fetch dies.

## 3. Why a hand-built frame lands on slot 94

### 3.1 The dispatch mechanism

The opcode is the low byte of the 32-bit instruction word at `pc`. Dispatch is two-level and
both tables are read-only image data:

| Table | RVA | Meaning |
| --- | --- | --- |
| opcode -> slot | 0x25A85C0 | 245 bytes, index `opcode - 0x0A`, value = slot 0..94 |
| slot -> target | 0x25A8444 | 4-byte RVAs relative to the image base, slot 0..94 |

Slot 94 is the single default bucket: `jpt[94] = 0x25A7D6B`, which is

```asm
025A7D6B  mov     ecx, 25h
025A7D70  int     29h                       ; RtlFailFast(0x25)
```

Opcode bytes 0x00..0x09 and 0xFF never reach the byte table; the `cmp rax, 0F4h / ja` at
0x259B874 sends them straight to the same `mov ecx,25h; int 29h`.

Counted from the image: the 245-entry table gives slots 0..93 to real opcodes and sends its
other 151 entries to slot 94. Adding the 11 out-of-range opcode values, 162 of the 256
possible bytes end in
`RtlFailFast(0x25)`; only these 94 are dispatched:

```
0A 0C 0D 12 15 19 1B 1E 20 29 33 36 3E 42 45 46 47 4D 4E 4F 52 54 55 56 58 5C 5D 60 64 65
68 69 6B 6D 6E 6F 72 74 77 79 7D 7F 86 87 88 89 8A 8B 8C 8E 90 91 92 93 95 9C A3 A4 A5 A7
A9 AF B5 B6 B7 B9 BA BD C0 C2 C3 C6 CB CD CF D0 D3 D5 DA DD DE E1 E2 E4 E5 E8 EC F2 F3 F4
F6 FA FC FE
```

Note the numbering is remapped by the loader, so these values do not match upstream Luau
opcodes. They are the only bytes this build will execute.

### 3.2 Which hypothesis is right

1. **`ci->savedpc` was given the address `proto+0x20` instead of its value.** For the frame as
   described in the task, this is the cause. The entry does `mov r15, [rcx+0x20]` and then `movzx eax, byte ptr [r15]`. If savedpc is
   `proto+0x20`, the fetched byte is `*(uint8_t*)(proto+0x20)`, i.e. the low byte of the
   codeentry pointer, which is a heap address LSB. Heap LSBs are effectively arbitrary against
   the 94-value valid set, and 63 percent of byte values are the default. Even a lucky valid
   hit would execute a garbage instruction with garbage operands and die a few instructions
   later.
2. **The instruction byte is wrong.** Same statement as 1. The byte is the LSB of `p->code`.
3. **`ci->p` is wrong.** No. `ci->p` only supplies `k` (0x259B825) and, later, proto metadata.
   It cannot change the fetch address. A wrong proto would show up as an AV on `[p+0x70]`, not
   as slot 94.
4. **The loop reads pc from a different field.** No. There is exactly one pc source at entry,
   `[ci+0x20]` (0x259B811). The only other load that looks like one is at 0x259E30E

   ```asm
   0259E30E  mov     r15, [rdx+20h]           ; pc = p->codeentry
   ```

   which is the OP_CALL continuation, with `rdx = cl->l.p` (Proto). It loads the *value* stored
   at proto+0x20 and assigns it to pc; it is not a second definition of where the entry reads
   pc, and it is not reached on entry.

A correctly emitted chunk starts with word 0x0000003E (PREPVARARGS, stored byte 0x3E, slot 12),
and 0x3E is a dispatched byte. Landing on slot 94 therefore proves the fetched byte was not
`code[0]`, that is, pc was not `p->code`. That is the decisive check: compare the byte at
`ci->savedpc` with the byte at `p->code`.

### 3.3 Why codeentry and code are interchangeable, and the address is not

For a proto built by the engine loader, the bytecode remap pass ends with

```asm
02579DE7  mov     rdx, [rdi+78h]            ; p->code
02579DEB  movsxd  rax, dword ptr [rdi+0ACh] ; p->sizecode
02579DF2  lea     rcx, [rdx+rax*4]          ; end of code
02579DFB  mov     r8, rdx
02579DFE  mov     [rdi+20h], r8             ; p->codeentry = p->code
```

so `*(u64*)(p+0x20) == *(u64*)(p+0x78)`. Setting `ci->savedpc` to either value is correct.
Setting it to the address `p+0x20` reads the pointer's own bytes as instructions.

`docs/PROTO-LAYOUT.md` says the VM opens a new frame at `p->codeentry`. That is true of
the value, and the line behind it is 0x259E30E (`mov r15, [rdx+20h]`), which loads the
pointer stored at proto+0x20 into pc. It is not a licence to pass the field address. Prefer
`[p+0x78]`: it is the field `luaD_precall` itself stores (0x254D811/0x254D815), and it stays
correct even if a proto is ever marked native and codeentry moves outside `code..code+sizecode`.

## 4. The minimal correct frame

The engine's own builders are the reference: the in-line precall in OP_CALL at
0x259DF48..0x259DF79, and the standalone precall at 0x254D7F0..0x254D833. A hand frame must
match them field for field, with one addition: the top-level call must set
`LUA_CALLINFO_RETURN`, exactly as precall does at 0x254D833.

### 4.1 Placement of the CallInfo

Use the engine's CallInfo array, immediately above the current top frame:

```c
ci = L->ci + 0x30;                 /* L+0x58 plus one CallInfo */
if (ci > L->end_ci) fail;          /* L+0x18; do not write past the array */
L->ci = ci;
```

This is not cosmetic. RETURN derives the parent frame arithmetically:

```asm
0259ECB5  lea     r11, [rdi-30h]            ; cip = ci - 0x30
0259ED20  mov     [rsi], r11                ; L->ci = cip
0259ED23  mov     r13, [r11+10h]            ; L->base = cip->base
0259ED36  mov     rdx, [r11+18h]            ; L->top  = cip->top  (when nresults != -1)
```

`cip` is dereferenced *before* the `LUA_CALLINFO_RETURN` test at 0x259ED42. A CallInfo allocated
anywhere except one slot above the current frame makes RETURN read 0x30 bytes before that
allocation.

### 4.2 The closure on the engine stack

The frame's `func`/`base` must point into the engine value stack, because the interpreter,
stack reallocation and GC all treat those as absolute StkId values:

```c
func = L->top;                     /* push one TValue slot, then: */
*(void**)func        = closure;    /* LClosure* */
*(int*)(func + 0x0C) = 7;          /* LUA_TFUNCTION (checked by luaD_call, 0x254D18C) */
```

With zero arguments, `argtop == base` and `ci->top = base + 16*maxstacksize`.

### 4.3 Field table

CallInfo is 0x30 bytes: p@0, func@8, base@0x10, top@0x18, savedpc@0x20, nresults@0x28,
flags@0x2C. No previous pointer exists; the parent is `ci - 0x30`.

| Address | Value | Notes |
| --- | --- | --- |
| `ci+0x00` | proto = `*(u64*)(closure+0x18)` | LClosure::p. 0 is invalid here (that is the C-closure path). |
| `ci+0x08` | func | The TValue slot from 4.2. |
| `ci+0x10` | func + 0x10 | base. |
| `ci+0x18` | base + 16 * `*(u8*)(proto+3)` | maxstacksize is proto+3. |
| `ci+0x20` | `*(u64*)(proto+0x78)` | p->code. Equals p->codeentry. Never `proto+0x20`. |
| `ci+0x28` | -1 (LUA_MULTRET) or 0 | -1 keeps all results at `func`; 0 discards them. |
| `ci+0x2C` | 1 (LUA_CALLINFO_RETURN) | Required, or RETURN re-enters the parent frame instead of exiting. |
| `L+0x58` | ci | |
| `L+0x78` | func + 0x10 | L->base. The entry loads base from here, not from ci->base. |
| `L+0x80` | is_vararg ? base + 16*numparams : ci->top | precall contract (0x254D800/0x254D80A). |
| `L+0x60` | >= ci->top | stack_last must cover the frame. |

Parameter handling, copied from precall (0x254D7E0..0x254D80A):

```c
for (StkId t = base; t < base + 16*numparams; t += 16)
    *(int*)(t + 0x0C) = 0;                 /* nil-fill missing fixed params */
L->top = is_vararg ? base + 16*numparams : ci->top;
```

For a vararg chunk those two lines are the whole contract: the first opcode is PREPVARARGS
(stored byte 0x3E, slot 12, handler 0x25A642E), and it reads `L->top`, copies the numparams
fixed arguments from the incoming base to the final base, and then rewires `ci->base`,
`ci->top`, `L->base` and `L->top`. A compiler-emitted main chunk is vararg, so its first word
is 0x0000003E and this path is the normal one. For a fixed-arity chunk the loop starts at
`code[0]` directly, with `L->top == ci->top`.

### 4.4 Code

```cpp
// base = module base. Offsets are the shipped engine's, not the Luau2 tree's.
using LuauExecuteFn = void(__fastcall*)(lua_State*);

static bool RunClosureTopLevel(lua_State* L, unsigned char* base)
{
    auto u8  = [](unsigned long long a) { return *reinterpret_cast<unsigned char*>(a); };
    auto u32 = [](unsigned long long a) { return *reinterpret_cast<unsigned int*>(a); };
    auto u64 = [](unsigned long long a) { return *reinterpret_cast<unsigned long long*>(a); };

    unsigned char* Lp = reinterpret_cast<unsigned char*>(L);

    unsigned long long func  = *reinterpret_cast<unsigned long long*>(Lp + 0x80); // L->top
    unsigned long long cl    = *reinterpret_cast<unsigned long long*>(func);
    if (!cl)
        return false;

    unsigned long long proto  = *reinterpret_cast<unsigned long long*>(cl + 0x18);
    unsigned long long ci0    = *reinterpret_cast<unsigned long long*>(Lp + 0x58);
    unsigned long long endci  = *reinterpret_cast<unsigned long long*>(Lp + 0x18);
    unsigned long long stackl = *reinterpret_cast<unsigned long long*>(Lp + 0x60);
    if (!proto || ci0 + 0x30 > endci)
        return false;

    unsigned long long code      = *reinterpret_cast<unsigned long long*>(proto + 0x78);
    unsigned char      maxstack  = u8(proto + 0x03);
    unsigned char      numparams = u8(proto + 0x04);
    unsigned char      isvararg  = u8(proto + 0x05);
    unsigned long long baseptr   = func + 0x10;
    unsigned long long citop     = baseptr + 16ull * maxstack;
    if (!code || maxstack == 0 || citop > stackl)
        return false;

    u32(func + 0x0C) = 7;                       // LUA_TFUNCTION
    for (unsigned long long t = baseptr; t < baseptr + 16ull * numparams; t += 16)
        u32(t + 0x0C) = 0;                      // nil-fill missing params

    unsigned long long ci = ci0 + 0x30;
    u64(ci + 0x00) = proto;
    u64(ci + 0x08) = func;
    u64(ci + 0x10) = baseptr;
    u64(ci + 0x18) = citop;
    u64(ci + 0x20) = code;                      // NOT proto + 0x20
    u32(ci + 0x28) = 0xFFFFFFFFu;               // LUA_MULTRET
    u32(ci + 0x2C) = 1;                         // LUA_CALLINFO_RETURN

    *reinterpret_cast<unsigned long long*>(Lp + 0x58) = ci;
    *reinterpret_cast<unsigned long long*>(Lp + 0x78) = baseptr;
    *reinterpret_cast<unsigned long long*>(Lp + 0x80) = isvararg
        ? baseptr + 16ull * numparams
        : citop;

    reinterpret_cast<LuauExecuteFn>(base + 0x259B710)(L);
    return true;
}
```

0x258E0C0 can be used instead of 0x259B710; it adds the `L->status == 0` test and then tail
jumps to the same code. Do not expect a return value from either.

### 4.5 What the previous frame-construction attempt got wrong

Against `SetupFrame` in `module/RBX/task_scheduler/task_scheduler.cpp`:

1. `ci->savedpc = CodeEntry` (`*(u64*)(proto+0x20)`) is the right *kind* of value, but use
   `*(u64*)(proto+0x78)` so it cannot silently become 0 or a native entry. If the version that
   actually ran wrote `proto + 0x20` (the address), that alone explains slot 94.
2. `L->base` (L+0x78) is never written. The entry takes base from `L->base` at 0x259B803, not
   from `ci->base`. Leaving it stale points every register operand at the previous frame.
3. `ci->flags = 0`. Must be 1. With 0, the chunk's RETURN does not exit; it loads
   `cip->savedpc, cip->p, cip->func` from the parent frame and re-enters the loop, and the parent
   frame here has savedpc 0, so the next fetch is at address 0.
4. `L->top = base` is right only for the vararg case with `numparams == 0`, which is exactly the
   compiler-emitted main chunk shape (first word 0x3E). For a fixed-arity chunk it must be
   `ci->top`; otherwise the first CALL or RETURN sees a top below the registers it needs.

### 4.6 Errors and protection

The interpreter installs no protected frame. A Lua-level error inside the chunk reaches
`luaD_throw` (0x2551BB0), which throws the engine's `lua_exception` (SEH code 0xE06D7363). Two
consequences:

* A `__try/__except` around the direct call sees 0xE06D7363. Treat that as the chunk's error
  path and read the Lua error object from the exception (see docs/ENGINE-THROW-SITES.md).
* `int 29h` is `RtlFailFast`; no SEH frame and no C++ catch clause turns it into an error.
  A bad opcode always terminates the process. Fix the fetch address first.

If status codes are wanted instead of exceptions, run the call through `luaD_pcall`
(0x254DA60) with the frame construction inside the thunk, so `luaD_pcall` saves and restores
the pre-call `L->ci` (it saves `saveci(L, L->ci)` at entry). Building the frame outside and
calling pcall afterwards leaves the frame installed on the error path.

`L->nCcalls` (L+0x30, u16) is not touched by the interpreter. A direct entry neither bumps nor
leaks it, unlike `luaD_call`, which is why repeated direct entries do not climb toward the 200
limit. Keep it balanced if the chunk itself calls engine helpers.

## 5. Offline checklist before running again

1. `*(u64*)(proto+0x78)` is non-null and `*(u64*)(proto+0x20)` equals it.
2. `*(u32*)(proto+0xAC)` (sizecode) is greater than 0.
3. `word = *(u32*)(code)`; `op = word & 0xFF`; `op` is in the 94-value list above, or
   `*(u8*)(base+0x25A85C0+(op-0x0A)) != 94` when `0x0A <= op <= 0xFE`. A compiler-emitted
   chunk starts with word 0x0000003E (PREPVARARGS), which is valid.
4. `ci->savedpc == code` after the build, and `L->base == ci->base`.
5. `L->ci == ci`, `ci == parent + 0x30`, `ci <= L->end_ci`.
6. `ci->flags == 1`, `ci->top <= L->stack_last`, `L->top <= ci->top`.

A one-line opcode validator for the injected module:

```cpp
static bool OpcodeDispatches(unsigned char* base, unsigned int word)
{
    unsigned op = word & 0xFF;
    if (op < 0x0A || op > 0xFE)
        return false;
    return *reinterpret_cast<unsigned char*>(base + 0x25A85C0 + (op - 0x0A)) != 94;
}
```

If step 3 fails, the bytecode is wrong, not the frame: the loader's opcode remap produced a
byte this build does not execute. Check the encode/remap pass before touching CallInfo again.
