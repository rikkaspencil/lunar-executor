# Proto addressing: closure -> Proto body -> code

Offline static analysis of the flat dump
`<home>\AppData\Local\Temp\executor-dump\host-52320.pe`
(image base 0x7FF658180000, RVA == file offset) in the IDA MCP `ida` session, cross checked against the
live TaskScheduler logs already in this repo. No live client was run for this document.

All addresses are RVAs. Field offsets are decimal with hex in parentheses. This document
answers one question only: how to get from a live closure pointer to a correct instruction
word, and why the earlier reads looked shifted.

## Verified answer

```c
/* closure is the closure object pointer (the value in the TValue payload / ci->func data),
   not the address of the stack slot. */
uint64_t p          = *(uint64_t*)(closure + 0x18);  /* Proto body, == luaF_newproto return */
uint64_t codeentry  = *(uint64_t*)(p + 0x20);         /* first instruction to execute  */
uint64_t code       = *(uint64_t*)(p + 0x78);         /* instruction array base        */
uint32_t sizecode   = *(uint32_t*)(p + 0xAC);         /* word count, 32-bit words      */
uint8_t  maxstack   = *(uint8_t*) (p + 0x03);
```

There is no second dereference and no +0x40 and no -0x20. The pointer stored at closure+0x18
is the Proto body itself, and the deserializer writes 0x20, 0x78 and 0xAC relative to exactly
that pointer. After a load, `codeentry == code` by construction.

## 1. What closure+0x18 points to

### 1.1 luaF_newproto (0x2586E60) returns the body, not the block

Hex-Rays, whole function (body init part, edited for readability, types and calls as in the
decompiler output):

```c
v3 = *(_QWORD *)(a1 + 104);                 /* L->global */
/* fast (slab) path */
v4 = *(_QWORD *)(v3 + 432 + 8*idx);
v6 = *(int *)(v4 + 48);                     /* offset inside the slab */
v7 = v6 + v4 + 64;                          /* body = slab + 0x40 + offset */
/* slow path */
v11 = (*(...)(v3 + 40, 0, 0, 304))(..);     /* 304 = 0x130 bytes total  */
*(_DWORD *)(v11 + 36) = 240;                /* 240 = 0xF0 bytes body    */
v7 = v11 + 64;                              /* body = block + 0x40      */
...
*(_QWORD *)(v7 + 32) = 0;                   /* Proto+0x20 codeentry = 0 */
*(_QWORD *)(v7 + 120) = 0;                  /* Proto+0x78 code      = 0 */
return v7;
```

So 0x130 = 0x40 (allocator chunk header) + 0xF0 (Proto body), and the returned value is the
body. Every field offset in this document is relative to that returned value. The
`+0x40` in the earlier doc is the header size, it is already applied inside luaF_newproto.

### 1.2 The deserializer stores that exact value into closure+0x18

- 0x25798EF `call luaF_newproto`, result kept in r15 and in [rbp+550h+var_5E8].
  0x25798FC `lea rdx,[rax+40h]; mov [rdx], rcx` confirms the same body base for the
  source field (storage = source - (p+0x40)).
- Child closure (constant pool case), 0x257B96D..0x257B99E:

```asm
257B97A  mov     byte ptr [rbx+1], 7      ; tt = LUA_TFUNCTION
257B97E  movzx   eax, byte ptr [r15+4]    ; L->tt
257B983  mov     [rbx+2], al
257B986  mov     byte ptr [rbx+6], 0      ; isC = 0
257B98A  mov     rax, [rbp+550h+var_570]  ; env table
257B98E  mov     [rbx+10h], rax           ; cl->env
257B992  mov     [rbx+4], r12b            ; cl->nupvalues
257B996  movzx   eax, byte ptr [r13+3]    ; proto->maxstacksize
257B99B  mov     [rbx+3], al              ; cl->stacksize
257B99E  mov     [rbx+18h], r13           ; cl->l.p = proto  (no adjustment)
```

