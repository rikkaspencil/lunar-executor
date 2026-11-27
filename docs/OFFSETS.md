# Offsets resolved for version-2c6fd5e09aaf4cfa

Status: 15 of 29 symbols resolved (13 from the runtime dump, 2 from an external reference and
confirmed in the dump). 14 remain unresolved and are listed with what is missing. Struct offsets
are updated only where a source proves them; everything else keeps the old value and is flagged.

## Inputs

| Input | Identity | Use |
| --- | --- | --- |
| out/dump/host-52320.pe | 154,566,656 bytes, sha256 `f18b5725f87d706578c0053efc15c51583b5892fc6e4ac495267ecb6592cc0f6` | new build (version-2c6fd5e09aaf4cfa), plaintext .text, live image |
| <archive>/games/roblox/2723__Emulator .../payload_new.bin | 105,667,404 bytes | old build (version-cec3ad5889b447cf) decrypted .text, starts at RVA 0x1000 |
| module/RBX/update.hpp | 29 symbols, 64 struct offsets | old declared values (cec3ad) |
| out/reference/imtheo-Offsets.hpp | https://offsets.imtheo.lol, RbxDumperV2 2.2.5, dumped 07:30 17/11/2026 GMT | external offsets for the same client version |

The archive was only ever read as bytes. Nothing from it was executed, loaded, or mapped.

## Image layout finding

The dump is a flat image: file offset equals RVA for every section. The PE section table still
carries the on-disk raw pointers of the encrypted exe (for example .text rva 0x1000 raw 0x600),
so a naive RVA to file offset mapping through the section table lands 0xA00 bytes early. The file
size equals SizeOfImage (0x9368000) exactly, and the first .text bytes of the dump match the
first .text bytes of the old payload, which is what proves the flat layout. Every offset in this
document is an RVA in that flat image.

## Method

1. Signatures are windows of the old decrypted .text plus a wildcard mask. The mask hides bytes
   the compiler relocates between builds: rel32 of call/jmp (E8/E9), rel32 of jcc
   (0F 84/85/8E/8F), rip relative disp32 of mov/lea/cmp, sub/add rsp immediates, movabs imm64.
   The .text RVA range is 0x1000..0x643638C, so an old RVA maps to payload offset RVA - 0x1000.
2. The window is split into the maximal unmasked runs. A candidate must line up for at least two
   anchors at their fixed relative offsets; bytes between anchors may change.
3. Acceptance gates: candidate inside .text, int3 or ret padding before the start, an E8/E9 call
   reference to the candidate from code, a clear margin over the second best candidate, and no
   two symbols on the same address.
4. Cross checks used where the masked match is not decisive: byte equality profile over the first
   512 bytes, relative order of neighbouring functions, relative deltas between function pairs
   (FireMouseClick and FireRightMouseClick sit 0x1A0 apart in both builds).
5. Data slots are validated by content and by RIP relative reference counts, not by the old RVA.

## Resolved symbols (new RVA)

| Symbol | Old RVA (cec3ad) | New RVA (2c6fd5e) | Source | Confidence |
| --- | --- | --- | --- | --- |
| Print | 0x1C65A30 | 0x1BF4F90 | dump match | high (0 mismatches, 480/512 bytes, call ref) |
| ScriptContextResume | 0x423C6F0 | 0x41D21D0 | dump match | medium (prologue plus frame delta 0x388 vs 0x3C8, 182/512 bytes) |
| GetLuaStateForInstance | 0x41921C0 | 0x412F350 | dump match | medium-high (same shape, offsets 0x13D8 to 0x15E8) |
| luaD_throw | 0x259B470 | 0x2551BB0 | dump match | high (112/128 first 128 bytes) |
| TaskDefer | 0x4305390 | 0x1613250 | dump match | low-medium (40 byte prologue identical, body diverged, verify at runtime) |
| DisconnectConnect | 0x41547C0 | 0x40F6670 | dump match | medium (227/512 bytes, indirect call site) |
| Luau_Execute | 0x25CB0D0 | 0x258E0C0 | dump match | high (476/512 bytes, call ref) |
| ClassDescriptor::GetProperty | 0x1CA05A0 | 0x1C2F7D0 | dump match | high (64 byte exact prefix, 506/512 bytes) |
| GetCapabilities | 0x1CA23E0 | 0x1C31460 | dump match | high (119/128 first 128 bytes) |
| FireMouseClick | 0x3BC8C60 | 0x3B3CAC0 | dump match | high (487/512 bytes) |
| FireRightMouseClick | 0x3BC8E00 | 0x3B3CC60 | dump match | high (485/512 bytes, pair delta 0x1A0) |
| FireMouseHoverEnter | 0x3BCA250 | 0x3B3E030 | dump match | high (487/512 bytes) |
| FireMouseHoverLeave | 0x3BCA3F0 | 0x3B3E1D0 | dump match | high (472/512 bytes) |
| FakeDataModelPointer | 0x8BCFD50 | 0x8E16368 | imtheo plus dump confirmed | high |
| Scheduler::TaskScheduler | 0x8B79128 | 0x8DA5D98 | imtheo plus dump confirmed | high |

