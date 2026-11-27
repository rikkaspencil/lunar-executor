# Engine opcode map: version-2c6fd5e09aaf4cfa

Offline reconstruction from out/dump/host-52320.pe (flat image, file offset == RVA) in IDA.
IDA image base 0x7FF658180000, so live address = base + RVA. No live client was touched.

Related documents: docs/REAL-EXECUTION-PATH.md, docs/IDA-VERIFY.md,
docs/EXECUTOR-LUAU-INTEGRATION.md, docs/OFFSETS.md.

## 0. Bottom line

The interpreter dispatches on a stored opcode byte, not on the compiler's opcode number:

    slot    = D[stored - 10]                 // D at RVA 0x25A85C0, 245 bytes, 94 = invalid
    handler = jpt[slot]                      // jpt at RVA 0x25A8444, 95 entries, RVA-relative
    stored  = T[(canonical * 227) & 0xFF]    // T at RVA 0x72C97B0
    canonical = T2[stored]                   // T2 at RVA 0x72C98B0, inverse of the composition

The slot is an internal dense index, not the canonical opcode. For the ops the print chunk
needs:

| op | canonical | stored byte | slot | handler RVA |
| --- | --- | --- | --- | --- |
| PREPVARARGS | 65 | 62 (0x3E) | 12 | 0x25A642E |
| GETIMPORT | 12 | 121 (0x79) | 39 | 0x259C38B |
| LOADK | 5 | 246 (0xF6) | 90 | 0x259C039 |
| CALL | 21 | 192 (0xC0) | 68 | 0x259DBBD |
| RETURN | 22 | 194 (0xC2) | 69 | 0x259EC5C |

So for print('MINI_BOOT_OK') the encoder must emit, in instruction order, the bytes
62, 121, 246, 192, 194 (PREPVARARGS, GETIMPORT, LOADK, CALL, RETURN), with one AUX word after
GETIMPORT.

The four numbers in the task statement, 124, 11, 244, 29, are not canonical opcodes and not
valid stored bytes. Section 6 shows the arithmetic that produces them and why a chunk carrying
them fails.

## 1. Dispatcher

Engine entry Luau_Execute at RVA 0x258E0C0 is a 15-byte stub: jmp sub_7FF65A71B710. The real
interpreter is 0x259B710 to 0x25A8440. Its dispatch block:

    259B850  lea     r9, __ImageBase
    259B860  movzx   eax, byte ptr [r15]        ; r15 = pc, r13 = L->base, r14 = Proto->k
    259B870  add     rax, -10
    259B874  cmp     rax, 0F4h                  ; unsigned: stored must be 10..254
    259B87A  ja      def_7FF65A71B894           ; slot 94, int 29h
    259B880  movzx   eax, ds:byte_7FF65A7285C0[r9+rax]   ; slot = D[stored-10]
    259B889  mov     ecx, ds:jpt_7FF65A71B894[r9+rax*4]  ; 4-byte RVA of the handler
    259B891  add     rcx, r9
    259B894  jmp     rcx

Confirmed from the dump:

- D (RVA 0x25A85C0) is 245 bytes, values 0..94, with 94 marking an invalid stored byte.
- jpt (RVA 0x25A8444) is 95 entries, 0x17C bytes, ending exactly where D starts at 0x25A85C0.
  Entry k is a signed 4-byte RVA relative to the image base.
- Slot 94 is the default at 0x25A7D6B: mov ecx, 25h; int 29h. On Windows this is
  __fastfail(RtlFailFast) and terminates the process.
- IDA labels handlers case 10 .. case 254 because it modeled the cmp rax,0F4h range check as a
  245-way switch on the raw byte. That is wrong. The real index is the byte-table output,
  0..94. Entries above 94 are padding or unrelated bytes and are never reached.

The other large function at 0x258E8D0 is a second, older copy of the interpreter. It reads T at
the same sites but does not use the 0x25A8444 / 0x25A85C0 tables. The engine entry paths use
0x259B710, so this document maps that one.

## 2. Three number spaces

Three different numbers describe the same instruction. They must not be conflated:

1. canonical (0..93): the Luau opcode enum value emitted by the compiler. Our trees are
   aligned with the client on the shared prefix. Luau2 has LOP__COUNT = 90 (0..89); iso/Luau
   has 91 entries (0..90); the client has 94 (0..93).
