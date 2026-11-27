# Capability resolution for loader-built closures

Status: offline static analysis only. No live client was touched.
Input image: `<home>\AppData\Local\Temp\executor-dump\host-52320.pe`
(154,566,656 bytes, flat image, file offset == RVA, base 0x7FF658180000,
sha256 F18B5725F87D706578C0053EFC15C51583B5892FC6E4AC495267ECB6592CC0F6).
IDA session: `host-52320-flat.pe` (reconstructed section table, identical code/data).
All addresses below are RVAs unless they are written as absolute VAs.

## 1. Executive summary

The property write wall is the Instance `__newindex` handler at RVA **0x410F5E0**.
For every write it allocates a fresh 0x38 byte CapabilitySet and computes the
current thread capabilities with **0x4120150(L)**. That resolver returns:

```
caps = [ [L+0x48] + 0x48 ] & [ Proto+0x28 provider ]
```

The per-chunk half comes from **Proto+0x28**, a p-f encoded pointer to a 64 bit
mask (stored = pointer - field, decoded as field + stored). The loader leaves Proto+0x28 at its null encoding. When it is null the
resolver substitutes the global default at absolute **0x7FF660E5D0E8**
(RVA 0x8CDD0E8), and that qword is **0**. Therefore the computed mask is 0,
the class requirement for Part (Basic, bit 20, 0x100000) is missing, and the
handler throws the exact observed message.

The thread userdata writes cannot fix this on their own. The resolver never
reads `L->userdata` at `lua_State+0x38`; it reads the pointer at
`lua_State+0x48` and the Proto provider. The CapabilitySet that the checker
sees is not the thread object either, it is a temporary allocated per access.

Minimal fix: after the loader pushes the closure, write a p-f encoded pointer
to a module-lifetime MaxCapabilities qword into `Proto+0x28` for the root
Proto (and its children). If the base mask read from `[L+0x48]+0x48` lacks
Basic, set that qword to MaxCapabilities too.

## 2. The property-write guard

### 2.1 Call path

```
Lua SETTABLEKS / __newindex
  -> engine C function 0x410F5E0   (Instance __newindex; the literal "__newindex"
                                    is referenced by this function)
  -> class capability check against ClassDescriptor+0x190
  -> throw at 0x410FCCB / formatter 0x1C312C0
```

0x410F5E0 fetches the Instance from the userdata payload. The class check runs
before the property name is resolved, which is why the message names the class
Part and not the property Transparency. The code is:

```asm
410f724  mov     r13, [r14]              ; r13 = Instance object
410f727  mov     r11, [r13+18h]          ; r11 = Instance->ClassDescriptor
410f72b  mov     rsi, [r11+190h]         ; rsi = descriptor->required capabilities
410f732  test    rsi, rsi
410f735  jnz     short loc_7FF65C28F749
...
410f749  mov     r11, [r11+8]            ; r11 = descriptor->class name ("Part")
410f757  mov     r10, [rax+28h]          ; r10 = capability-set initial mask
410f75b  test    rdi, rdi                ; rdi = lua_State L
410f75e  jz      short loc_7FF65C28F77C
410f760  mov     rcx, rdi
410f763  call    sub_7FF65C2A0150        ; caps = resolve_current_caps(L)
410f768  mov     rcx, rax
410f76b  and     rcx, 0FFFFFFFFFFFFFF00h
410f772  and     rax, r10
410f775  movzx   r10d, al
410f779  or      r10, rcx
410f77c  mov     [r15+28h], r10          ; set->caps
410f780  mov     qword ptr [r15+30h], 0  ; clear lazy resolver
410f788  xor     r8d, r8d
410f78b  mov     rax, rsi
410f78e  and     rax, r10
410f791  cmp     rax, rsi
410f794  jnz     loc_7FF65C28FCCB        ; missing capability -> throw
```

The throw site:

```asm
410fccb  not     r10                     ; r10 = ~caps
410fcce  and     r10, rsi                ; missing = required & ~caps
410fcd1  xor     r9d, r9d
410fcd4  mov     r8, r11                 ; class name, e.g. "Part"
410fcd7  lea     rdx, aAccess            ; "access"
410fcde  mov     rcx, r10
410fce1  call    sub_7FF659DB12C0        ; capability error formatter
```

Formatter 0x1C312C0 builds `The current thread cannot {} '{}' ({} {})`
(string at RVA 0x7282030), with `access` (0x7195200) and `lacking capability`
(0x7282060). This is byte for byte the observed message.

