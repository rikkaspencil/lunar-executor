# Proto layout written by the bytecode deserializer at RVA 0x25781D0

Offline static analysis of `<home>\AppData\Local\Temp\executor-dump\host-52320.pe`
(image base 0x7FF658180000, RVA == file offset, loaded in the IDA MCP `ida` session as
`host-52320-flat.pe`). No live client was touched. All addresses below are RVAs unless
marked otherwise. Offsets are decimal with hex in parentheses.

## TL;DR

1. **Instruction array (`Proto::code`) is at Proto+0x78 (120).** Absolute pointer.
   The word count `sizecode` is at Proto+0xAC (172) and counts **32-bit words**, not
   instructions.
2. **Execution entry (`Proto::codeentry`) is at Proto+0x20 (32).** The interpreter starts
   every new Lua frame at `p->codeentry`, not at `p->code` (`pc = SingleStep ? p->code : p->codeentry`).
   Reading only +0x78 is not enough: a hand-built Proto with +0x78 set and +0x20 zero starts
   executing at address 0, which is exactly the "garbage pc / invalid opcode failfast" symptom.
   The loader points both fields at the same buffer, so both must be written.
3. **The loader rewrites every instruction word.** `word = (word & 0xFFFFFF00) | A[word & 0xFF]`,
   with table A at RVA 0x72C97B0 (a 256-byte permutation, only 1 fixed point). The serialized
   opcode byte is `(uint8_t)(-29 * enum_opcode)`; the runtime opcode is
   `A[(uint8_t)(-29 * enum_opcode)]`. Table B at RVA 0x72C98B0 is the exact inverse of that
   composition for all 256 values (verified), and is only used to decide 1 vs 2 words per
   instruction.
4. **No call to 0x4390290 from the loader.** 0x4390290 is the compiler-side finalize encoder
   and performs the *same* math (`A[(uint8_t)(-29 * op)]` plus the 1/2 word decision), which
   confirms the mapping direction.
5. After the opcode remap the loader further rewrites three opcodes when the AUX constant
   resolves to a hashed string atom: 0x89 -> 0x54, 0xCF -> 0xC3, 0xD0 -> 0x7F
   (GETTABLEKS -> GETUDATAKS, SETTABLEKS -> SETUDATAKS, NAMECALL -> NAMECALLUDATA).
6. **Warning: `module/Dependencies/Luau2/VM/src/lobject.h` does not describe this build.**
   It puts `code` at 0x50, `codeentry` at 0x78 and `k` at 0x48. The shipped binary has
   `code` at 0x78, `codeentry` at 0x20, `k` at 0x70. Same for the `PROTO_*_ENC` mapping in
   `module/Roblox/Encryptions.hpp` (see the last section). Do not use those constants for a
   Proto that the shipped engine will read.

## Function map

| RVA | Role |
| --- | --- |
| 0x25781D0 | `luaU_undump` / `loadsafe`. Whole deserializer, 0x4E17 bytes, single function chunk. Arguments: `a1 = lua_State*`, `a2 = LoadContext*`. |
| 0x2586E60 | `luaF_newproto`. Allocates 0x130 bytes, zero-inits, returns `alloc + 0x40`. Proto body is 0xF0 bytes. |
| 0x2576CE0 | `readVarInt` (LEB128, unsigned). |
| 0x2577570 | `readString` (varint id into the string table, then interned via the inlined `luaS_newlstr`). |
| 0x2576AF0 | Op length adapter: returns 2 for the 33 AUX opcodes (enum values 7,8,12,15,16,20,27..32,53,55,58,60,66,74,75,77..80,83..88,90,91,93,94), else 1. |
| 0x72C97B0 | Table A, 256 bytes: serialized opcode -> runtime opcode. |
| 0x72C98B0 | Table B, 256 bytes: runtime opcode -> enum opcode (= inverse of A after the -29 scramble). |
| 0x259B710 | `luaV_execute`. |
| 0x254D090, 0x254DD60, 0x2551C90, 0x2554FD0, 0x2555AB0 | `luaD_precall` variants: `ci->savedpc = p->code` (Proto+0x78). |
| 0x4390290 | Compiler-side finalize encoder (`A[-29*op]` + op length). Not called by the loader. |

The binary is the same source version as `module/Dependencies/Luau2/VM/src/lvmload.cpp`
(same header checks, same read order, same constant kinds, same version 11/12 extras), plus
the opcode mangling step and a shuffled struct layout.