2. stored: the byte written into the instruction word, T[(canonical*227) & 0xFF].
3. slot: the jump-table index, D[stored-10]. Dense 0..93 plus 94 = default.

Invariants verified against the dump (exact, no mismatches):

- T2[T[(c*227) & 0xFF]] == c for all c in 0..93.
- For every canonical c, D[T[(c*227)&0xFF] - 10] is a valid slot, with one exception:
  canonical 70 (LOP_CAPTURE) encodes to stored 65 and D[55] = 94. CAPTURE is a compile-time
  pseudo-op and must never appear in final bytecode.
- The canonical to slot map is injective: 94 canonical values cover 94 slots. Slot 55
  (handler 0x25A7BB4) is the one slot with no canonical producer; treat it as reserved.
- Slot 94 (default) is reached only by canonical 70 in this encoding.

Anchor from a real engine chunk: its first stored byte is 0x3E (62). T2[0x3E] = 65 =
PREPVARARGS and T[(65*227)&0xFF] = T[163] = 0x3E. Both directions agree, which pins the
direction of T independently of the rest of this table.

## 3. Slot table (0..94)

Columns: slot, handler RVA, canonical, opcode, stored byte. Canonical 90..93 are client-only
opcodes not named by Luau2; iso/Luau may name 90.

| slot | handler RVA | canonical | opcode | stored |
| --- | --- | --- | --- | --- |
| 0 | 0x25A0400 | 29 | JUMPIFLT | 10 |
| 1 | 0x25A689C | 66 | LOADKX | 12 |
| 2 | 0x259EDE8 | 26 | JUMPIFNOT | 13 |
| 3 | 0x25A1CE1 | 45 | AND | 18 |
| 4 | 0x259CE76 | 14 | SETTABLE | 21 |
| 5 | 0x25A3F0A | 76 | FORGPREP | 25 |
| 6 | 0x25A5917 | 61 | FORGPREP_NEXT | 27 |
| 7 | 0x25A15C5 | 39 | ADDK | 30 |
| 8 | 0x25A6C4F | 74 | FASTCALL2 | 32 |
| 9 | 0x259BFA1 | 2 | LOADNIL | 41 |
| 10 | 0x259F346 | 30 | JUMPIFNOTEQ | 51 |
| 11 | 0x25A5A09 | 63 | GETVARARGS | 54 |
| 12 | 0x25A642E | 65 | PREPVARARGS | 62 |
| 13 | 0x25A327D | 53 | NEWTABLE | 66 |
| 14 | 0x25A2C0A | 51 | MINUS | 69 |
| 15 | 0x25A6FFF | 89 | NEWCLASS | 70 |
| 16 | 0x25A6FA9 | 88 | CMPPROTO | 71 |
| 17 | 0x25A2BA9 | 50 | NOT | 77 |
| 18 | 0x259C1FF | 9 | GETUPVAL | 78 |
| 19 | 0x25A6952 | 68 | FASTCALL | 79 |
| 20 | 0x25A2DB9 | 52 | LENGTH | 82 |
| 21 | 0x259B901 | 83 | GETUDATAKS | 84 |
| 22 | 0x25A55D5 | 58 | FORGLOOP | 85 |
| 23 | 0x259BFC5 | 3 | LOADB | 86 |
| 24 | 0x25A6E62 | 78 | JUMPXEQKB | 88 |
| 25 | 0x25A6F4E | 86 | NEWCLASSMEMBER | 92 |
| 26 | 0x25A07C1 | 32 | JUMPIFNOTLT | 93 |
| 27 | 0x259C2B5 | 11 | CLOSEUPVALS | 96 |
| 28 | 0x259C04C | 6 | MOVE | 100 |
| 29 | 0x259CF5C | 17 | GETTABLEN | 101 |
| 30 | 0x25A6A61 | 71 | SUBRK | 104 |
| 31 | 0x25A16A1 | 41 | MULK | 105 |
| 32 | 0x25A1D43 | 46 | OR | 107 |
| 33 | 0x25A182B | 42 | DIVK | 109 |
| 34 | 0x25A1351 | 81 | IDIV | 110 |
| 35 | 0x25A6E2B | 77 | JUMPXEQKNIL | 111 |
| 36 | 0x259EE3C | 27 | JUMPIFEQ | 114 |
| 37 | 0x25A0EF1 | 35 | MUL | 116 |
| 38 | 0x25A59BD | 62 | NATIVECALL | 119 |
| 39 | 0x259C38B | 12 | GETIMPORT | 121 |
| 40 | 0x25A6D33 | 60 | FASTCALL3 | 125 |
| 41 | 0x259BA88 | 85 | NAMECALLUDATA | 127 |
| 42 | 0x25A6EDE | 80 | JUMPXEQKS | 134 |
| 43 | 0x25A7AB7 | 93 | client-only 93 | 135 |
| 44 | 0x25A3D32 | 56 | FORNPREP | 136 |
| 45 | 0x259C412 | 15 | GETTABLEKS | 137 |
| 46 | 0x259B896 | 1 | BREAK | 138 |
| 47 | 0x25A1DFB | 48 | ORK | 139 |
| 48 | 0x25A19A1 | 82 | IDIVK | 140 |
| 49 | 0x25A6A34 | 69 | COVERAGE | 142 |
| 50 | 0x259CFF6 | 18 | SETTABLEN | 144 |
| 51 | 0x259C247 | 10 | SETUPVAL | 145 |
| 52 | 0x25A14D0 | 37 | MOD | 146 |
| 53 | 0x259F7EF | 28 | JUMPIFLE | 147 |
| 54 | 0x25A68C9 | 67 | JUMPX | 149 |
| 55 | 0x25A7BB4 | - | reserved, no canonical producer | - |
| 56 | 0x25A1E51 | 49 | CONCAT | 163 |
| 57 | 0x25A0BC0 | 33 | ADD | 164 |
| 58 | 0x25A153D | 38 | POW | 165 |
| 59 | 0x25A3E28 | 57 | FORNLOOP | 167 |
| 60 | 0x25A163E | 40 | SUBK | 169 |
| 61 | 0x25A5E71 | 64 | DUPCLOSURE | 175 |
| 62 | 0x25A6E9C | 79 | JUMPXEQKN | 181 |
| 63 | 0x25A7A1F | 92 | client-only 92 | 182 |
| 64 | 0x259C113 | 8 | SETGLOBAL | 183 |
| 65 | 0x25A67FE | 24 | JUMPBACK | 185 |
| 66 | 0x259C07F | 7 | GETGLOBAL | 186 |
| 67 | 0x25A6B8C | 73 | FASTCALL1 | 189 |
| 68 | 0x259DBBD | 21 | CALL | 192 |
| 69 | 0x259EC5C | 22 | RETURN | 194 |
| 70 | 0x259B9AC | 84 | SETUDATAKS | 195 |
| 71 | 0x25A0D70 | 34 | SUB | 198 |
| 72 | 0x25A1DA5 | 47 | ANDK | 203 |
| 73 | 0x25A112B | 36 | DIV | 205 |
| 74 | 0x259CA4D | 16 | SETTABLEKS | 207 |
| 75 | 0x259D54F | 20 | NAMECALL | 208 |
| 76 | 0x25A7953 | 90 | client-only 90 | 211 |
| 77 | 0x25A6ADA | 72 | DIVRK | 213 |
| 78 | 0x25A79DA | 91 | client-only 91 | 218 |
| 79 | 0x259E3E1 | 87 | CALLFB | 221 |
| 80 | 0x25A36F9 | 54 | DUPTABLE | 222 |
| 81 | 0x259C001 | 4 | LOADN | 225 |
| 82 | 0x25A58B5 | 59 | FORGPREP_INEXT | 226 |
| 83 | 0x25A1B53 | 43 | MODK | 228 |
| 84 | 0x259D0CB | 19 | NEWCLOSURE | 229 |
| 85 | 0x25A376B | 55 | SETLIST | 232 |
| 86 | 0x259FE11 | 31 | JUMPIFNOTLE | 236 |
| 87 | 0x259ED94 | 25 | JUMPIF | 242 |
| 88 | 0x25A6CC1 | 75 | FASTCALL2K | 243 |
| 89 | 0x259EE2E | 0 | NOP | 244 |
| 90 | 0x259C039 | 5 | LOADK | 246 |
| 91 | 0x25A1BD4 | 44 | POWK | 250 |
| 92 | 0x259ED7D | 23 | JUMP | 252 |
| 93 | 0x259CDCD | 13 | GETTABLE | 254 |
| 94 | 0x25A7D6B | 70 | CAPTURE (never valid) | 65 |