### 2.2 What this guard is not

The known checker 0x77C790 is a sibling mechanism:

```c
caps = obj[5];                  // +0x28
if (obj[6]) caps = obj[6](caps, obj[3]);   // +0x30 lazy fn, +0x18 arg
if ((required & caps) != required)
    formatter(required & ~caps, name, ...);
```

It is used by reflection/callback guards such as 0x1C3D1E0, 0x40F50E0,
0x40FCE00 and others. It is not on the Instance `__newindex` path. The
`__newindex` handler performs the same comparison inline at 0x410F78B and
calls the formatter directly at 0x410FCE1. The earlier hunt through
0x1C3D1E0 was therefore looking at the wrong guard for this specific write.

After the class check passes, 0x410F5E0 calls the property write callback
(0x411A3E0, which calls 0x410BAA0). That second stage uses the same
CapabilitySet object and checks PropertyDescriptor+0x38 and +0x18. Both stages
consume the caps produced by 0x4120150.

## 3. The CapabilitySet object

### 3.1 Allocation and lifetime

The object is allocated per check, not cached:

```asm
410f703  mov     edx, 1
410f706  mov     rcx, cs:7FF66062ED78h   ; global pool descriptor pointer
410f70d  call    sub_7FF65818C700        ; pool allocate, C++ ctor runs
410f712  mov     r15, rax
410f715  lea     r8, sub_7FF65C2A01A0
410f71c  mov     [rax+30h], r8           ; lazy compute fn
410f720  mov     [rax+18h], rdi          ; arg = lua_State L
```

The global at 0x84AED78 holds 0x89D9270, a pool descriptor registered by
0x591620:

```c
MEMORY[0x7FF660B59280] = 0;
MEMORY[0x7FF660B59288] = sub_7FF659D89A40;
MEMORY[0x7FF660B59270] = 0;
sub_7FF65818C6F0(0x7FF660B59270, sub_7FF659DAFB60, 56);  // size 0x38
MEMORY[0x7FF66062ED78] = 0x7FF660B59270;
```

The constructor 0x1C2FB60 initializes the object, including:

```c
*(uint64_t *)(a1 + 40) = 0x803FFFFFFFFFFF00;  // +0x28 initial capability mask
```

0x803FFFFFFFFFFF00 has bits 8..61 and 63 set (bit 62 clear), low byte zero.
It includes Basic (0x100000) and Players (0x400000000). The low byte is
irrelevant for the guard because 0x410F76B clears bits 0..7 anyway.

### 3.2 Field layout of the temporary set

| Offset | Field | Meaning |
| --- | --- | --- |
| +0x00 | (16 bytes) | allocator/GC bookkeeping, not used by the checker |
| +0x18 | arg | lua_State pointer passed to the lazy resolver |
| +0x28 | caps | 64 bit mask, initial 0x803FFFFFFFFFFF00, then overwritten |
| +0x30 | lazy fn | 0x41201A0, or zero after the first resolve |

0x41201A0 is the wrapper used by other guards:

```c
if (L == 0) return initial;
caps = resolve_0x4120150(L);
return (caps & ~0xFF) | ((initial & caps) & 0xFF);
```

The `__newindex` handler inlines the same idea and calls 0x4120150 directly.

## 4. How capabilities are resolved for a running closure

### 4.1 Resolver 0x4120150

```asm
4120150  mov     rax, [rcx+48h]          ; security context object
4120154  mov     r8,  [rcx+20h]          ; L->base_ci
4120158  mov     r9,  [rax+48h]          ; base capability mask
412015c  mov     rax, [rcx+58h]          ; L->ci
4120160  cmp     rax, r8
4120163  jbe     loc_7FF65C2A019A
4120165  mov     rcx, [rax+8]            ; ci->func, TValue*
4120169  cmp     dword ptr [rcx+0Ch], 7  ; tt == LUA_TFUNCTION
412016d  jnz     short loc_7FF65C2A0178
412016f  mov     rdx, [rcx]              ; closure
4120172  cmp     byte ptr [rdx+6], 0     ; Closure::isC == 0 (Lua closure)
4120176  jz      short loc_7FF65C2A017E
4120178  sub     rax, 30h                ; next CallInfo
412017c  jmp     short loc_7FF65C2A0160
412017e  mov     rdx, [rdx+18h]          ; closure->l.p (Proto*)
4120182  lea     rcx, cs:7FF660E5D0E8h   ; global default provider
4120189  add     rdx, 28h                ; &Proto->capability_provider
412018d  mov     r8, [rdx]               ; stored encoded pointer
4120190  add     r8, rdx                 ; decode: field + stored
4120193  cmovnz  rcx, r8                 ; non-null provider wins
4120197  and     r9, [rcx]               ; caps = base & *provider
412019a  mov     rax, r9
412019d  retn
```