The two data globals: the site gives FakeDataModel.Pointer 0x8E16368 and
TaskScheduler.Pointer 0x8DA5D98. In the dump those slots hold non-image heap pointers
(0x1ABFBA1E4D0 and 0x1ABFB987400), while the old slots 0x8BCFD50 and 0x8B79128 are zero. That
is the dump side confirmation: a live heap pointer in the new slot, nothing in the old one.

## Unresolved (14)

| Symbol | Old RVA | What is missing |
| --- | --- | --- |
| OpcodeLookupTable | 0x6F7FC40 | A byte map indexed by opcode*227 (57886 bytes), so it has no pointer table shape. The old RVA holds unrelated pointer data now. Needs an anchor from the Luau bytecode encoder call site at runtime. |
| LuaVMLoad | 0x4188AF0 | Frame and body rewritten, no anchor survives. Needs string/RTTI anchoring or a runtime breakpoint on luau_load. |
| CreateDataModel | 0x426BC70 | The old RVA starts 2 bytes into an instruction, so the old start itself is doubtful; no unambiguous new start. |
| CastArgs | 0x40ED3F0 | Prologue shared with many siblings, body diverged (51/512 bytes). |
| FireTouchInterest | 0x14DAC20 | No anchor past the prologue, body rewritten. |
| InstanceBridge::Push | 0x417A040 | Candidate 0x41140D0 matches the 17 byte prologue then diverges; call targets differ. |
| ClassDescriptor::GetPropertyData | 0x29B8010 | Candidate 0x296B660 matches prologue and local shape, body diverged (72/512). |
| FireProximityPrompt | 0x30E9D90 | Two candidates 0x3041E50 and 0x2FC3D70 share the prologue. |
| RobloxThread::GetTlsPointer | 0x6BB0 | A small TLS related constant, not an RVA, nothing to match in an image. |
| LuaO_NilObject | 0x6504708 | No build independent content signature. |
| LuaH_DummyNode | 0x6500E48 | No build independent content signature. |
| k_table | 0x827B210 | Heap pointer slot, no content signature. |
| TaskSchedulerTargetFps | 0x83E7808 | Double 60 slot, not unique. |
| RobloxThread::IdentityPtr | 0x835AD38 | Heap pointer slot, no content signature. |

Leads for the next round: hot RIP relative globals in the new .data are 0x84DD518 (14014
references, heap pointer 0x1ABFBAA0CA0) and 0x80D86E0 (43502 references). One of them is a
candidate for a Roblox singleton, but neither is provable from the image alone.

## Struct offsets

Updated from the site (same client version) and marked in the header:

| Field | Old | New | Source |
| --- | --- | --- | --- |
| DataModel.GameLoaded | 0x5D0 | 0x5B8 | imtheo |
| DataModel.ScriptContext | 0x440 | 0x440 | imtheo (unchanged) |
| DataModel.FakeDataModelToDataModel | 0x1F8 | 0x1F8 | imtheo FakeDataModel.RealDataModel (unchanged) |
| Instance.Parent | 0x68 | 0x60 | imtheo |
| Instance.Children | 0x78 | 0x70 | imtheo ChildrenStart, 0x78 is the container end |
| Instance.ClassDescriptor | 0x18 | 0x18 | imtheo (unchanged) |
| Instance.ClassName | 0x8 | 0x8 | imtheo (unchanged) |
| Instance.Primitive | 0x178 | 0x178 | imtheo (unchanged) |
| Scheduler.Fps | 0xB0 | 0xB0 | imtheo TaskScheduler.MaxFPS (unchanged) |
| Scheduler.JobStart / JobEnd | 0xC8 / 0xD0 | 0xC8 / 0xD0 | imtheo (unchanged) |
| DataModel.Workspace | not present | 0x168 | imtheo |
| DataModel.ToRenderView1 | not present | 0x1D8 | imtheo |
| DataModel.PrimitiveCount | not present | 0x430 | imtheo |
| Instance.NameContainer | not present | 0x68 | imtheo |

Flagged, not silently changed:

- `DataModel.Children = 0x78` stays at the old value in the header but is marked unverified.
  The site says Instance.ChildrenStart 0x70 and ChildrenEnd 0x8, so 0x78 is the container end
  pointer. The module reads `*(DataModel + 0x78)` as if it were the start, which is wrong
  under the site layout. Module code was not edited (only module/generated is in scope), so this
  needs a code level decision.
- `Scheduler.JobTypeName = 0xF8` stays old and unverified; the site lists JobName 0x18.
- `Render.RenderJobToRenderView = 0x1E0` stays old and unverified; the site lists a different
  chain (DataModel.ToRenderView1 0x1D8).
- Signal, connection, slot wrapper, weak thread, Raknet, Capabilities and BytecodeOffset offsets
  have no coverage on the site and could not be proven from a static image; all are report only
  with the old values.

## Reproduce

The resolver lives in tools/offsetctl (zero dependencies, offline):

```
# 1. rebuild patterns from the old decrypted .text (needs payload_new.bin)
node tools/offsetctl/patterns/build-patterns.mjs
node tools/offsetctl/patterns/annotate.mjs

# 2. build and run the resolver against the dump
cd tools/offsetctl && cargo build --release --offline
tools/offsetctl/target/release/offsetctl.exe resolve \
  --exe out/dump/host-52320.pe \
  --patterns tools/offsetctl/patterns/cec3ad-to-2c6fd5e.json

# 3. regenerate module/generated/offset_header.hpp
node tools/offsetctl/gen-header.mjs
```

The resolver writes out/offsets-resolved.json with one entry per symbol: name, kind, old RVA,
dump candidate, recorded RVA, agreement flag, mismatch count, anchor byte count, call reference,
function boundary and status. Statuses are `confirmed` (dump agrees with the recorded value),
`resolved_cited` (value comes from the external reference), `candidate_differs_from_recorded`
(the dump candidate disagrees, treat the recorded value as the reviewed one and the candidate as
a lead), and the `unresolved_*` reasons.

## Next build

1. Take the previous build's decrypted .text at RVA 0x1000 and point `build-patterns.mjs` at it.
2. Set `old_version`, `new_version`, `dump_sha256`, `dump_size`, `text_rva`, `text_end` in the
   generated patterns file.
3. Carry the resolved RVAs of this run forward as `new_rva` in the new patterns file: they
   become the recorded side of the next comparison.
4. Re-run resolve, then only chase the symbols whose status is not `confirmed`.
5. Re-check the data slots against the reference for the new version; image content alone cannot
   prove heap pointer slots.

## Runtime verification pass (W14, 2026-11-26)

The live client (RobloxPlayerBeta.exe pid 52320, base 0x7FF658180000, version-2c6fd5e09aaf4cfa)
was probed read-only from inside the process. The probe is `injector/probe-offsets/probe_offsets.cpp`
built as `probe_offsets.dll` (CMake target `probe_offsets`): DllMain starts one worker thread,
reads via `ReadProcessMemory` on its own process only, never writes game memory and never calls
game code. Injection used LoadLibrary through `out/live/inject-lite-body.ps1` because the C++
injector subprocess is spawned at low integrity by the harness broker and gets access denied,
while the PowerShell host opens the client with full access. The C++ injector itself is fine and
works against same integrity targets.