## 4. Semantics of the ops the chunk needs

Register conventions: r13 = L->base (TValue array, 16 bytes per slot), r14 = Proto->k
(constants, 16 bytes per TValue), r15 = pc, r12 = L, rsi = &L->ci. Instruction word: opcode in
bits 0..7, A in 8..15, B/C or D above.

### 4.1 LOADK, canonical 5, stored 246, slot 90, handler 0x259C039

    259C039  movsxd  rax, dword ptr [r15]
    259C03C  add     r15, 4
    259C040  mov     rdx, rax
    259C043  sar     rdx, 10h                  ; D = signed constant index
    259C047  jmp     loc_7FF65A7268A7         ; 0x25A68A7

At 0x25A68A7 the shared tail does:

    25A68A7  add     rdx, rdx
    25A68AA  shr     rax, 8
    25A68AE  movzx   ecx, al                   ; A
    25A68B1  add     rcx, rcx
    25A68B9  movups  xmm0, xmmword ptr [r14+rdx*8]    ; k[D], 16 bytes
    25A68BE  movups  xmmword ptr [r13+rcx*8+0], xmm0  ; R[A]

Semantics: R[A] = k[D], one 32-bit word, no AUX. This is the op the print chunk uses for the
string literal. Confidence: high (structure, constant table at Proto+0x70, 16-byte copy).