Algorithm:

1. `base = *(uint64_t *)(*(uint64_t *)(L + 0x48) + 0x48)`.
   This is the thread or script security context base mask.
2. Walk CallInfo frames from `L->ci` (L+0x58) down to `L->base_ci` (L+0x20)
   in 0x30 byte steps. Take the innermost frame whose `ci->func` is a TValue
   with `tt == 7` and whose Closure byte +6 (`isC`) is 0.
3. `proto = closure + 0x18`, then `provider = (proto + 0x28) + *(uint64_t *)(proto + 0x28)`.
4. If `provider == 0`, use the global default 0x7FF660E5D0E8.
5. Return `base & *(uint64_t *)provider`.

If no Lua closure frame is found, the function returns `base` unchanged.

### 4.2 The default provider is zero

The default pointer is an absolute address in the live image:

```
VA  0x7FF660E5D0E8  ->  RVA 0x8CDD0E8
file bytes at 0x8CDD0E8: 00 00 00 00 00 00 00 00 00 0A AF 5C F6 7F 00 00
qword [0x8CDD0E8] = 0x0000000000000000
```

The dump tool writes live memory at offset VA for every section, and this RVA is
inside the section at VA 0x80D8000 (VirtualSize 0xD85A20, so it covers
0x80D8000..0x8E5DA20). The value is therefore the live value, not a file gap.

Consequence: any Proto whose +0x28 is null contributes **zero** capabilities.
This is why a loader-built closure fails even for Basic.

### 4.3 The class check

`required = ClassDescriptor+0x190`, `name = ClassDescriptor+0x8`.
For a Part instance the descriptor requires at least Basic. The formatter maps
0x100000 to the string `Basic` in 0x1C2FD70:

```c
if ((a1 & 0x100000) != 0) return aBasic;
```

That mapping is how the observed message names Basic instead of a hex mask.

## 5. Ownership and exact offsets

The per-chunk capability provider is owned by **Proto**, not by the thread,
Closure, script instance or ScriptContext. The temporary CapabilitySet is owned
by the current access call. The thread contributes a base mask through the
object referenced by `lua_State+0x48`.

| Object | Offset | Field | Evidence |
| --- | --- | --- | --- |
| Proto | +0x28 | capability provider pointer, p-f encoded (stored = ptr - field, decode = field + stored) | 0x4120150 reads field + stored; 0x2586E60 writes null; 0x4390390 copies it |
| Proto | +0x50 | child Proto array, f+p encoded (stored = field + ptr, decode = stored - field) | 0x2587716 / PROTO-LAYOUT.md |
| Proto | +0xBC | sizep (child count, int32) | PROTO-LAYOUT.md |
| Proto | +0x20 | codeentry | loader 0x2579DFE |
| Proto | +0x78 | code | loader |
| Proto | +0xAC | sizecode in 32 bit words | loader |
| Closure | +0x18 | Proto* | 0x412017E, module SetupFrame |
| Closure | byte +6 | isC (0 = Lua closure) | 0x4120172 |
| lua_State | +0x20 | base_ci | 0x4120154 |
| lua_State | +0x48 | security context pointer | 0x4120150 |
| lua_State | +0x58 | ci | 0x412015C |
| lua_State | +0x68 | global_State | verified ABI |
| CallInfo | +0x08 | ci->func, TValue* | 0x4120165 |
| ClassDescriptor | +0x08 | class name object | 0x410F749 |
| ClassDescriptor | +0x190 | required capability mask (u64) | 0x410F72B |
| CapabilitySet | +0x18 | resolver argument (lua_State*) | 0x410F720 |
| CapabilitySet | +0x28 | capability mask (u64) | 0x410F77C |
| CapabilitySet | +0x30 | lazy resolver fn | 0x410F71C |

Because the observed run reached the guard and threw instead of faulting at
0x4120158, `[L+0x48]` is non-null on the engine thread. The resolver does not
null-check it.