## Proto layout (240 bytes, from 0x2586E60 and the loader's stores)

Encoding column: `abs` = plain absolute pointer; `f+p` = storage holds `field_addr + ptr`;
`f-p` = storage holds `field_addr - ptr`; `p-f` = storage holds `ptr - field_addr`.

| Off | Size | Field | Enc | How the loader writes it | Confidence |
| --- | --- | --- | --- | --- | --- |
| 0x00 | 1 | `marked` (GC byte) | - | `*p = L->global->gcmark & 3` | high |
| 0x01 | 1 | `tt` = 14 (LUA_TPROTO in this build) | - | `*(p+1) = 14` | high |
| 0x02 | 1 | `thread tag` (`L->tt`) | - | `*(p+2) = L->[4]` | high |
| 0x03 | 1 | `maxstacksize` | - | 1st header byte read | high |
| 0x04 | 1 | `numparams` | - | 2nd header byte read | high |
| 0x05 | 1 | `is_vararg` | - | 4th header byte read | high |
| 0x06 | 1 | `flags` (only if version >= 4; bit 3 = LPF_INLINABLE) | - | 5th header byte read | high |
| 0x07 | 1 | `nups` | - | 3rd header byte read | high |
| 0x08 | 8 | `abslineinfo` (`int*`) | f+p | `= block + align4(sizecode)` | high |
| 0x10 | 8 | `upvalues` (`TString**`, 8-byte entries) | abs | `= luaM_newarray(8*sizeupvalues)` | high |
| 0x18 | 8 | `debugname` (`TString*`) | p-f | `= readString() - (p+0x18)` | high |
| 0x20 | 8 | **`codeentry`** (`uint32_t*`) | abs | `= code` (after the remap pass) | high |
| 0x28 | 8 | not written (GC list slot in this layout) | - | stays `-field` (null) from `luaF_newproto` | medium |
| 0x30 | 8 | `debuginsn` (`uint8_t*`, indexed by `pc - code`) | f-p | not written by the loader | medium |
| 0x38 | 8 | not written | - | stays 0 | low |
| 0x40 | 8 | `source` (`TString*`, the chunkname) | p-f | `= psource - (p+0x40)` | high |
| 0x48 | 8 | `locvars` (`LocVar*`, 24-byte entries) | f-p | `= (p+0x48) - alloc` | high |
| 0x50 | 8 | `p` (`Proto**`, child protos) | f+p | `= alloc + (p+0x50)` | high |
| 0x58 | 8 | not written | - | stays 0 | low |
| 0x60 | 8 | not written | - | stays 0 | low |
| 0x68 | 8 | not written | - | stays 0 | low |
| 0x70 | 8 | **`k`** (`TValue*`, 16-byte entries) | abs | `= luaM_newarray(16*sizek)` | high |
| 0x78 | 8 | **`code`** (`uint32_t*`) | abs | `= luaM_newarray(4*sizecode)` | high |
| 0x80 | 8 | not written | - | stays 0 | low |
| 0x88 | 8 | `lineinfo` (`uint8_t*`, one byte per word) | p-f | `= block - (p+0x88)` | high |
| 0x90 | 8 | `typeinfo` (`uint8_t*`) | f+p | `= alloc + (p+0x90)` | high |
| 0x98 | 4 | `sizetypeinfo` | - | `= header + typesize` | high |
| 0x9C | 4 | `linegaplog2` | - | byte read after the lineinfo flag | high |
| 0xA0 | 4 | `sizelineinfo` (bytes, lineinfo + abslineinfo block) | - | `= align4(sizecode) + 4*intervals` | high |
| 0xA4 | 4 | `sizelocvars` | - | varint | high |
| 0xA8 | 4 | `linedefined` | - | varint | high |
| 0xAC | 4 | **`sizecode`** (in 32-bit words) | - | varint | high |
| 0xB0 | 4 | `bytecodeid` | - | proto index in the chunk | high |
| 0xB4 | 4 | `sizeupvalues` | - | varint | high |
| 0xB8 | 4 | `sizek` | - | varint | high |
| 0xBC | 4 | `sizep` | - | varint | high |
| 0xC0 | 8 | `feedbackvec` (16-byte slots) | abs | `= luaM_newarray(16*count)` | high |
| 0xC8 | 4 | `feedbackvecsize` | - | varint, version >= 11 | high |
| 0xCC | 4 | `funid` | - | `global->lastprotoid++` | high |
| 0xD0 | 8 | not written | - | stays 0 | low |
| 0xD8 | 8 | not written | - | stays 0 | low |
| 0xE0 | 8 | `cost` (`uint64_t`) | - | varint64, version >= 12 and `flags & 8` | high |