### 4.2 LOADKX, canonical 66, stored 12, slot 1, handler 0x25A689C

Two words. mov eax,[r15]; mov edx,[r15+4]; add r15,8, then the same 16-byte copy from
r14 + (aux*16) into R[A]. Used only when the constant index does not fit in 16 bits.
Confidence: high. Do not confuse with LOADK: stored bytes differ (12 vs 246) and the word
count differs.

### 4.3 GETGLOBAL, canonical 7, stored 186, slot 66, handler 0x259C07F

    259C07F  mov     ecx, [r15]                ; header
    259C084  mov     r8d, [r15+4]              ; AUX = constant index of the name string
    259C088  add     r15, 8                    ; two words
    259C099  shr     ecx, 18h                  ; C = predicted hash slot
    259C09C  mov     rdx, [r11+10h]            ; cl->env (global table)
    259C0B3  movzx   eax, byte ptr [rdx+7]     ; env->nodemask8
    259C0B7  and     eax, ecx                  ; slot & nodemask
    259C0BF  add     rcx, [rdx+28h]            ; env->node
    259C0C6  mov     eax, [rcx+1Ch]            ; node key tag
    259C0C9  and     eax, 0Fh
    259C0CC  cmp     al, 5                     ; LUA_TSTRING
    259C0D0  mov     rax, [r8]                 ; string pointer from k[AUX]
    259C0D3  cmp     [rcx+10h], rax            ; key pointer compare
    259C0DF  movups  xmm0, xmmword ptr [rcx]   ; value
    259C0E2  movups  xmmword ptr [r9], xmm0

Semantics: fast-path global read keyed by a constant string, two words (header + AUX). The slow
path calls the table lookup helper and patches C in place. Confidence: high.

### 4.4 GETIMPORT, canonical 12, stored 121, slot 39, handler 0x259C38B

    259C38B  movsxd  rcx, dword ptr [r15]
    259C399  mov     rdx, rcx
    259C39C  sar     rdx, 10h                  ; D = constant index
    259C3AE  cmp     dword ptr [r14+rdx*8+0Ch], 0   ; k[D].tt == nil ?
    259C3B4  jz      short slow
    259C3B6  mov     rax, [r11+10h]
    259C3BA  cmp     byte ptr [rax+6], 0       ; env->safeenv
    259C3C0  movups  xmm0, xmmword ptr [r14+rdx*8]
    259C3C5  add     r15, 8                    ; two words
    259C3CE  movups  xmmword ptr [r9], xmm0    ; R[A] = k[D]
    259C3D7  slow: mov ecx,[r15+4]             ; AUX = import path id
    259C3FE  call    sub_7FF65A6F6BF0          ; resolve import chain

Semantics: imported global read. Two words (header + AUX). Fast path copies the cached import
value out of k[D]; slow path resolves the 3-part import path from AUX. Confidence: high.