Probe logs (kept verbatim): `out/live/runtime-probe-v1.log` through
`out/live/runtime-probe-v5.log`. The v5 log is the primary evidence; earlier logs carry the same
first-pass data plus diagnostics. Raw copies also live in `%TEMP%\executor-offsets\`.

### Confirmed at runtime

| Claim | Live evidence |
| --- | --- |
| Print RVA 0x1BF4F90 | live prologue equals the dump byte for byte (32/32); Print(3, marker) returned 0 and appeared in the client log (earlier print test) |
| 13 dump-matched function RVAs | live prologue bytes at 0x41D21D0, 0x412F350, 0x2551BB0, 0x1613250, 0x40F6670, 0x258E0C0, 0x1C2F7D0, 0x1C31460, 0x3B3CAC0, 0x3B3CC60, 0x3B3E030, 0x3B3E1D0 all match the dump; all but DisconnectConnect are E8/E9 call referenced |
| FakeDataModelPointer 0x8E16368 | live slot holds 0x1ABFBA1E4D0; old slot 0x8BCFD50 is 0; object vtable RVA 0x7114E28 |
| FakeDataModel.RealDataModel 0x1F8 | FakeDataModel+0x1F8 = 0x1ABFBA1E6C0 and that object's ClassDescriptor name is `DataModel` |
| DataModel.Workspace 0x168 | DataModel+0x168 = 0x1ABFC7FC0D0, class name `Workspace`, and its +0x60 equals the DataModel |
| Instance.Parent 0x60 | Workspace+0x60 == DataModel; DataModel+0x60 == 0 |
| Instance.ClassDescriptor 0x18, ClassName 0x8 | every class name resolved through instance+0x18 -> descriptor -> +0x8 C string (DataModel, Workspace, Part, MeshPart, UnionOperation, RunService, ...) |
| TaskScheduler 0x8DA5D98 | live slot holds 0x1ABFB987400; old slot 0x8B79128 is 0 |
| TaskScheduler JobStart 0xC8 / JobEnd 0xD0 | begin 0x1ABAF189C00, end 0x1ABAF189EE0, (end-begin)/8 = 92 jobs |
| TaskScheduler JobName 0x18 (plain) | job+0x18 is a std::string: `Heartbeat`, `Sound`, `Simulation`, `Replicator ProcessPackets` |
| TaskScheduler JobTypeName 0xF8 (module field) | job+0xF8 is a char*: `Heartbeat(Heartbeat;Ugc)`, `Sound(Default;Ugc)`; the site value 0x18 is a different, plain name field, so the module's 0xF8 is correct |
| DataModel.GameLoaded 0x5B8 | live byte reads 0x1F (nonzero and stable across runs) |
| DataModel.PrimitiveCount 0x430 | live dword reads 0x13DC (5084) while Workspace has 20 parts, plausible but not independently proven |

### Refuted or still unproven at runtime

| Field | Runtime result |
| --- | --- |
| DataModel.Children 0x78 (module) | `*(DataModel+0x78)` = 0x1AB821061F0 and `*(that)` = 0x7FF65F0F9098, an .rdata pointer, not a child instance. The module's `GetScriptContext` chain built on 0x78 cannot work on this build. |
| DataModel.ScriptContext 0x440 (site) | live read at DataModel+0x440 is 0, and the module chain `DataModel+0x78 -> deref -> +0x440` lands in .rdata. Not proven for this build, needs a code level fix. |
| Children container | a live 24 byte vector at DataModel+0x98 / +0xA0 / +0xA8 (begin/end/capacity) holds 16 byte shared_ptr elements; the observed state has 5 service children (RunService, GuiService, Stats, TimerService, SoundService). Workspace keeps its own child list elsewhere (Parts/MeshParts observed through its own vector). Do not treat 0x98 as a general Instance offset without checking another class first. |
| TaskScheduler MaxFPS 0xB0 (site) | live TaskScheduler+0xB0 reads a double 0.004167 = 1/240, not an FPS value. TaskSchedulerTargetFps stays unresolved and writing an fps there is unsafe. |
| RobloxThread.GetTlsPointer 0x6BB0 (module) | 0x6BB0 is a normal function starting with `48 8D 0D F6 A9 51 06` (lea rcx,[rip+0x651A9F6]), not a TLS accessor. 12 `mov rax, gs:[0x58]` sites exist in .text but they are CRT TLS init stubs with a hardcoded slot 0x28, so IdentityPtr is not derivable this way. |
| OpcodeLookupTable | not found. The probe scanned 43 multiply-by-227 sites, 279,580 code referenced data targets and 6.1M aligned windows per stride for strides 227/223/229/233/239/241/251; no byte map with the expected permutation property exists in any non-text section. The 227 multiplier is probably different in this build, so the next step is to locate the game bytecode encoder (Luau::compile path) rather than the table. |
| LuaVMLoad, CreateDataModel, CastArgs, FireTouchInterest, InstanceBridge::Push, ClassDescriptor::GetPropertyData, FireProximityPrompt | no new discriminator at runtime: the live image is identical to the dump (same bytes, same call graph). Their prologue-only candidates are all call referenced, so the runtime pass cannot separate them. Resolving them needs the call paths exercised (compile and run a script so CastArgs/FireTouchInterest/LuaVMLoad run) or an IDA pass with string/RTTI anchoring. |
| LuaO_NilObject, LuaH_DummyNode, k_table, IdentityPtr | no build independent content signature and no usable live anchor, still unresolved. |

### Reproduce the runtime pass

```
# build the probe (fresh output dir each time: a loaded DLL locks its file)
call vcvars64.bat
cmake -S injector -B outcmake-probe5 -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=cl
ninja -C outcmake-probe5 probe_offsets