r13 comes from the proto table (0x257B802..0x257B819, lookup helper sub_7FF65A6F8000), which
holds the luaF_newproto return values. The main chunk closure is built the same way at
0x257CA17..0x257CA4E (allocation size 0x20 for 0 upvalues, `mov [rbx+18h], r13`), then pushed as a
TValue with tt 7 at 0x257CA5A.

### 1.3 Engine side reads the same offset pair

```asm
254D7D2  mov   rdx, [r13+18h]        ; p  = cl->l.p        (closure+0x18)
254D7D8  inc   dword ptr [rdx+58h]   ; per-call counter    (Proto+0x58)
254D7DB  movzx ecx, byte ptr [rdx+4]  ; numparams           (Proto+0x04)
254D800  cmp   byte ptr [rdx+5], 0   ; is_vararg           (Proto+0x05)
254D811  mov   rax, [rdx+78h]        ; p->code             (Proto+0x78)
254D815  mov   [r8+20h], rax         ; ci->savedpc = code
254D819  cmp   qword ptr [rdx+68h], 0
254D820  cmp   qword ptr [rdx+60h], 0
254D827  mov   dword ptr [r8+2Ch], 4 ; ci->flags (0x60/0x68 both set)
259E30E  mov   r15, [rdx+20h]        ; pc = p->codeentry   (Proto+0x20)
259E317  mov   r14, [rdx+70h]        ; k                   (Proto+0x70)
```

Precall also sizes frames from Closure+3 (0x254D4BB), which was copied from Proto+3.

### 1.4 Live confirmation of the body, not the header

`module/build125/Logs.log`, sample stack top protos (raw `proto+00` rows):

```
proto=0x22F93DE8E30   proto+00 = 0002010002000E02 0000045F275EDD38 0 FFFFFDD06C2171B8
proto=0x22FDDBF2B40   proto+00 = 0002010002000E01 0000045F855286A8 0 FFFFFDD02240D4A8
```

Byte layout of 0002010002000E01: 01 0E 00 02 00 01 02 00 = marked 1, tt 14 (LUA_TPROTO),
ttL 0, maxstacksize 2, numparams 0, is_vararg 1, flags 2, nups 0. The 0E02 sample is the same
header with nups = 2 (it is the closure-with-upvalues variant). A pointer that was 0x20 low
would put allocator/slab bookkeeping at that address instead, and a pointer 0x20 high would
show source/typeinfo. Neither is what any logged Proto shows.

Second check, the same logs: `mem[p+0x50] - p == 0x50` (`code50=0x22FDDBF2B90` with
`proto=0x22FDDBF2B40`). Across builds 77..125 that identity holds in all 368 logged setup
frames, zero exceptions. +0x50 holds the empty child proto array
sentinel, which luaF_newproto writes as `*(p+0x50) = p+0x50` (0x2586E60: `*(_QWORD*)(v7+80) = v7+80`).
A 0x20 base error would show p+0x30 there (the debuginsn self pointer), i.e. 0x50-0x20.

That +0x50 value is also the trap in the existing module logs: `code50` in
`task_scheduler.cpp` is not a code pointer at all, it is the sentinel `p+0x50`.

## 2. Offsets the deserializer writes, relative to closure+0x18

### 2.1 Code path, 0x2579D21 and around

```asm
2579D16  call  guard_dispatch_icall     ; luaM_newarray(4 * sizecode)
2579D1C  mov   rdi, [rsp+650h+var_5E8]  ; rdi = Proto body
2579D21  mov   [rdi+78h], r14           ; Proto+0x78 = code array (absolute)
2579D25  mov   [rdi+0ACh], ebx          ; Proto+0xAC = sizecode (words)
2579D40  mov   rax, [rsp+650h+var_600]
2579D45  mov   ecx, [rax+r9]
2579D52  mov   rax, [rdi+78h]
2579D56  mov   [rdx+rax], ecx           ; code[i] = blob word, verbatim
...
2579D90  mov   edx, [r8]                ; opcode remap pass
2579D96  movzx ecx, byte ptr [rax+r14+72C97B0h]
2579DA9  mov   [r8], eax
2579DFB  mov   r8, rdx                  ; rdx = [rdi+78h]
2579DFE  mov   [rdi+20h], r8            ; Proto+0x20 = Proto+0x78
```