### 4.5 CALL, canonical 21, stored 192, slot 68, handler 0x259DBBD

    259DBBD  mov     rax, [r12+68h]            ; L->userdata
    259DBC2  mov     rax, [rax+688h]           ; interrupt hook
    259DBCE  mov     rcx, [rsi]                ; ci
    259DBD8  mov     [rcx+20h], r15            ; ci->savedpc = pc
    259DBFE  mov     r14d, [r15]               ; header
    259DC05  mov     rdi, [r12+80h]            ; L->top
    259DC1E  shr     r14d, 18h                 ; C
    259DC25  dec     r14d                       ; nresults = C-1
    259DC53  cmp     dword ptr [rbx+0Ch], 7     ; ra[0].tt == LUA_TFUNCTION
    259DC57  jz      short 0x259DC74
    259DC66  call    sub_7FF65A6F1150          ; luaV_tryfuncTM (__call)
    259DC74  mov     rax, [r12+58h]            ; L->ci
    259DC79  mov     rsi, [rbx]                ; closure
    259DC81  mov     [rax+20h], r15            ; ci->savedpc = pc

Then it allocates the child frame (stack growth / realloc path from 0x259DC85), sets ci->func,
ci->base, ci->top, ci->nresults, and branches on closure->isC (cmp byte ptr [rsi+6],0 at
0x259DF19). For a C closure such as print it calls the function pointer and copies results
back into R[A]; for a Lua closure it switches pc/base/k to the callee and continues the
dispatch loop. Confidence: high for the frame setup and the function-tag check; medium-high for
the exact C-branch register flow (the branch body was not fully transcribed).

### 4.6 RETURN, canonical 22, stored 194, slot 69, handler 0x259EC5C

    259EC9D  mov     ecx, [r15]
    259ECA2  mov     rdi, [rsi]                ; ci
    259ECB1  mov     rdx, [rdi+8]              ; ci->func
    259ECB5  lea     r11, [rdi-30h]            ; previous ci (CallInfo is 48 bytes)
    259ECBF  movzx   eax, cl                   ; B
    259ECC2  test    cl, cl
    259ECC6  mov     r10, [r12+80h]            ; B==0: L->top
    259ECDB  mov     ebx, [rdi+28h]            ; ci->nresults
    ...
    259ED20  mov     [rsi], r11                ; L->ci = ci->previous
    259ED23  mov     r13, [r11+10h]            ; new base
    259ED2C  mov     [r12+78h], r13            ; L->base
    259ED3A  mov     [r12+80h], rdx            ; L->top
    259ED42  test    byte ptr [rdi+2Ch], 1     ; ci->flags & LUA_CALLINFO_RETURN

Semantics: copies B-1 results from R[A] to ci->func, nils the remaining nresults, pops the
frame by writing L->ci, restores L->base and L->top, and exits the interpreter if the return
flag is set. Confidence: high.

### 4.7 PREPVARARGS, canonical 65, stored 62, slot 12, handler 0x25A642E

    25A642E  mov     eax, [r15]
    25A6431  add     r15, 4
    25A643A  shr     eax, 8
    25A643D  movzx   ecx, al                   ; A = numparams
    25A6440  mov     rax, [rsi]                ; ci
    25A644C  mov     [rax+20h], r15            ; ci->savedpc = pc
    25A6450  movzx   edx, byte ptr [r11+3]     ; cl->stacksize
    25A6455  mov     rax, [r12+60h]            ; L->stack_last
    25A645A  add     edx, ecx                  ; stacksize + numparams
    25A645C  sub     rax, [r12+80h]            ; space left
    25A6469  cmp     rax, rcx
    25A646C  jg      grow
    ...
    25A64A0  mov     rbx, [r12+70h]            ; L->stack

Then it grows the stack if needed, copies the fixed arguments from the incoming frame to the
final base, and rewires ci->base, ci->top, L->base, L->top. The main chunk of a script is
vararg (Compiler.cpp line 5320 passes vararg=true), so PREPVARARGS is the first instruction of
the compiled print chunk. Confidence: high.

### 4.8 LOADN, LOADNIL, MOVE

- LOADN, canonical 4, stored 225, slot 81, handler 0x259C001:
  sar edx,10h; cvtdq2pd; movsd [r13+rcx*8]; mov dword [r13+rcx*8+0Ch],3.
  Writes the signed 16-bit D as a double, tag 3 (number). One word. High.
- LOADNIL, canonical 2, stored 41, slot 9, handler 0x259BFA1:
  mov dword ptr [r13+rax*8+0Ch], 0. Writes tag 0 (nil) to R[A]. One word. High.