Field names come from `module/Dependencies/Luau2/VM/src/lvmload.cpp`; the *offsets* are the
ones the shipped binary actually uses (see the evidence snippets below). The int block
0x98..0xCC is where it matters: `sizecode` is 0xAC, not 0x90 or 0xB8.

### `luaF_newproto` (0x2586E60) zero-init

```c
v7 = alloc + 0x40;                       // returned Proto*
*(_BYTE*)v7 = gcmark; *(_BYTE*)(v7+1) = 14; *(_BYTE*)(v7+2) = L->tt;
*(_QWORD*)(v7+64)  = -(v7+64);           // source       = null (p-f encoding, null = -field)
*(_QWORD*)(v7+8)   = v7+8;               // abslineinfo  (f+p, empty)
*(_QWORD*)(v7+72)  = v7+72;              // locvars
*(_QWORD*)(v7+80)  = v7+80;              // p
*(_QWORD*)(v7+136) = -(v7+136);          // lineinfo     = null
*(_QWORD*)(v7+24)  = -(v7+24);           // debugname    = null
*(_QWORD*)(v7+48)  = v7+48;              // debuginsn
*(_QWORD*)(v7+144) = v7+144;             // typeinfo
*(_QWORD*)(v7+40)  = -(v7+40);           // ??? (0x28) null
*(_QWORD*)(v7+112) = 0;                  // k   (absolute)
*(_QWORD*)(v7+120) = 0;                  // code (absolute)
*(_QWORD*)(v7+32)  = 0;                  // codeentry (absolute)
```

The allocation is 0x130 bytes and the returned Proto is at +0x40, so the last valid field
byte is Proto+0xEF. Anything you build by hand must be a 0xF0 body with the same header.

## The code path, step by step

### 1. `sizecode` and the raw copy (0x2579D21)

```asm
2579D16  call    guard_dispatch_icall      ; luaM_newarray(4 * sizecode)
2579D1C  mov     rdi, [rsp+var_5E8]        ; rdi = Proto*
2579D21  mov     [rdi+78h], r14            ; p->code = alloc
2579D25  mov     [rdi+0ACh], ebx           ; p->sizecode = sizecode
2579D40  mov     rax, [rsp+var_600]        ; source cursor
2579D45  mov     ecx, [rax+r9]
2579D49  add     rax, 4
2579D52  mov     rax, [rdi+78h]
2579D56  mov     [rdx+rax], ecx            ; p->code[i] = blob word (verbatim, 4 bytes)
2579D60  mov     ebx, [rdi+0ACh]
2579D66  cmp     r8d, ebx
2579D69  jl      short 2579D40
```

No decoding happens here: the words are copied as-is.

### 2. Opcode remap loop (0x2579D90..0x2579DF9)

```asm
2579D90  mov     edx, [r8]                 ; w = *pc
2579D93  movzx   eax, dl                   ; op = w & 0xFF
2579D96  movzx   ecx, byte ptr [rax+r14+72C97B0h]   ; A[op]
2579D9F  and     edx, 0FFFFFF00h
2579DA5  or      ecx, edx
2579DA9  mov     [r8], eax                 ; *pc = (w & ~0xFF) | A[op]
2579DAC  movzx   ecx, cl                   ; new op
2579DAF  movzx   eax, byte ptr [rcx+r14+72C98B0h]   ; B[new op]
2579DB8  add     eax, -7
2579DBB  cmp     eax, 0x57
2579DBE  ja      default                   ; 4 bytes
2579DD8  mov     eax, 8                   ; AUX opcodes
2579DE4  add     r8, rax                   ; advance 4 or 8
2579DE7  mov     rdx, [rdi+78h]
2579DEB  movsxd  rax, [rdi+0ACh]
2579DF2  lea     rcx, [rdx+rax*4]
2579DF6  cmp     r8, rcx
2579DF9  jb      short 2579D90
2579DFB  mov     r8, rdx
2579DFE  mov     [rdi+20h], r8             ; p->codeentry = p->code
```

Consequences:

* The loop is unconditional (no version gate) and runs over the whole array before anything
  is executed.
