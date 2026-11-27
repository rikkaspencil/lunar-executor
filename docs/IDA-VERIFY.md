# IDA verification of confirmed offsets (W11)

Static verification of the function RVAs in `out/offsets-resolved.json` against the flat
dump `out/dump/host-52320.pe` in IDA Pro 9.5 (headless idalib worker through the IDA MCP).
No Roblox process, no archive file loaded or executed, no network. Machine readable result:
`out/ida-verify.json`.

## Inputs

| Input | Identity |
| --- | --- |
| out/dump/host-52320.pe | 154,566,656 bytes, sha256 `f18b5725f87d706578c0053efc15c51583b5892fc6e4ac495267ecb6592cc0f6`, flat live image of version-2c6fd5e09aaf4cfa (pid 52320) |
| out/offsets-resolved.json | offsetctl resolve run (candidates + recorded values) |
| <archive>/.../2723__Emulator.../payload_new.bin | 105,667,404 bytes, old decrypted .text for version-cec3ad5889b447cf. Read as bytes only. |

## Critical finding: the dump is flat, the PE section table is stale

`host-52320.pe` is a flat image: file offset equals RVA for every section and the file size
(0x9368000) equals `SizeOfImage`. Its PE section table, however, still carries the packed raw
pointers of the encrypted on-disk exe, for example `.text` VirtualAddress 0x1000 with
PointerToRawData 0x600.

IDA honours PointerToRawData, so opening the dump directly makes IDA analyse a stream shifted by
0xA00 bytes. Proof: `ida_bytes.get_bytes(image_base + 0x1BF4F90)` on the direct load returned
the dump bytes at file offset 0x1BF4590, not the Print prologue. Every "IDA result" obtained from
the direct load is therefore wrong, which is exactly what happened on the first attempt.

Fix used here: `out/ida/make-flat.py` copies the dump and rewrites the header only
(PointerToRawData := VirtualAddress, SizeOfHeaders := 0x1000, sane section names and flags) into
`%TEMP%\madium-ida\host-52320-flat.pe`. The copy is byte identical to the dump. It was opened
through `mcp__ida__open_database` and all IDA evidence below comes from that corrected copy.
Anyone opening the dump in IDA must apply this fix first.

## How verification was run

Independent evidence per address:

1. IDA function boundary: `ida_funcs.get_func(ea)`, start, end, and whether start == ea.
2. IDA references: `idautils.XrefsTo(ea)` split into call, jump and data refs.
3. Byte level on the dump: direct E8 call-site scan over the whole .text, int3 padding before the
   start, old body comparison against `payload_new.bin` at `old_rva - 0x1000`, old 32 byte prefix
   occurrences.
4. Caller-shape voting: the 16 bytes before each old call site are searched in the new .text and
   the call target at the matched site is read back. This tests the callers, not the callee body.
5. Callee-graph consistency: old call targets are resolved in the new image and matched against
   call instructions inside the candidate body at the same relative offset.

IDA autoanalysis had 240,415 functions at query time and was still in its final passes. All 21
target addresses already had stable function records.

## Results