- MOVE, canonical 6, stored 100, slot 28, handler 0x259C04C:
  16-byte movups from r13+B*16 to r13+A*16. One word. High.

### 4.9 Default, slot 94, handler 0x25A7D6B

    25A7D6B  mov     ecx, 25h
    25A7D70  int     29h        ; __fastfail, process terminates

Any stored byte below 10, above 254, or mapping to D[..] = 94 lands here.

## 5. Byte mapping the encoder must emit

The encoder is a single lookup: stored = T[(canonical * 227) & 0xFF], emitted through
Luau::BytecodeEncoder::encode, advancing by getOpLength(op) so AUX words are skipped. It must
not use the stride-1 inverse of T (the current kOpcodeEncodeByCanonical) and must not use
T[canonical]. Both produce invalid stored bytes for most opcodes.

| semantic | canonical | stored = T[(c*227)&255] | slot | handler |
| --- | --- | --- | --- | --- |
| PREPVARARGS | 65 | 62 (0x3E) | 12 | 0x25A642E |
| GETGLOBAL (if emitted) | 7 | 186 (0xBA) | 66 | 0x259C07F |
| GETIMPORT | 12 | 121 (0x79) | 39 | 0x259C38B |
| LOADK | 5 | 246 (0xF6) | 90 | 0x259C039 |
| CALL | 21 | 192 (0xC0) | 68 | 0x259DBBD |
| RETURN | 22 | 194 (0xC2) | 69 | 0x259EC5C |
| LOADN | 4 | 225 (0xE1) | 81 | 0x259C001 |
| LOADNIL | 2 | 41 (0x29) | 9 | 0x259BFA1 |
| MOVE | 6 | 100 (0x64) | 28 | 0x259C04C |

print('MINI_BOOT_OK') with optimizationLevel = 1 and mutableGlobals not containing print
compiles to GETIMPORT for print (canImport is true for an unwritten global):

    word 0: PREPVARARGS  A=0            -> 0x0000003E
    word 1: GETIMPORT    A=0, D=import  -> 0x00DD0079   (DD = 16-bit import constant index)
    word 2: AUX          import id      -> 0x........
    word 3: LOADK        A=1, D=kidx    -> 0x000101F6   (if kidx = 1)
    word 4: CALL         A=0, B=2, C=1  -> 0x010200C0
    word 5: RETURN       A=0, B=1       -> 0x000100C2

Opcode bytes in order: 62, 121, 246, 192, 194. If a build path drops the vararg prologue, the
remaining four are 121, 246, 192, 194.

## 6. Why 124, 11, 244, 29 cannot be the chunk's opcodes

Canonical opcodes are 0..93. 124 and 244 are outside that range, so the four numbers cannot be
compiler output. They are also not a valid stored byte set. Both readings fail:

Read as canonical:

| number | stored = inv[number] | D[stored-10] | verdict |
| --- | --- | --- | --- |
| 124 | 65 | D[55] = 94 | invalid, default int 29h |
| 11 | 12 | D[2] = 1 | valid, but T2[12] = 66 = LOADKX |
| 244 | 0 | out of range | invalid |
| 29 | 5 | out of range | invalid |

Read as stored:

| number | D[number-10] | verdict |
| --- | --- | --- |
| 124 | D[114] = 94 | invalid |
| 11 | D[1] = 94 | invalid |
| 244 | D[234] = 89 | valid, handler 0x259EE2E = NOP |
| 29 | D[19] = 94 | invalid |

Both readings give exactly one dispatch-valid word out of four, which matches the observed
"1 of 4 words dispatch-valid" symptom, and in both the surviving word is the wrong semantic
(LOADKX or NOP). This is the int 29h failure: the stream never reaches print.

The numbers are also the closed pair 124 = T[65], 11 = T[12], 244 = T[0], 29 = T[5], which is
what reading the inverse-encoded bytes 65, 12, 0, 5 through T produces. That is a
decode-direction artifact, not an opcode set.

## 7. How to verify

### 7.1 Offline, exact (no client)

1. Read T = image[0x72C97B0 .. +256], T2 = image[0x72C98B0 .. +256],
   D = image[0x25A85C0 .. +245], J = image[0x25A8444 .. +380].