The base mask at `[[L+0x48]+0x48]` is the only thread-side input. The exact
C++ class name of the object at `L+0x48` is not proven by this pass (medium
confidence), but its role is proven: the resolver dereferences it and reads a
64 bit mask at +0x48. It may or may not be the same allocation as
`L->userdata` at +0x38. If the engine aliases the extra space there, then
+0x48 of that object is the engine's base capability mask, not the identity
field described by the module header.

## 6. What the loader does with Proto+0x28

### 6.1 Allocation

`luaF_newproto` at RVA 0x2586E60 allocates a 0x130 byte block and returns
`block + 0x40` as the Proto. Its null initialization includes:

```asm
2587064  lea     rax, [rbx+28h]
2587068  neg     rax
258706f  mov     [rbx+28h], rax        ; stored = -(Proto+0x28)
```

Decode is `field + stored`, so this is the null pointer encoding for the
scheme used at +0x28. 0x2586EE3 and 0x2586F5D are unrelated temporary slots in the same
allocator, not the Proto field.

### 6.2 Deserializer

The bytecode loader at 0x25781D0 creates the Proto through luaF_newproto
(call at 0x25798EF) and never writes +0x28. The only Proto pointer field it
finalizes after the opcode remap is codeentry:

```asm
2579dfb  mov     r8, rdx              ; r8 = p->code
2579dfe  mov     [rdi+20h], r8        ; p->codeentry = p->code
```

Searches of 0x25781D0 for +0x28 hits at 0x257A270 and 0x257A382 are a Lua
table object, not a Proto: that object has `tt == 6` at byte +1 and its +0x28
is the node array.

So a loader-built Proto keeps `stored = -(Proto+0x28)`, which decodes to
null, and the resolver falls back to the zero default.

### 6.3 Compiler-built Protos do carry it

When the engine compiles source, the compiler-side Proto copy at 0x4390390
preserves the field:

```asm
43903df  lea     rdx, [rdi+28h]          ; destination field
4390415  lea     rax, [r12+28h]          ; source field
439041a  sub     rax, rdx
439041d  add     rax, [r12+28h]
4390422  mov     [rdx], rax              ; preserve decoded provider pointer
```

This confirms the field is a real pointer copied from the compiler Proto, and
confirms the encoding: destination stored = source decoded - destination field.
It also confirms that the engine expects every executable chunk to have a
provider; the deserializer is the path that omits it.

## 7. Why the thread userdata writes do nothing