| Symbol | Address checked | Role | IDA function | IDA call refs | Old body 512 | E8 sites | Verdict |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Print | 0x1BF4F90 | candidate | start 0x1BF4F90 | 957 | 480/512 | 1081 | verified |
| ScriptContextResume | 0x49E7330 | candidate | start 0x49E7330 | 2 | 61/512 | 2 | candidate rejected keep recorded |
| ScriptContextResume | 0x41D21D0 | recorded | start 0x41D21D0 | 37 | 182/512 | 38 | candidate rejected keep recorded |
| GetLuaStateForInstance | 0x412F350 | recorded | start 0x412F350 | 1 | 191/512 | 1 | supported |
| luaD_throw | 0x2551BB0 | candidate | start 0x2551BB0 | 580 | 208/512 | 591 | verified |
| TaskDefer | 0x310E230 | candidate | start 0x310E230 | 1 | 65/512 | 1 | unresolved |
| TaskDefer | 0x1613250 | recorded | start 0x1613250 | 1 | 63/512 | 1 | unresolved |
| CastArgs | 0x408A12B | candidate | none | - | 169/512 | 0 | mismatch mid padding |
| CastArgs | 0x408A130 | candidate | start 0x408A130 | 178 | 13/512 | - | mismatch mid padding |
| FireTouchInterest | 0x13EDE10 | candidate | start 0x13EDE10 | 4 | 140/512 | 4 | verified |
| DisconnectConnect | 0x40F6670 | candidate | start 0x40F6670 | 0 | 227/512 | 0 | verified |
| Luau_Execute | 0x258E0C0 | candidate | start 0x258E0C0 | 4 | 476/512 | 4 | verified start extent provisional |
| InstanceBridge_Push | 0x3E410F0 | candidate | inside 0x3E410D0 | 0 | 59/512 | 0 | candidate rejected keep recorded |
| InstanceBridge_Push | 0x41140D0 | recorded | start 0x41140D0 | 18 | - | - | candidate rejected keep recorded |
| ClassDescriptor_GetPropertyData | 0x1C51A10 | candidate | inside 0x1C519A0 | 0 | 55/512 | 0 | mismatch mid function |
| ClassDescriptor_GetProperty | 0x1C2F7D0 | candidate | start 0x1C2F7D0 | 31 | 506/512 | 31 | verified |
| GetCapabilities | 0x1C31460 | candidate | start 0x1C31460 | 23 | 160/512 | 23 | verified |
| FireMouseClick | 0x3B3CAC0 | candidate | start 0x3B3CAC0 | 3 | 487/512 | 3 | verified |
| FireRightMouseClick | 0x3B3CAC0 | candidate | start 0x3B3CAC0 | 3 | 354/512 | 3 | mismatch alias of firemouseclick |
| FireRightMouseClick | 0x3B3CC60 | recorded | start 0x3B3CC60 | 2 | 485/512 | 2 | mismatch alias of firemouseclick |
| FireMouseHoverEnter | 0x3B3E030 | candidate | start 0x3B3E030 | 1 | 487/512 | 1 | verified |
| FireMouseHoverLeave | 0x3B3E1D0 | candidate | start 0x3B3E1D0 | 1 | 472/512 | 1 | verified |
| FireProximityPrompt | 0x33A5880 | candidate | inside 0x33A5870 | 0 | 75/512 | 0 | mismatch mid function tentative alternative |
| FireProximityPrompt | 0x2FC3D70 | candidate | start 0x2FC3D70 | 2 | 124/512 | - | mismatch mid function tentative alternative |

## Mismatches and corrections

Six of the checked values are wrong or unusable. `out/ida-verify.json` has the full detail.

- **CastArgs**: 0x408A12B points five bytes into int3 padding; IDA has no function there. The
  function starts at **0x408A130** (0x408A130 to 0x408A725, 178 call refs). Frame shape
  (sub rsp,0xC0, lea rbp,[rsp-0x2F]) and callee score (1/1) agree with old CastArgs, but the
  prologues differ in register-save order (old starts with mov [rsp+20h],rbx, new starts with
  push rbp / push rbx / push rsi / push rdi / push r14) and the raw start-aligned body match is
  only 13/512. Corrected start holds, confidence medium.
- **ScriptContextResume**: candidate 0x49E7330 is a real function but the wrong one. The recorded
  0x41D21D0 wins 10/10 caller-shape votes versus 0/10, 37 versus 2 IDA call refs, and 182 versus
  61 old-body bytes. Keep 0x41D21D0.
- **InstanceBridge_Push**: candidate 0x3E410F0 is 0x20 bytes inside function 0x3E410D0. Recorded
  0x41140D0 is an IDA function start with 18 call refs, 21 data refs and 3/3 caller-shape votes.
  Keep 0x41140D0.
- **FireRightMouseClick**: candidate 0x3B3CAC0 is literally FireMouseClick (alias). Recorded
  0x3B3CC60 is the next function, exactly 0x1A0 later, IDA start 0x3B3CC60 to 0x3B3CE02, 10/10
  callee hits, 485/512 old body. Keep 0x3B3CC60.
- **ClassDescriptor_GetPropertyData**: candidate 0x1C51A10 is 0x70 bytes inside function
  0x1C519A0, so it cannot be used. The symbol stays unresolved.
- **FireProximityPrompt**: candidate 0x33A5880 is 0x10 bytes inside function 0x33A5870. Of the two
  alternates named in the json evidence, 0x3041E50 has no IDA function record and **0x2FC3D70** is
  an IDA function start (2 call refs, 1 data ref), with the best callee score (5/6) and a 20 byte
  exact prefix, but only 124/512 raw body bytes. Use 0x2FC3D70 only as a tentative candidate.

## Bytecode encoder (new priority)

Located statically in the flat image. The encoder is small and self contained.

**Function**: RVA **0x4390290** to 0x43902FB (107 bytes), one direct call ref at 0x64E304C.

```
0x4390290  lea     r10, [rdx+r8*4]            ; end = data + count*4
0x4390294  cmp     rdx, r10 / jnb ret
0x4390299  lea     r11, __ImageBase
0x43902A0  mov     r9d, [rdx]                 ; instruction word
0x43902A3  movzx   r8d, r9b                   ; opcode = word & 0xFF
0x43902A7  and     r9d, 0FFFFFF00h
0x43902AE  imul    eax, r8d, -1Dh             ; sign-extended imm8 0xE3 = -29 = 227 mod 256
0x43902B2  add     r8d, 0FFFFFFF9h            ; opcode - 7 for the length switch
0x43902B6  movzx   ecx, al                    ; index = (opcode * 227) & 0xFF
0x43902B9  movzx   eax, byte ptr [rcx+r11+72C97B0h]
0x43902C2  or      eax, r9d / mov [rdx], eax  ; splice the remapped opcode byte
0x43902CD  ...    88-case jump table, returns 8 or 4, rdx += len, loop
```