2. For each instruction word w, let s = w & 0xFF. Assert 10 <= s <= 254 and D[s-10] != 94.
   Assert T2[s] == expected_canonical. Assert J[D[s-10]] + imagebase == expected_handler.
3. Round trip: T2[T[(c*227) & 0xFF]] == c for every canonical in the chunk.
4. For the print chunk assert the five bytes are exactly 62, 121, 246, 192, 194 and that their
   slots are 12, 39, 90, 68, 69.
5. Negative test: assert canonical 70 never appears (T[(70*227)&255] = 65 and D[55] = 94).

These checks are deterministic. They were run against the dump while writing this document:
94 of 94 canonicals round trip, one canonical (70) is invalid by design, one slot (55) has no
producer.

### 7.2 Live, when a client run is allowed

Set one-shot breakpoints (or a RIP log) at the five handler RVAs, then run the engine loader
path from docs/REAL-EXECUTION-PATH.md section 6.

Correct dispatch, in order:

1. 0x25A642E (PREPVARARGS) with A=0, then pc advances by 4.
2. 0x259C38B (GETIMPORT), fast path if k[D] is already resolved, pc advances by 8.
3. 0x259C039 (LOADK) with D pointing at the string constant, pc advances by 4.
4. 0x259DBBD (CALL) with R[A] holding the print closure, reaching the C branch and calling
   the print builtin. Visible side effect: the MINI_BOOT_OK line in the client log (or F9
   console).
5. 0x259EC5C (RETURN) writing L->ci, L->base, L->top.

Wrong dispatch signature: RIP lands at 0x25A7D6B, ecx = 0x25, the next instruction is int 29h,
and the process dies with a fast-fail exception before any print. If RIP lands in some other
handler, read T2[stored] and D[stored-10] to identify which opcode was actually selected; the
pair (canonical, slot) tells you which byte was written by mistake.

Also assert, before the run, that the first word of the emitted chunk is 0x3E. A real engine
chunk starts with that byte and T2[0x3E] = 65 = PREPVARARGS; a chunk starting with 0x41 or 0xC3
is using one of the two wrong encoder branches.

## 8. Confidence and open items

High confidence:

- Dispatcher shape, valid stored byte set, slot 94 = int 29h, 95-entry jump table.
- stored = T[(canonical*227)&0xFF], canonical = T2[stored], slot = D[stored-10].
- Slot table values (exact arithmetic, plus the real-chunk anchor 0x3E to 65).
- LOADK, LOADKX, LOADN, LOADNIL, MOVE, GETGLOBAL, GETIMPORT, CALL frame setup, RETURN,
  PREPVARARGS handler identities.

Medium confidence:

- CALL's C-closure branch register flow after 0x259DF19 (frame setup and function-tag check
  are certain; the exact result-copy sequence was not fully transcribed).
- Semantics of the unexamined arithmetic, table, loop, fastcall and Roblox-specific handlers
  (GETUDATAKS, NAMECALLUDATA, CALLFB, CMPPROTO, NEWCLASS, NEWCLASSMEMBER). Their identity comes
  from the canonical table; only a subset was disassembled.

Low confidence / open:

- Canonical 90..93 are client-only opcodes not named by Luau2. 90 may be NEWCLASS in iso/Luau.
  Do not emit them from our tree.
- Slot 55 (0x25A7BB4) has no canonical producer. Treat it as reserved and never target it.
- This map is for the dispatcher at 0x259B710, reached from Luau_Execute 0x258E0C0. The second
  copy at 0x258E8D0 reads the same encoder table but uses different dispatch tables and was not
  mapped here.

## 9. Reproduce

Run inside IDA with the flat image host-52320-flat.pe open:

    import ida_bytes, idaapi
    base = idaapi.get_imagebase()
    T  = base + 0x72C97B0
    T2 = base + 0x72C98B0
    D  = base + 0x25A85C0
    J  = base + 0x25A8444
    t  = [ida_bytes.get_byte(T+i)  for i in range(256)]
    t2 = [ida_bytes.get_byte(T2+i) for i in range(256)]
    d  = [ida_bytes.get_byte(D+i)  for i in range(245)]
    for c in (65, 12, 5, 21, 22):
        s = t[(c*227) & 0xFF]
        slot = d[s-10]
        print(c, s, slot, hex(ida_bytes.get_dword(J+slot*4) + base))

Expected: 65 62 12, 12 121 39, 5 246 90, 21 192 68, 22 194 69.