0x2579DFB is `mov r8, rdx` after 0x2579DE7 `mov rdx, [rdi+78h]`, so the store at 0x2579DFE is
literally the same value that was written at 0x2579D21. The other +0x20 stores in that
function belong to C closure construction (0x257A258, 0x257AABC, 0x257BC89: tt 6 at +1, C
function pointer at +0x28), and the only other +0x78 store is L->top at 0x257CD78. No other
path in the loader touches Proto+0x20 or Proto+0x78.

### 2.2 Compiler finalize path behaves the same

For protos that come out of the compiler finalizer instead of the blob:

```asm
43903AE  call  luaF_newproto
4390767  mov   [rdi+78h], rcx          ; code
4390779  mov   [rdi+0ACh], eax         ; sizecode
43907BF  mov   rax, [rdi+78h]
43907C3  mov   [rdi+20h], rax          ; codeentry = code
```

So both loaders agree: `codeentry` is a copy of `code` taken after the opcode remap.

### 2.3 Field table relative to the closure+0x18 pointer

| Off | Size | Field | Read as |
| --- | --- | --- | --- |
| 0x00 | 1 | marked (GC) | byte |
| 0x01 | 1 | tt = 14 (LUA_TPROTO) | byte, validation |
| 0x02 | 1 | ttL | byte |
| 0x03 | 1 | **maxstacksize** | byte |
| 0x04 | 1 | numparams | byte |
| 0x05 | 1 | is_vararg | byte |
| 0x06 | 1 | flags | byte |
| 0x07 | 1 | nups | byte |
| 0x08 | 8 | abslineinfo | encoded, empty = p+0x08 |
| 0x10 | 8 | upvalues | absolute |
| 0x18 | 8 | debugname | encoded, null = -(p+0x18) |
| 0x20 | 8 | **codeentry** | absolute, == code after load |
| 0x28 | 8 | (unused) | encoded, null = -(p+0x28) |
| 0x30 | 8 | debuginsn | encoded, empty = p+0x30 |
| 0x40 | 8 | source | encoded, do not read raw |
| 0x48 | 8 | locvars | encoded, empty = p+0x48 |
| 0x50 | 8 | p (child protos) | encoded, empty = p+0x50 |
| 0x58 | 4 | per-call counter (incremented in the VM) | int |
| 0x70 | 8 | **k** (TValue array, 16-byte entries) | absolute |
| 0x78 | 8 | **code** | absolute |
| 0x88 | 8 | lineinfo | encoded |
| 0x90 | 8 | typeinfo | encoded, empty = p+0x90 |
| 0x98 | 4 | sizetypeinfo | int |
| 0x9C | 4 | linegaplog2 | int |
| 0xA0 | 4 | sizelineinfo | int |
| 0xA4 | 4 | sizelocvars | int |
| 0xA8 | 4 | linedefined | int |
| 0xAC | 4 | **sizecode** | int, counts 32-bit words |
| 0xB0 | 4 | bytecodeid | int |
| 0xB4 | 4 | sizeupvalues | int |
| 0xB8 | 4 | sizek | int |
| 0xBC | 4 | sizep | int |
| 0xC0 | 8 | feedbackvec | absolute |
| 0xC8 | 4 | feedbackvecsize | int |
| 0xCC | 4 | funid | int |
| 0xE0 | 8 | cost | uint64 (version >= 12) |

## 3. Why the reads looked 0x20 apart

### 3.1 It cannot happen inside one Proto

After a load, 0x2579D21 and 0x2579DFE store the same register value into +0x78 and +0x20. The
only way to see a 0x20 gap at those two reads is to read two different Protos. A base shift
does not produce it either, because the two offsets are a fixed 0x58 apart. The candidate
base errors land on these fields (addresses from the live dump, Proto 0x22FDDBF1790):