Answers to the three questions:

- **Multiply constant: 227.** It is encoded as `imul eax, r8d, -1Dh` (bytes `41 6B C0 E3`) because
  the assembler used the sign-extended imm8 form: -29 mod 256 = 227. The product is truncated by
  `movzx ecx, al` at 0x43902B6, so the table index is `(opcode * 227) & 0xFF`. This matches the
  module source `uint8_t FinalOpcode = Opcode * 227; FinalOpcode = LookupTable[FinalOpcode];`.
- **Table RVA: 0x72C97B0.** The load is `movzx eax, byte ptr [rcx + r11 + 72C97B0h]` with
  `r11 = lea r11, __ImageBase`. It is absolute RVA addressing, so **there is no global pointer
  slot to dereference** and no heap indirection in this build. The table is static in .rdata
  (section range 0x6438000 to 0x80D8000).
- **Table shape: 256 bytes, a permutation of 0 to 255** (all 256 values distinct). It is not a
  57,886 byte stride-227 blob. sha256 of the 256 bytes:
  `6d85e269f3e7f74c3a9241a90aaef7436574fb0257bf870579ed2efe0496f98e`.
  Old build table RVA 0x6F7FC40 (from the module manifest) maps to new 0x72C97B0, delta 0x349B70.

Additional evidence:

- A full linear instruction sweep of the analysed image (24,050,553 instructions) found exactly
  **one** real `imul` with immediate 227: 0x43902AE. That is the site above.
- The 43 "multiply by 227" sites from the runtime probe are unaligned byte matches. None of the 17
  reg-reg `6B/69 + E3` byte patterns decodes as `imul` at its address, and the 40 logged probe
  sites do not start valid instructions at all. This is why the probe found no table reference
  around any of them.
- A second 256 byte permutation sits at **0x72C98B0** (also all 256 values distinct, sha256
  `8118bb6353b6cbcf6be43c341855dbf612dd4cb20b87ceeed36c56ddb6ac0ea2`). It is not the inverse of 0x72C97B0 (only 2/256 agreement);
  purpose unresolved. Do not confuse the two.
- Corroborating load-time path: function 0x258E8D0 uses the same table base, but with a direct
  opcode index and no multiply (`mov edx, 0x4D; lea rcx, 0x72C97B0; call helper` returning
  `table + opcode`, then `and ecx, 0FFFFFF00h; or ecx, table[opcode]; mov [rdx], ecx`). That is a
  per-opcode fixup, not the encoder; seven such call sites exist at 0x258EB25, 0x258EBE1,
  0x258EC14, 0x258EDC7 and the duplicated copy at 0x259B975, 0x259BA31, 0x259BC25.

**Recommendation for dump-re**: read the 256 bytes at static RVA 0x72C97B0 on the next dump and
apply the encoder formula `stored = table[(canonical * 227) & 0xFF]`. Do not scan for a 57,886
byte stride-227 window in data sections; the truncation to uint8_t is part of the algorithm.

## Limitations

- Autoanalysis was still running its final passes. All 21 target starts are stable, but two
  extents look provisional: Luau_Execute is reported as 0x0F bytes at 0x258E0C0 while its old body
  matches 476/512, and GetLuaStateForInstance is reported as 0x5A bytes. Re-query the extents after
  analysis completes.
- TaskDefer stays unresolved. Both 0x310E230 and 0x1613250 are real IDA function starts, the old
  function has no direct E8 callers, and callee resolution failed. Recorded 0x1613250 is weakly
  favoured only by call-site offset alignment (old 0x1A3/0x1BB/0x275 against new 0x1A3/0x1BA/0x273).
- FireProximityPrompt has no high confidence static answer. 0x2FC3D70 is the best candidate.
- The old OpcodeLookupTable RVA 0x6F7FC40 cannot be content-compared because only old .text is
  available, not the old .rdata.

## Reproduce

```powershell
# 1. corrected header (byte identical image, fixed section table)
python out/ida/make-flat.py out/dump/host-52320.pe %TEMP%\madium-ida\host-52320-flat.pe
# 2. open the corrected copy through the IDA MCP, then run the verification script
#    mcp__ida__open_database(%TEMP%\madium-ida\host-52320-flat.pe)
#    execute_python(open("out/ida/verify.py").read())
```

`out/ida/verify.py` prints the same boundary and xref fields that are recorded in
`out/ida-verify.json`.