0x4120150 does not touch `L->userdata` (the module's +0x38 field), and it does
not read identity at +0x48 or capabilities at +0x80 of the extra space. It
reads:

1. `[L+0x48]` as an object pointer, then +0x48 of that object as the base mask.
2. `Proto+0x28` of the innermost Lua closure as the per-chunk provider.

Writing identity 8 and MaxCapabilities into the extra space at +0x48, +0x50
and +0x80 changes fields that this path never consults. That is exactly why the
guard still reports Basic.

There is one caveat worth checking in the module: if the real extra space is
what `L+0x48` points at, then its +0x48 is the base cap mask, not identity,
and the module's identity write may have poisoned it to 8. The patch recipe
below therefore probes and, if needed, repairs `[[L+0x48]+0x48]` directly.

A simple consistency argument shows the field cannot be the numeric identity:
ordinary engine scripts have low identities (2 or 3) and still access Parts.
If `[[L+0x48]+0x48]` were identity, those scripts would resolve to a 2 or 3
capability mask and fail Basic as well. They do not, so the qword is a
capability mask. That also means the module's identity write at +0x48 either
targeted a different object or wrote the wrong field.

## 8. Patch recipe

All writes are ordinary C++ memory writes. No engine code is patched.

### 8.1 Storage

```cpp
static uint64_t g_proto_caps = 0xFFFFFFFFFFFFFFFFull;  // MaxCapabilities
static constexpr uint64_t kBasic   = 0x100000ull;    // Basic, bit 20
static constexpr uint64_t kPlayers = 0x400000000ull; // Players, bit 34
```

The blob must stay alive for the lifetime of the closure. Module static storage
is fine.

### 8.2 Encode and write the provider

Engine encoding for Proto+0x28 is p-f: decode = field + stored, therefore
stored = pointer - field.

```cpp
static void StampProto(uint64_t proto, int depth = 0)
{
    if (!proto || depth > 64)
        return;

    uint64_t field = proto + 0x28;
    *reinterpret_cast<uint64_t *>(field) =
        reinterpret_cast<uint64_t>(&g_proto_caps) - field;

    // Optional: stamp the child Proto tree. Engine layout:
    //   Proto+0x50 = Proto** p, f+p encoded (stored = field + ptr, decode = stored - field)
    //   Proto+0xBC = int sizep
    uint64_t pfield = proto + 0x50;
    uint64_t children = *reinterpret_cast<uint64_t *>(pfield) - pfield;
    int sizep = *reinterpret_cast<int *>(proto + 0xBC);
    if (children && sizep > 0 && sizep < 100000)
    {
        auto list = reinterpret_cast<uint64_t *>(children);
        for (int i = 0; i < sizep; ++i)
            StampProto(list[i], depth + 1);
    }
}
```

### 8.3 Repair the base mask if needed

```cpp
static void EnsureThreadBase(uint64_t L)
{
    if (!L)
        return;
    uint64_t ctx = *reinterpret_cast<uint64_t *>(L + 0x48);
    if (!ctx)
        return;
    uint64_t *base = reinterpret_cast<uint64_t *>(ctx + 0x48);
    const uint64_t needed = kBasic | kPlayers;
    if ((*base & needed) != needed)
        *base = 0xFFFFFFFFFFFFFFFFull;
}
```

This is the same qword that 0x4120150 reads at `[[L+0x48]+0x48]`. It is
safe by construction: the resolver treats it as a 64 bit mask.

If the base is shared with other threads or scripts, prefer the OR form or set
only the bits you need. For the validation below, MaxCapabilities covers Part,
Players and LocalPlayer property access.

### 8.4 Call site

Immediately after `LoadDirect` has pushed the closure, before `SetupFrame`:

```cpp
auto L = reinterpret_cast<uint64_t>(EngineVmThread);
EnsureThreadBase(L);

uint64_t top = *reinterpret_cast<uint64_t *>(L + 0x80);
uint64_t closure = *reinterpret_cast<uint64_t *>(top - 16);  // TValue value
uint64_t proto = closure ? *reinterpret_cast<uint64_t *>(closure + 0x18) : 0;
StampProto(proto);
```

Then call `SetupFrame(L)` and the interpreter as before. The CallInfo does not
need to change: 0x4120150 finds the hand-built frame because its `func` TValue
has tt 7 and the Closure has isC 0.

Optional log (read only, useful to confirm the diagnosis before writing):

```cpp
uint64_t ctx  = *reinterpret_cast<uint64_t *>(L + 0x48);
uint64_t base = ctx ? *reinterpret_cast<uint64_t *>(ctx + 0x48) : 0;
LOGF("Caps", "L=%p ctx=%p base=%016llX", (void *)L, (void *)ctx, base);
```

If `base` already has both Basic and Players, the Proto stamp alone is
sufficient. If either is missing, the base repair is required as well.

### 8.5 Do not use the old SetProtoCapabilities

The module's current helper writes `Proto->userdata` at the header's +0x38
using VMValue2 encoding. Both are wrong for this build:

- The engine field is +0x28, not +0x38.
- The engine encoding is p-f (stored = ptr - field, decode = field + stored), not VMValue2
  (stored = field - ptr).
- The engine child array is +0x50 with sizep +0xBC, not the header's layout.

Writing a raw pointer at +0x28 would also be wrong: the resolver would decode
`field + raw` and land at an invalid address. The old helper also writes at
+0x38 and walks children with the header's offsets, which corrupts unrelated
engine fields and can crash. That is consistent with the earlier crashes when
SetProtoCapabilities ran against an engine Proto.

## 9. Validation

### 9.1 Script

```lua
local p = workspace:FindFirstChild('Baseplate')
print('PRE', p and p.Transparency)
p.Transparency = 0.25
print('POST', p.Transparency)
print('PLAYER', game.Players.LocalPlayer.Name)
```

### 9.2 Expected result

- No `lua_exception` and no `The current thread cannot access 'Part'`.
- `POST 0.25` appears in FLog::CreatorOutput.
- `PLAYER <name>` prints the local player name, so the Players service and
  LocalPlayer property read also pass.
- If `POST` prints 0.25 but `PLAYER` still throws, the failing requirement is
  not Basic (likely Players, bit 34). That means the base repair did not run
  because the check only tested Basic, or the base object is a different one.
  Log `[[L+0x48]+0x48]` and include Players in the repair condition.

### 9.3 Diagnostic order

1. Log base before the patch. If `(base & (kBasic|kPlayers)) == (kBasic|kPlayers)`,
   skip 8.3.
2. Apply 8.2 only, run the script.
3. If it still denies, apply 8.3, run again.
4. If it still denies, verify the Proto you stamped is the one in the executing
   CallInfo: read `ci->func`, then Closure+0x18, then `(proto+0x28) + *(proto+0x28)`
   and confirm it equals `&g_proto_caps`.

## 10. Confidence

| Claim | Confidence | Basis |
| --- | --- | --- |
| 0x410F5E0 is the Instance __newindex guard and produces the observed message | high | literal "__newindex", throw at 0x410FCE1 with "access", class name from descriptor |
| The guard resolves caps with 0x4120150(L) | high | direct call at 0x410F763, result compared to descriptor+0x190 |
| The capability set is allocated per access, size 0x38, ctor 0x1C2FB60 | high | 0x410F70D, 0x591620 pool registration, 0x1C2FB60 constant |
| The per-chunk provider is Proto+0x28, p-f encoded | high | 0x4120150 decode, 0x2586E60 null init, 0x4390390 copy |
| The loader leaves Proto+0x28 null | high | 0x2587064..0x258706F, no Proto +0x28 write in 0x25781D0 |
| The default provider at 0x8CDD0E8 is zero | high | live dump bytes at that RVA |
| The base mask is `[[L+0x48]+0x48]` | high | 0x4120150 disassembly |
| The class/owner of the object at L+0x48 | medium | field role proven, exact C++ type not proven |
| The Proto stamp alone is sufficient | medium-high | depends on the host thread base already containing Basic |
| The two-part patch passes the validation script | high if base repair is applied | follows directly from the AND semantics |

## 11. Risks and open questions

- The object at `L+0x48` may be shared by several threads or scripts. Setting
  its +0x48 to MaxCapabilities could widen other scripts too. Prefer the OR
  form if that matters. For a single injected execution it is acceptable.
- The Proto child walk depends on +0x50 (f+p, decode = stored - field) and +0xBC. If the tree is malformed,
  stop at depth 64 and skip implausible sizep values.
- The engine may later overwrite Proto+0x28 when it re-binds a script. Stamping
  immediately before each execution is the safe pattern.
- The exact C++ class at L+0x48 is still unidentified. A runtime read of
  `[L+0x48]` (vtable / class name) would settle it, but that requires the live
  client and was out of scope for this offline pass.
- Bits 0..7 of the computed mask are always cleared by the guard. Basic is bit
  20, so this does not affect the validation. Do not use a capability mask that
  relies on bits 0..7.

## 12. Reproduction

IDA (offline, no client):

```python
import idaapi, ida_hexrays
EA = idaapi.get_imagebase()
print(ida_hexrays.decompile(EA + 0x410F5E0))   # __newindex guard
print(ida_hexrays.decompile(EA + 0x4120150))   # capability resolver
print(ida_hexrays.decompile(EA + 0x1C2FB60))   # CapabilitySet ctor
print(ida_hexrays.decompile(EA + 0x2586E60))   # luaF_newproto
```

Dump bytes:

```powershell
$fs = [IO.File]::OpenRead('<home>\AppData\Local\Temp\executor-dump\host-52320.pe')
$fs.Seek(0x8CDD0E8, [IO.SeekOrigin]::Begin) | Out-Null
$b = New-Object byte[] 16
$fs.Read($b, 0, 16) | Out-Null
($b | ForEach-Object { $_.ToString('x2') }) -join ' '
$fs.Dispose()
# expected: 00 00 00 00 00 00 00 00 00 0a af 5c f6 7f 00 00
```

The dump tool is `injector/dump/dump.cpp`. It reads each section's live
memory at `base + VirtualAddress` and writes it at file offset
`VirtualAddress`, so file offset equals RVA for every covered byte.

## 13. One-line answer

For a loader-built closure the capability set resolves to
`[[L+0x48]+0x48] & *(Proto+0x28 provider)`; the loader leaves Proto+0x28
null and the fallback provider is zero, so write a p-f encoded
MaxCapabilities pointer into Proto+0x28 (and repair the base qword at
`[[L+0x48]+0x48]` if it lacks Basic).