* It rewrites **only the first word** of each instruction. AUX words are skipped by the `add r8`
  stride, so AUX values (constant indices, slot indices, jump AUX registers) are already in
  their final form in the blob.
* `codeentry` is set here, *after* the remap, so both fields reference the same, already
  mangled buffer.

### 3. Opcode numbering

`A` is a permutation of 0..255 (only `A[0x96] == 0x96`), so this is not a no-op. The scheme
is a fixed multiplicative scramble followed by A:

```
serialized byte   = (uint8_t)(-29 * enum_opcode)        // -29 == 0xE3
runtime opcode    = A[serialized byte]
enum opcode       = B[runtime opcode]
```

Verified numerically: `B[A[(uint8_t)(-29*op)]] == op` for all 256 values, so B is the exact
inverse and the direction is not ambiguous. Cross-checks against
`module/Dependencies/Luau2/Common/include/Luau/Bytecode.h`:

| opcode | enum | scramble | runtime (A[..]) | seen in binary at |
| --- | --- | --- | --- | --- |
| LOP_GETTABLEKS | 15 | 77 | 137 (0x89) | 0x257BFA9 (udata fixup compares 0x89) |
| LOP_SETTABLEKS | 16 | 48 | 207 (0xCF) | 0x257BFB0 |
| LOP_NAMECALL | 20 | 188 | 208 (0xD0) | 0x257BFB5 |
| LOP_GETUDATAKS | 83 | 153 | 84 (0x54) | fixup target |
| LOP_SETUDATAKS | 84 | 124 | 195 (0xC3) | fixup target |
| LOP_NAMECALLUDATA | 85 | 95 | 127 (0x7F) | fixup target |

Independent confirmation: the VM's own backpatch site at 0x259B975 is
`mov edx, 4Dh` (= 77, the scrambled GETTABLEKS) followed by `A[0x4D] = 137` written into the
live instruction, which is exactly the enum 15 case above.

**Practical consequence.** If your blob carries raw Luau *enum* opcodes (what
`BytecodeBuilder` emits), every opcode byte must be pre-scrambled to
`(uint8_t)(-29*op)` before the loader sees it. If it carries runtime opcodes copied out of a
live Proto, the loader will corrupt them. Either mismatch produces the invalid-opcode failfast
on the first dispatch.

### 4. Post-load opcode rewrite (0x257BFA6)

```asm
257BF87  mov     rbx, [r15+78h]           ; code
257BF8B  movsxd  rax, [r15+0ACh]          ; sizecode
257BF92  lea     rcx, [rbx+rax*4]         ; end
257BFA6  movzx   eax, byte ptr [rbx]      ; op
257BFA9  sub     eax, 89h
257BFAE  jz      -> esi = 54h             ; GETTABLEKS  -> GETUDATAKS
257BFB0  sub     eax, 46h
257BFB3  jz      -> esi = 0C3h            ; SETTABLEKS  -> SETUDATAKS
257BFB5  cmp     eax, 1
257BFB8  jnz     skip
257BFBA  lea     esi, [rax+7Eh]           ; NAMECALL    -> NAMECALLUDATA
257BFCB  mov     eax, [rbx+4]             ; AUX = constant index
257BFCE  cmp     eax, 10000h
257BFD5  shl     rax, 4
257BFD9  add     rax, [r15+70h]           ; &k[idx]
257BFDD  mov     rdi, [rax]               ; TValue payload (TString*)
257BFE0  movzx   eax, word ptr [rdi+6]    ; string atom/hash
257BFE9  cmp     ax, 8000h                ; unresolved sentinel
...      <resolve via global->ecb, then patch opcode>
```

This is the `LuauUdataDirectAccess6` block from `lvmload.cpp` (GETTABLEKS/SETTABLEKS/NAMECALL
-> *UDATA* variants when the constant string resolves). It mutates the same buffer that both
+0x78 and +0x20 point at, so a manual loader that skips it still runs, but loses the fast path
(and writes an opcode the VM will treat as the generic one, which is fine).

### 5. Word count table

Instruction size in the stream is decided by the *enum* opcode `B[runtime]`, using the exact
set from `Luau::getOpLength` (`module/Dependencies/Luau2/Common/include/Luau/BytecodeUtils.h`):
7, 8, 12, 15, 16, 20, 27..32, 53, 55, 58, 60, 66, 74, 75, 77..80, 83..88, 90, 91, 93, 94.
Those are 8 bytes (2 words); everything else is 4 bytes (1 word). `sizecode` counts words, so
it is always >= the number of executed instructions.