| base | read at base+0x20 | read at base+0x78 |
| --- | --- | --- |
| p (correct) | code, 0x22F9381D7D8 | code, 0x22F9381D7D8 |
| p-0x20 | body+0x00 = 0x0002010002000E01, not a pointer | body+0x58 = 0, not a pointer |
| p+0x20 | body+0x40 = 0x000000001C5D4100, encoded source | body+0x98 = sizetypeinfo/linegaplog2, ints |

So a 0x20 base error would have produced obvious junk (a byte header, a zero, or small ints),
not two code-looking pointers. Your two values were both real code pointers, which means both
Protos were real, just not the same one.

### 3.2 The 0x20 step is the allocator size class, and retries hit it every time

The blob's code array is 6 words = 0x18 bytes, which lands in the 0x20 allocation class, and a
closure with 0 upvalues is 0x20 bytes (`mov r9d,20h` at 0x257C9AB). Both are carved from a slab where
the next body starts immediately, 0x20 later. Every retry allocates a new Proto, closure and
code array, so consecutive attempts differ by exactly 0x20. From
`module/build125/Logs.log` (one line per load attempt, `setup frame` records):

```
closure=0x22F93867FB0 proto=0x22FDDBF2B40 code=0x22F9381D7F8
closure=0x22F93867F90 proto=0x22FDDBF1790 code=0x22F9381D7D8   dCode = -0x20, dClosure = -0x20
closure=0x22F93867F70 proto=0x22FDDBF8A70 code=0x22F9381D7B8   dCode = -0x20, dClosure = -0x20
closure=0x22F93867F50 proto=0x22FDDC0BE00 code=0x22F9381D798   dCode = -0x20, dClosure = -0x20
```

The same -0x20 step repeats in every build that logged more than one attempt (build117,
build118, build119, build120; every delta is -0x20, including all 24 in build118 and 9 in
build119, e.g. build119 code arrays 0x24F00541AB8, 0x24F00541A98, 0x24F00541A78). That is
the signature: a codeentry
from one attempt compared with a code from the next (or from a cached Proto pointer that the
engine already freed and the allocator reused one class lower) gives exactly -0x20, and the
reverse order gives +0x20.

Check against the whole log corpus: in every `setup frame` block that also dumps the proto
rows (67 blocks across module/build117..build125), `*(p+0x20)` equals the fourth qword of the
`proto+60` row, i.e. `*(p+0x78)`. Zero mismatches. The 0x20 gap never occurs inside a
single Proto in any captured run.

### 3.3 Operational rule

Re-read `p = *(closure+0x18)` from the closure you are about to call, in the same frame you are
about to run, and do not cache a Proto pointer across loads. Every failed or repeated load
leaks/reuses a Proto, and the next one lands 0x20 away, which is exactly how a mixed read
turns into a phantom "offset bug".

## 4. Verified snippet

Minimal form, the one to use:

```c
#include <stdint.h>

static void ProtoAddressing(uint64_t closure, uint64_t* out_entry, uint64_t* out_code,
                            uint32_t* out_sizecode, uint8_t* out_maxstack)
{
    uint64_t p = *(uint64_t*)(uintptr_t)(closure + 0x18);   /* Proto body */
    *out_entry    = *(uint64_t*)(uintptr_t)(p + 0x20);      /* codeentry  */
    *out_code     = *(uint64_t*)(uintptr_t)(p + 0x78);      /* code       */
    *out_sizecode = *(uint32_t*)(uintptr_t)(p + 0xAC);      /* words      */
    *out_maxstack = *(uint8_t*) (uintptr_t)(p + 0x03);
}
```

Hardened form with the checks that would have caught this immediately:

```c
#include <stdint.h>

typedef struct {
    uint64_t proto;
    uint64_t codeentry;
    uint64_t code;
    uint64_t k;
    uint32_t sizecode;
    uint32_t sizek;
    uint8_t  maxstacksize;
    uint8_t  numparams;
    uint8_t  isvararg;
    uint8_t  nups;
} ProtoView;

/* Returns 1 only if the closure looks like an L closure and closure+0x18 looks like a Proto. */
static int ReadProto(uint64_t closure, ProtoView* v)
{
    if (closure == 0)
        return 0;

    const uint8_t* cl = (const uint8_t*)(uintptr_t)closure;

    if (cl[1] != 7 || cl[6] != 0)   /* tt == LUA_TFUNCTION, isC == 0 */
        return 0;

    uint64_t p = *(const uint64_t*)(cl + 0x18);   /* the one and only deref */
    if (p == 0)
        return 0;

    const uint8_t* pb = (const uint8_t*)(uintptr_t)p;
    if (pb[1] != 14)                /* LUA_TPROTO tag in this build */
        return 0;

    uint32_t words = *(const uint32_t*)(pb + 0xAC);
    uint64_t code  = *(const uint64_t*)(pb + 0x78);
    uint64_t entry = *(const uint64_t*)(pb + 0x20);

    if (words == 0 || words > 0x100000 || code == 0 || entry == 0)
        return 0;

    /* After a load these are the same buffer. A gap means a stale Proto or a mixed read. */
    if (entry != code)
        return 0;

    v->proto       = p;
    v->codeentry   = entry;
    v->code        = code;
    v->k           = *(const uint64_t*)(pb + 0x70);
    v->sizecode    = words;
    v->sizek       = *(const uint32_t*)(pb + 0xB8);
    v->maxstacksize= pb[0x03];
    v->numparams   = pb[0x04];
    v->isvararg    = pb[0x05];
    v->nups        = pb[0x07];
    return 1;
}
```

Worked example, taken straight from build125 (`Logs.log`, attempt 2):

```
closure           0x22F93867F90
*(closure+0x18)   0x22FDDBF1790      proto+00 = 0002010002000E01 (tt 14, maxstack 2, is_vararg 1)
*(proto+0x20)     0x22F9381D7D8      == *(proto+0x78)
*(proto+0xAC)     6                  words 3E 00000000 | 79 000100 | 00 40000000 | F6 00020102 | C0 | C2
*(proto+0x03)     2
```

Those six words are exactly what the module already reads at the code pointer:
`0000003E 00010079 40000000 000201F6 C0 000201 C2 000100`. They are in runtime opcode space (the
0x2579D90 remap pass already ran), so do not re-encode them.

## 5. Consequences for the module

1. `SetupFrame` is correct where it uses Proto+0x20, +0x03 and +0x78. It is wrong only where it
   treats +0x50 as a code candidate (`code50`); that field is the child proto array sentinel,
   and it is why the bytes at that address are the pointer itself (`C0 8A BF DD 2F 02 00 00`).
2. The manual frame should set `ci+0x20 = *(p+0x20)` (same value as code), and if you build a
   Proto by hand, write both +0x20 and +0x78 with the same pointer and 0xAC with the word count.
3. Any future "field X looks 0x20 off" observation should be checked inside a single frame
   first: tt byte at p+1 equal to 14, maxstack at p+3 in 1..255, `entry == code`, and
   `mem[p+0x50] == p+0x50` when `sizep == 0`. All four together pin the base to the Proto body.

## 6. How this was checked

- IDA MCP `ida` on `host-52320-flat.pe`, image base 0x7FF658180000.
- Hex-Rays: 0x2586E60 (luaF_newproto), 0x254D090 (luaD_precall), 0x25781D0 (luaU_undump, targeted
  region 0x25798A0..0x2579E10 and closure sites 0x257B800..0x257B9B0, 0x257C980..0x257CA70),
  0x4390290..0x4390800 (compiler finalize), 0x258E0C0 (VM entry trampoline).
- Disassembly: 0x2579D16..0x2579E02 store order, 0x257B97A..0x257B99E closure init,
  0x259E2D1..0x259E31B interpreter prologue.
- Live logs in `module/build117..build125/Logs.log`: 67 `proto+00/20/60` blocks,
  `*(p+0x20) == *(p+0x78)` in all 67, plus the per-attempt 0x20 step in the code array and
  closure addresses (checked across build77..build125 for the 368 `code50 == proto+0x50`
  frames).