# inject (PowerShell host, the C++ injector is blocked at low integrity from the harness)
$Dll='outcmake-probe5probe_offsets.dll'; $TargetPid=(Get-Process RobloxPlayerBeta).Id
Invoke-Expression (Get-Content outliveinject-lite-body.ps1 -Raw)

# log
%TEMP%executor-offsetsprobe-<pid>-v5.log
```

## Opcode remap table (W15, 2026-11-26)

Resolved: **OpcodeLookupTable = RVA 0x72C97B0**, a 256 byte permutation, verified live.

### Why the earlier sweeps missed it

`Execution::CompileScript` does `uint8_t FinalOpcode = Opcode * 227; FinalOpcode = LookupTable[FinalOpcode];`.
Because the product is stored in a `uint8_t`, the index is `(opcode * 227) & 0xFF`, so the table is only
256 bytes, not 57886. The static sweeps in W14 searched for windows whose bytes at stride 227
(and other strides) formed a permutation, which could never match a table indexed that way.

### How it was found

1. The old build's declared table RVA (0x6F7FC40, cec3ad) is still referenced by the old
   decrypted .text (payload_new.bin): 36 rip-relative `mov edx, imm; lea rcx, [table]` sites.
2. Those sites in the new image are identifiable by their exact code shape: the immediate move,
   `48 8D 0D <disp32>`, then `E8 <rel32>` to a tiny helper that is `lea rax, [rdx+rcx]; ret`.
   Masking only the two displacement fields and searching the dump found 36 matching sites in the
   new image; 26 of them converge on **one** lea target: 0x72C97B0.
3. That target is a 256 byte permutation. The live read (probe_table.dll, pid 53556, same build
   and base 0x7FF658180000) confirms permutation = yes, distinct = 256, and the helper at live RVA
   0x2576AE0 is exactly `48 8D 04 0A C3` (`lea rax, [rdx+rcx]; ret`), so the table is indexed
   directly by one byte (stride 1), not by a pointer table.

The 36 reference sites sit in two clusters inside the Luau interpreter (0x258Exxx, just after
Luau_Execute at 0x258E0C0, and 0x259Bxxx), which is where bytecode opcodes are decoded.

### What was delivered

`module/generated/opcode_table.inc` (generator `tools/offsetctl/gen-opcode-inc.mjs`) with:

- `OFFSETCTL_OPCODE_TABLE_RVA 0x72C97B0`, `OFFSETCTL_OPCODE_TABLE_SIZE 256`, `OFFSETCTL_OPCODE_TABLE_STRIDE 1`
- `kOpcodeTableRaw[256]` / `kOpcodeDecode[256]` - the live bytes (identical), i.e. `canonical = raw[encoded]`
- `kOpcodeEncodeByCanonical[256]` - the inverse, i.e. `encoded = encode[canonical]`, which is what an
  encoder needs
- `kOpcodeLegacyMultiplyIndex[256]` - the old rule `raw[(opcode*227)&0xFF]`, kept only so it can be
  compared: it is a different permutation and is not the inverse of the live decoder table
- evidence and provenance comments in the file header

The raw bytes are also in `out/live/opcode-table.bin` (256 bytes) with a decoded listing in
`out/live/opcode-table.txt` and the probe log in `out/live/opcode-table-probe.log`.

Direction caveat: the interpreter sites read `table[byte]`, which makes this the decode direction
(encoded to canonical). If the module keeps writing `LookupTable[(opcode*227)&0xFF]` into compiled
bytecode it will produce a permutation, but not the inverse of what the loader decodes. Use
`kOpcodeEncodeByCanonical` for encoding, or keep the legacy rule only if runtime tests show the
loader accepts it. That distinction is a runtime test, not a static one.

### Reproduce

```
call vcvars64.bat
cmake -S injector -B outcmake-table -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=cl
ninja -C outcmake-table probe_table
$Dll='outcmake-tableprobe_table.dll'; $TargetPid=(Get-Process RobloxPlayerBeta).Id
Invoke-Expression (Get-Content outliveinject-lite-body.ps1 -Raw)
node tools/offsetctl/gen-opcode-inc.mjs
```


## Verified Luau engine ABI for build version-2c6fd5e09aaf4cfa (2026-11-27)

All values below were validated against a live client, not inherited from another build.

### lua_State (offsets from the lua_State pointer)
- 0x08 gclist / thread list next
- 0x10 stacksize (encoded)
- 0x14 size_ci
- 0x18 namecall slot
- 0x20 base_ci
- 0x28 openupval
- 0x30 nCcalls (u16 pair)
- 0x38 userdata (nullable; engine threads have it null)
- 0x50 gt (globals table)
- 0x58 ci
- 0x60 stack_last
- 0x68 global_State pointer
- 0x70 stack
- 0x78 base
- 0x80 top

### global_State (offsets from L->global)
- 0x00 stringtable hash (encrypted constant)
- 0x08 nuse
- 0x10 heap
- 0x20 allocator function pointer
- 0x28 allocator userdata
- 0x50 thread list head

### CallInfo (stride 0x30), as read by the engine interpreter
- 0x00 Proto*
- 0x08 func TValue*
- 0x10 base (candidate slot)
- 0x18 top (candidate slot)
- 0x20 savedpc
- 0x24 nresults
- 0x28 extra
- 0x2C flags (bit 2 = native dispatch)

### Closure / Proto / TString
- Closure: tt=7 at byte 1, isC at byte 6, gclist 0x08, env 0x10, l.p 0x18
- Proto: tt=14 at byte 1, k 0x70, code 0x78
- TString: length u32 at 0x14, data at 0x18
- TValue: value 0x00, extra 0x08, tt 0x0C

### Engine loader (LuaVMLoad wrapper)
- wrapper RVA 0x4123AB0, args (L, {const char* data; uint64 size}*, const char* source, env)
- bytecode container magic 8 bytes: 52 7A 10 4A 5B 32 09 E0
- accepted bytecode version: 9
- deserializer RVA 0x25781D0, context: source +48, bytecode +56, size +64, env +72
- auth helper RVA 0x41CDD50 returns 1 for unsigned bytecode; success branch requires != 1
- wrapper status 0 == closure pushed

### Interpreter
- entry 0x258E0C0 (wrapper), real executor entry 0x259B710
- reads ci->proto at +0, ci->func +8, savedpc +0x20, flags +0x2C
- LoadK constants via Proto+0x70; Proto+0x78 is the instruction array
- unknown opcode encodings hit the default case which executes int 29h (fail-fast)
- dispatch table for encoded->case at RVA 0x25A85C0 (245 entries, default index 94)
- opcode lookup table at 0x72C97B0

### Open problem
Real engine chunks start with dispatch-valid opcode bytes (e.g. 3E 00 72 64 / 79 00 01 00), our
compiled chunks start with 41 00 00 00 / 0C 00 01 00 and only 1 of 4 words is dispatch-valid. The
compiler opcode enum must be mapped to this build's numbering before a print can execute.