## Interpreter cross-check (0x259B710)

Prologue (entry state):

```asm
259B800  mov     rcx, [rsi]               ; ci = L->ci            (rsi = &L->ci, L+0x58)
259B811  mov     r15, [rcx+20h]           ; pc = ci->savedpc      (CallInfo+0x20)
259B81A  mov     r11, [rax]               ; *ci->func (Closure)
259B81D  mov     rax, [rcx]               ; p = ci->p             (CallInfo+0x00)
259B825  mov     r14, [rax+70h]           ; k = p->k              (Proto+0x70)
```

Instruction index math (used by line/debug info, e.g. the BREAK/singlestep path at 0x259B896):

```asm
259B89C  mov     rcx, [rdx]               ; p = ci->p
259B89F  sub     rax, [rcx+78h]           ; pc - p->code          (Proto+0x78)
259B8A3  sar     rax, 2
259B8A9  sub     rax, [rcx+30h]           ; p->debuginsn base
259B8AD  movzx   ebx, byte ptr [rax+rcx+30h]
```

Frame entry for a Lua closure (both inline call sites, 0x259E306 and 0x259EB69):

```asm
259E2D4  movzx   ecx, byte ptr [rdx+4]    ; p->numparams
259E2E4  add     rcx, [r12+78h]           ; L->base + numparams
259E2F0  mov     [rax+0Ch], ebx           ; fill missing args with nil
259E2FC  cmp     byte ptr [rdx+5], 0      ; p->is_vararg
259E302  mov     rax, [ci+18h]            ; ci->top
259E306  mov     [r12+80h], rax           ; L->top
259E30E  mov     r15, [rdx+20h]           ; pc = p->codeentry   <-- the fetch source
259E312  mov     r13, [r12+78h]           ; base = L->base
259E317  mov     r14, [rdx+70h]           ; k = p->k
```

This matches `lvmexecute.cpp` lines 1111..1125:
```c
StkId argend = L->base + p->numparams;
while (argi < argend) setnilvalue(argi++);
L->top = p->is_vararg ? argi : ci->top;
pc = SingleStep ? p->code : p->codeentry;
k = p->k;
```

Out-of-line `luaD_precall` (0x254D811) stores the *other* field into the CallInfo:

```asm
254D806  mov     rax, [r8+18h]            ; ci->top (when is_vararg == 0)
254D80A  mov     [rbx+80h], rax           ; L->top
254D811  mov     rax, [rdx+78h]           ; p->code
254D815  mov     [r8+20h], rax            ; ci->savedpc = p->code
```

and the precall stack-size check uses Closure+3 for the frame size:

```asm
254D4BB  movzx   edx, byte ptr [r13+3]    ; Closure::stacksize
254D4C5  cmp     rax, rcx                 ; stack_last - top  vs  16*stacksize
```

which is `cl->stacksize` copied from `p->maxstacksize` (Proto+0x03), confirming the byte fields:

```c
// lvmload.cpp read order
p->maxstacksize = read<uint8_t>();   // Proto+0x03
p->numparams    = read<uint8_t>();   // Proto+0x04
p->nups         = read<uint8_t>();   // Proto+0x07
p->is_vararg    = read<uint8_t>();   // Proto+0x05
if (version >= 4) p->flags = read<uint8_t>();   // Proto+0x06
```

So: the interpreter *fetches* from +0x20, the CallInfo *entry pc* comes from +0x78 via
`precall`, and instruction indexing uses +0x78. All three are the same buffer because the
loader sets `codeentry = code`.

## What to change in the manual frame / proto builder

1. Write the instruction array base to **both** Proto+0x20 and Proto+0x78.
   If you own the CallInfo, also set `ci+0x20 = code` (that is what the prologue reads);
   the engine itself will overwrite it with +0x78 from `precall` on the next call anyway.
2. Write `sizecode` (word count) to Proto+0xAC. The VM uses it for line info, the udata
   fixup loop and every `pc - code` bound check.
3. Keep the words in *runtime* opcode space. If your blob was produced from
   `BytecodeBuilder`/`LuauOpcode` enum values, apply
   `op = (uint8_t)(-29 * op)` before writing the byte, and let the loader apply A. If you
   bypass the loader entirely, apply `op = A[(uint8_t)(-29*enum)]` yourself.
4. If you build the Proto by hand instead of calling 0x25781D0, also set Proto+0x03
   (maxstacksize) and Proto+0x04 (numparams), plus Proto+0x05/0x06/0x07, because
   `precall` sizes the frame from Closure::stacksize (copied from Proto+0x03) and pads
   arguments to Proto+0x04.
5. If you construct encoded pointers yourself, use the per-field encoding from the table
   above. Do not assume a single scheme: this build mixes `field + ptr` (+0x08, +0x50, +0x90),
   `field - ptr` (+0x48), and `ptr - field` (+0x18, +0x40, +0x88). Absolute pointers are
   +0x10, +0x20, +0x70, +0x78, +0xC0.

## Notes for `module/Roblox/Encryptions.hpp`

The header assigns `PROTO_SOURCE_ENC = VMValue2`, `PROTO_DEBUGNAME_ENC = VMValue2`,
`PROTO_LOCVARS_ENC = VMValue1`, `PROTO_LINEINFO_ENC = VMValue3`,
`PROTO_ABSLINEINFO_ENC = VMValue1`, `PROTO_TYPEINFO_ENC = VMValue1`,
`PROTO_UPVALUES_ENC = VMValue1`. Observed in the binary:

| field | Encryptions.hpp | binary |
| --- | --- | --- |
| source (+0x40) | VMValue2 (f-p) | p-f (VMValue4 polarity) |
| debugname (+0x18) | VMValue2 (f-p) | p-f (VMValue4 polarity) |
| locvars (+0x48) | VMValue1 (f+p) | f-p (VMValue2 polarity) |
| lineinfo (+0x88) | VMValue3 (xor) | p-f (VMValue4 polarity) |
| abslineinfo (+0x08) | VMValue1 | f+p, matches |
| typeinfo (+0x90) | VMValue1 | f+p, matches |
| upvalues (+0x10) | VMValue1 | plain absolute |

Either the header targets a different engine build or it needs fixing; the binary is the
authority for a Proto the shipped VM will read. `lobject.h`'s offsets (`code` 0x50,
`codeentry` 0x78, `k` 0x48) are likewise not this build.

## Confidence

* `code` = Proto+0x78, absolute: **very high**. Written by the allocator store, read by the
  whole remap/udata passes, used as `pc - p->code` base in the interpreter, and copied to
  `ci->savedpc` by every precall variant.
* `codeentry` = Proto+0x20, absolute, and it is what a new frame executes from: **very high**.
  Direct `mov r15, [rdx+20h]` at 0x259E30E/0x259EB71 feeding the dispatch register, and
  `lvmload.cpp` line 458 (`p->codeentry = p->code`) explains why they are equal.
* `sizecode` = Proto+0xAC **very high**; `k` = Proto+0x70 and `sizek` = Proto+0xB8
  **very high**.
* Opcode mangling (scramble -29 then A): **very high**. Three independent anchors
  (0x4390290 finalize, 0x2579D96 loader, 0x259B975 VM backpatch) plus a 256/256 inverse check
  against table B.
* Byte fields 0x03..0x07: **high** (lvmload read order plus the VM's numparams/is_vararg/
  maxstacksize uses).
* int block 0x98..0xCC and 0xC0/0xC8/0xE0: **high** (each value is read at the position
  lvmload.cpp reads it).
* 0x28, 0x38, 0x58, 0x60, 0x68, 0x80, 0xD0, 0xD8: not written by the loader, left as
  `luaF_newproto` initialised them. Field names deliberately not assigned.

## How this was derived (for re-checking)

* `mcp__ida__execute_python` against `host-52320-flat.pe`, `idaapi.get_imagebase() == 0x7FF658180000`.
* Hex-Rays decompile of 0x25781D0 (140 KB of pseudocode), 0x2586E60, 0x2576AF0, 0x2577570,
  0x254D090, 0x4390290.
* Full disassembly of 0x25781D0 and 0x259B710 scanned for the store/load patterns quoted above.
* `ida_bytes.get_byte` dumps of 0x72C97B0 and 0x72C98B0 (both 256-byte permutations), then
  numeric check that `B[A[(uint8_t)(-29*op)]] == op` for all op.
* Cross-reference against `module/Dependencies/Luau2/VM/src/lvmload.cpp`,
  `lvmexecute.cpp`, `ldo.cpp`, `Common/include/Luau/Bytecode.h`,
  `Common/include/Luau/BytecodeUtils.h`.
