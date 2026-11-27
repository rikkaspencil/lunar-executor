# Executor Luau integration: how real executors feed a client interpreter

Client: version-2c6fd5e09aaf4cfa (0.748, Nov 2026). Engine loader LuaVMLoad at RVA 0x4123AB0.
Research performed offline against `out/dump/host-52320.pe` and archived executor sources. No live
client was touched, nothing from `<archive>` was executed.

Companion documents: `docs/REAL-EXECUTION-PATH.md` (loader and container formats),
`docs/IDA-VERIFY.md` (offset verification, encoder function), `docs/OFFSETS.md` (table location).

## 0. Bottom line

1. Every real executor ships its own Luau compiler, and it is a **Roblox-patched Luau tree**, not
   upstream `luau-lang/luau`. The Roblox fork adds private opcodes (`LOP_GETUDATAKS`,
   `LOP_NAMECALLUDATA`, `LOP_NEWCLASSMEMBER`, `LOP_CALLFB`, `LOP_CMPPROTO`, `LOP_FASTPCALL`,
   `LOP_NEWCLASS`) that the client's interpreter dispatches on.
2. Yes, they re-encode opcodes after compiling, with a per-build 256 byte table. The rule seen in
   every sample, and confirmed against this client's own encoder, is
   `stored = table[(canonical * 227) & 0xFF]`.
3. Both ownership models exist: own VM (YuB-X as archived) and own compiler feeding the **engine**
   loader (the same codebase's newer cut declares `LuaVMLoad` as a function pointer). Hooking the
   engine VM is used too, usually only for `luaD_throw` / `luau_execute`.
4. Our current encoder is wrong in both of its branches. This is provable offline with the dump, and
   it explains the int 29h fail-fast better than the "opcode direction" theory did. See section 2.3.

## 1. Which Luau source/version an executor uses for a given build

### 1.1 What the client contains

The client has no compiler (see `REAL-EXECUTION-PATH.md` section 1). It only has:

- a deserializer, 0x25781D0, that accepts version bytes 3..14 (`v == 0` means "error text follows",
  `v == 100` is the `LBC_VERSION_CLASSES` escape hatch),
- an interpreter, Luau_Execute at 0x258E0C0, with its own opcode numbering,
- the bytecode container paths (raw, 8 byte tag, RSB1 + zstd).

Upstream Luau today declares `LBC_VERSION_MIN = 3`, `LBC_VERSION_MAX = 14`, `LBC_VERSION_TARGET = 14`
in `Common/include/Luau/Bytecode.h`. The client accepting 3..14 means this build sits at the current
Luau revision family, not an older one. That is the first version pin an executor checks: the loader
gate is the ground truth for the *format* version, not a string in the binary.

### 1.2 What executors ship

A full Luau tree with `Ast`, `Bytecode`, `Common`, `Compiler`, `VM`, kept in the executor repo, and
patched to the client's opcode set. The archive has six of these trees, published per build:

| Archive path | What it is |
| --- | --- |
| `2758__0.741 luau/Luau` | tree labelled with executor version 0.741 |
| `2873__Luau/Luau`, `2874__luau library for latest/Luau`, `2877__Luau.zip/Luau` | trees republished for "latest" |
| `2972__updated luau for my pooks/luau` | republished for latest |
| `2973__Updated Luau for version-cec3ad5889b447cf/Luau` | **tree synced to one client build id** |
| `2975__Updated luau I updated it works I/Luau` | same, informal |

Those trees carry the Roblox-only opcodes, which is the tell that they are not upstream builds. The
naming convention ("Updated Luau for version-<buildid>") is the answer to "how do they obtain the
version matching the build": they do not derive it from binary strings, they keep a fork and
republish it per build, and the build id in the folder name is the pin.

Two further archive artefacts support this reading of the practice rather than the code:
`2875__luau-lifter.exe` (a bytecode lifter, single dumped image), and
`2966__...Unsupported Luau version requested...` (a note pointing at the error string executors use
to detect a version mismatch; the file is 303 bytes and unreadable as text, so it is cited as a lead
only, not as evidence).

### 1.3 How the match is actually established

Ordered by strength, this is what the sources show:

1. **Opcode count and opcode order of the build.** The interpreter's dispatch gives the exact opcode
   set. In this build, the dispatch byte table at 0x25A85C0 maps a stored opcode byte to a jump slot
   and marks invalid bytes with 94; there are 94 valid slots. That number is the size of the build's
   opcode set, and it must equal the tree's `LOP__COUNT`.
2. **The version byte the loader accepts.** 3..14 here, so a v13 tree cannot even be retargeted
   without lying about its version, and a v14 tree is the natural base.
3. **The per-build permutation table.** Its existence does not tell you the enum order, but its size
   (256) and its shape (a permutation) do confirm the shuffle model.
4. **The build's own encoder function.** See section 2.4. It is compiled against the same enum the
   interpreter uses, so its opcode-length switch fingerprints the enum.

Nothing in the sources shows a runtime string lookup of a "Luau version" in the client binary. The
version is a property of the *tree* (what it can emit) matched against a property of the *binary*
(what it can load and dispatch).

### 1.4 What we have locally

| Tree | Bytecode version | Real opcodes | Roblox ops | Notes |
| --- | --- | --- | --- | --- |
| `iso/Luau` | `LBC_VERSION_MAX = 14` | 91 (0..90, last `LOP_NEWCLASS`) | yes, 83..90 | newer, matches the loader gate |
| `module/Dependencies/Luau2` | `LBC_VERSION_MAX = 13` | 90 (0..89), no `LOP_FASTPCALL` | yes, 83..89 | the ported LunarModule vendoring, older |

The client has 94 slots. `iso/Luau` covers canonical 0..90, so three canonical opcodes (91..93) exist
in the client that no tree here knows. That is harmless only if new opcodes are appended at the end,
which is the convention this evidence supports: canonical 65 decodes to `LOP_PREPVARARGS` and 70 to
`LOP_CAPTURE` in both our tree and the client's decoder, so the shared prefix is aligned (section 2.2).
The moment the client inserts an opcode before 91 instead of appending it, the whole tail shifts and
the validation in section 4 catches it.

## 2. The opcode encoding table

### 2.1 Three tables, three roles

All three are static in `.rdata` in this build.

| RVA | Size | Role | Evidence |
| --- | --- | --- | --- |
| 0x72C97B0 | 256 | **encoder** table, indexed by `(canonical * 227) & 0xFF` | it is the table the client's own encoder reads (0x4390290), and it is what our working module rule used on the old build |
| 0x72C98B0 | 256 | **decoder** table, indexed by the stored byte, returns canonical | it is the exact inverse of the composed encoder, 256/256 |
| 0x25A85C0 | 245 | dispatch map, indexed by `stored - 10`, value is a jump slot 0..93, 94 means invalid | its valid-byte set is exactly the set the encoder produces |

Earlier notes called 0x72C98B0 "purpose unresolved" and treated 0x72C97B0 as the decoder. Both
readings are wrong, and the mix-up is what made the direction question look undecidable.

### 2.2 Proof, offline, from the dump

Reproduce with `out/dump/host-52320.pe` (flat image, file offset equals RVA):

1. `T = bytes[0x72C97B0 .. +256]`, `T2 = bytes[0x72C98B0 .. +256]`, `D = bytes[0x25A85C0 .. +245]`.
2. `S = { b : D[b - 10] != 94 }`, the set of stored opcode bytes the dispatch accepts. `|S| = 94`.
3. `T[(i * 227) & 0xFF] == inverse(T2)[i]` for **all 94** canonical values i in 0..93. Exact match.
4. Round trip `T2[T[(i * 227) & 0xFF]] == i` for **all 94**. Exact match.
5. `T[(i * 227) & 0xFF] ` is dispatch valid (`in S`) for **93 of 94** canonical values. The single
   exception is canonical 70, `LOP_CAPTURE`, which is a compile-time pseudo-op the final bytecode
   never contains. That is the expected shape, not a defect.
6. Exactly one byte in `S` is not produced by any canonical value (156). `T2[156] = 94`, which is the
   invalid marker. Treat it as a reserved slot, not an opcode.
7. Semantic cross-check: a real engine chunk's first opcode byte is 0x3E. `T2[0x3E] = 65`, which is
   `LOP_PREPVARARGS` in our enum, i.e. the main chunk prologue. The encoder agrees:
   `T[(65 * 227) & 0xFF] = 0x3E`. Both directions land on the same, semantically correct opcode.

Two independent routes (the client's own encoder, and the dispatch map's valid set) agree, and the
decoder table is the mathematical inverse. There is no remaining ambiguity about the direction. The
stored byte is the encoded byte, and the encoded byte is `T[(canonical * 227) & 0xFF]`.

### 2.3 The bug in our current encoder

`module/generated/opcode_table.inc` ships four arrays. Against the dump:

| Array | What it is | Verdict |
| --- | --- | --- |
| `kOpcodeTableRaw` | the 256 bytes at 0x72C97B0, byte identical to the dump | correct bytes, but must be indexed by `op * 227`, not by `op` |
| `kOpcodeDecode` | same bytes, labelled "canonical = raw[encoded]" | **wrong label**, it is not the decoder; the decoder is 0x72C98B0 |
| `kOpcodeEncodeByCanonical` | the stride-1 inverse of 0x72C97B0 | **wrong encoder**, differs from the correct value in 94 of 94 canonical slots |
| `kOpcodeLegacyMultiplyIndex` | `raw[(op * 227) & 0xFF]` | **this is the correct encoder**, currently described as "not the inverse, for comparison only" |

`module/RBX/execution/execution.cpp` picks between `kOpcodeTableRaw[op]` and
`kOpcodeEncodeByCanonical[op]` via `Shared::RawOpcodeDirection`. Neither branch is
`raw[op * 227]`, so the P2 probe was not a test of the two real directions, it was two different
wrong encoders. That is consistent with what P2 recorded: direction A's first stored byte was 0x41
and direction B's was 0xC3, while the correct first byte for a `PREPVARARGS` prologue is 0x3E.
0x41 is not in the dispatch valid set at all, and 0xC3 is valid but decodes to an unrelated opcode,
which is exactly the "wrong semantics, default case" symptom.

The fix is one line, and it is the array the file already contains.

### 2.4 How the table is extracted per build

Three routes, all seen in practice, ordered by robustness:

1. **Call-site shape in the interpreter, then live read.** The old module's known table RVA is still
   referenced by the old decrypted `.text`, which gives 36 sites of the form
   `mov edx, imm; lea rcx, [table]; call helper` where the helper is `lea rax,[rdx+rcx]; ret`.
   Masking the two displacement fields finds the same 36 sites in the new image, 26 of which converge
   on 0x72C97B0. Read 256 bytes. This is how W15 found it, and it survives a re-shuffle.
2. **The client's own encoder function.** 0x4390290 (107 bytes, one call ref at 0x64E304C) is the
   reference implementation: `movzx r8d, r9b` (opcode), `imul eax, r8d, -1Dh` (that is, times 227),
   `movzx ecx, al`, `movzx eax, byte [rcx + r11 + 72C97B0h]`, `or eax, r9d`, `mov [rdx], eax`.
   It contains the multiplier and the table RVA in one function. If a future build renames or moves
   everything else, this function is still the oracle: read the multiplier and the RVA from it.
3. **Read the table from a process, at attach time.** This is what YuB-X does
   (`Offsets::OpcodeLookupTable = REBASE(...)` and a byte pointer dereference inside
   `BytecodeEncoder::encode`), and the zread analysis of that repo calls out the reason: the table is
   read from live memory so the executor survives Roblox re-shuffles without a rebuild. The cost is
   that the table must be readable before the first compile, so offset discovery moves into the
   injector.

Per-build churn, for planning: in the archive, one YuB-X copy uses
`OpcodeLookupTable = REBASE(0x6f67bf0)` and another, newer copy uses `REBASE(0x5E47F90)`, while
both keep the multiplier 227 in the encoder. So the table RVA and the table contents change per
build, the multiplier has been stable across the builds sampled here, and the multiplier still has to
be read from the binary rather than assumed.

## 3. Do executors hook or replace the engine VM?

Three patterns, all present in the material.

### 3.1 Own VM, engine state (YuB-X as archived, LunarModule)

`2700__YuB-X Roblox Executor/YuB-X-Module/Exploit/Execution/Execution.cpp`:

- `lua_newthread` on the engine's `lua_State` obtained from ScriptContext,
- `luaL_sandboxthread`, then `SetThreadCapabilities(thread, 8, MaxCapabilities)`,
- `Luau::compile` with a `BytecodeEncoder` subclass,
- `luau_load` from **their own** tree, not the engine's,
- `SetProtoCapabilities(cl->l.p, ...)` walks the whole proto tree and stamps `Proto::userdata`,
- `task.defer` + `lua_pcall` so the scheduler resumes the closure.

Because their interpreter and deserializer are the same tree, the opcode numbering is internally
consistent, and the encoding step exists so that the Proto they hand to shared machinery (GC, hooks,
`getscriptbytecode`, any engine helper that rewrites instructions) carries this build's stored bytes.
Their tree also mirrors Roblox's Proto field obfuscation with `VMValue0..4` wrappers
(`Roblox/Encryptions.hpp`, `EncryptionsHelper.hpp`: `PROTO_SOURCE_ENC VMValue2`,
`PROTO_LINEINFO_ENC VMValue3`, `PROTO_USERDATA_ENC VMValue2`, and so on). That is not optional
decoration: without those wrappers the Proto fields their VM writes are unreadable to the engine and
vice versa.

This is the pattern our module currently follows, and it is the pattern that produces the int 29h
class of failure: their own `luau_load` decodes stored bytes with their own tree's rules, so if the
tree and the table disagree, the interpreter's default case fires.

### 3.2 Own compiler, engine loader

The newer YuB-X copy (`1621__yubx update for latest`) adds exactly the piece we need:

```cpp
using LuaVMLoad_t = int(__fastcall*)(lua_State* thread, void* bytecode, const char* chunkName, int env);
const uintptr_t LuaVMLoad = REBASE(0x1e63cd0);
```

In that cut `ExecuteScript` still calls their own `luau_load`, so the engine loader entry is prepared
but unused. Read as intent, it is the canonical shape for a build with no compiler: compile and encode
outside, then let the engine's deserializer build the Proto and the engine's interpreter run it. That
removes the struct-layout and Proto-encryption risk in one move, because the engine writes its own
Proto. The parent document already spells out that call sequence; this research only confirms the
pattern is what executors migrate to when a leak is updated.

### 3.3 Hooking the engine VM entry points

LunarModule (the base under `module/`) redirects `luaD_throw` and `luau_execute` into the client so
the engine's error machinery and scheduler are used while the compiler and deserializer stay local.
Public tooling does the same thing more aggressively: LinusWare is described as a "reverse engineered
execution engine for Roblox/Luau with VM hooking, opcode remapping, capability escalation and a UNC
script environment" (kitploit listing of `tekkenbugattii/LinusWare-Source-Code-Internal`). The
combination in that description, VM hook plus opcode remapping, is the same split: hook the entry
points you cannot reimplement (throw, resume, execute), keep your own compiler, and remap opcodes so
your bytecode is acceptable to whatever runs it.

Hooking the interpreter to accept *canonical* opcodes is possible in principle and nobody in this
material does it. It would mean patching the dispatch table per opcode at runtime and fighting the
in-place instruction rewrites the interpreter performs, for no benefit over encoding once at compile
time.

### 3.4 Bytecode conversion, no compilation in the client

The decompiler side of the ecosystem is the inverse of the encoder: read `T2[stored]` to recover
canonical opcodes, then lift. `2875__luau-lifter.exe` and `2525__decompiler.exe` in the archive are
that workflow. It confirms the direction once more: a lifter that expects *canonical* opcodes in the
chunk cannot read a real chunk unless it first applies the decode table, and real chunks are stored
bytes.

## 4. The known-good pipeline

Source to running script, with the validation signal at each step. Steps 1..5 are offline, 6..9 need
a client.

1. **Pick the tree.** A Roblox-patched Luau whose `LBC_VERSION_MAX` is at least the loader's accepted
   maximum, whose opcode count matches the build's dispatch slot count, and whose enum prefix is
   verified against the build's decoder.
   Signal: `LBC_VERSION_MAX >= 14` and `LOP__COUNT <= 94` with an exact prefix match.
2. **Compile with the right options.** YuB-X's set is the reference for Roblox fidelity:
   `debugLevel = 2`, `optimizationLevel = 1`, `mutableGlobals = {Game, Workspace, game, plugin,
   script, shared, workspace, _G, _ENV}`, `vectorLib = "Vector3"`, `vectorCtor = "new"`,
   `vectorType = "Vector3"`. Optimization 2 enables inlining and blurs stack traces that error
   reporting depends on.
   Signal: compile returns a blob whose byte 0 is 14 and byte 1 is 3.
3. **Encode opcodes.** `stored = T[(canonical * 227) & 0xFF]`, stepping `i += getOpLength(op)` so AUX
   words are skipped. Implemented through `Luau::BytecodeEncoder::encode`, which the builder calls on
   the finished instruction array.
   Signal: every emitted opcode byte is in `S` (dispatch valid), and `T2[stored]` returns the enum
   value that was emitted. Both checks are offline and exact.
4. **Never emit `LOP_CAPTURE`.** It is canonical 70, and 70 is the one canonical value whose encoded
   byte is not dispatch valid. If a build's compiler ever leaves it in the stream, the interpreter
   takes the default case. The stock compiler lowers it, so this is a guard, not a fix.
   Signal: a post-compile scan for canonical 70 finds zero instructions.
5. **Wrap the chunk if needed.** Raw chunk is fine for normal scripts. The 8 byte tag
   (`52 7A 10 4A 5B 32 09 E0`) and the RSB1 + zstd container are alternatives, and the client has its
   own writer at 0x428D4C0 if a chunk ever has to go through the compressed path. Chunk names should
   start with `=` so error text does not treat them as file references.
   Signal: loader status 0 and a closure on top of the thread stack.
6. **Create the thread on the engine state** and let it inherit `RobloxExtraSpace`. Probe
   `thread->userdata` first; if it is null, copy the pointer from the parent state, then set identity
   and capabilities.
   Signal: non-null `userdata`, identity 8, capabilities `MaxCapabilities`.
7. **Call the engine loader** `LuaVMLoad(L, &view16, "=Chunk", 0)` inside SEH. Status 0 means success.
   Signal: status 0, closure at the top of the stack, and `cl->l.p` readable.
8. **Stamp capabilities on the proto tree**, walking `p->p[]`.
   Signal: `cl->l.p->userdata` non-null before the first resume.
9. **Resume through the scheduler** (`task.defer` or the pending script path), not with a bare
   `lua_pcall` on a raw thread.
   Signal: the chunk prints, yields and resumes, and a capability gated call
   (`game:GetService("Players")`) does not raise the "lacking capability" text at 0x7282060.

Failure signatures, in the order they are likely:

- **int 29h fail-fast in the interpreter default case**: stored bytes are not dispatch valid, i.e. the
  wrong encoder branch. This is our current state.
- **Loader status non zero, error text**: version byte or container wrong, or the blob is empty
  (empty is not a no-op, it throws).
- **Loads and runs but every instance method is locked**: thread identity or capabilities not set, or
  `userdata` was inherited as null and the setter silently returned.
- **Crashes inside the first instance call or in GC**: Proto layout or Proto field obfuscation
  mismatch, which is the risk the engine loader removes.

## 5. Recommendation for this module

**Tree: `iso/Luau`, not `module/Dependencies/Luau2`.**

- `iso/Luau` is at bytecode 14, which is what the loader accepts and what upstream targets today;
  `Luau2` is at 13 and would need a deliberate version lie to load.
- `iso/Luau` has `LOP_FASTPCALL` and 91 opcodes; `Luau2` has 90 and is missing it. The client has 94
  slots, so the newer tree is strictly closer.
- `iso/Luau` already produces the object files under `iso/` that IsoVM is built from, so the module
  can keep one compiler for both the compatibility path and the engine path.

**Encoder: use the multiply-indexed table, and delete the direction switch.**

```cpp
// correct for this build: stored = raw[(canonical * multiplier) & 0xFF]
const std::uint8_t encoded = generated_opcode::kOpcodeTableRaw[(Opcode * 227) & 0xFF];
data[i] = encoded | (data[i] & ~0xFFu);
```

Keep 227 as a named constant with the note that it comes from `imul` at 0x43902AE and must be
re-read per build. Point `kOpcodeEncodeByCanonical` at the same formula or drop the array, and fix
the header comment in `opcode_table.inc` that currently says the multiply rule is the wrong one. Add
`kOpcodeDecodeTable` for 0x72C98B0 if a decoder is ever needed (decompiler work, bytecode inspection),
because 0x72C97B0 is not it.

**Alignment procedure per build**, in this order, all offline first:

1. Read `T` at the encoder's table RVA and the multiplier from the encoder function (0x4390290 in
   2c6fd5e0). Do not assume the RVA or the multiplier; both are build data.
2. Read `D` at the dispatch map and compute `S`. `|S|` is the build's opcode count.
3. Assert: every canonical index our tree can emit maps into `S`, and `T2[T[(i*M)&0xFF]] == i`.
   Any failure is an enum drift, and the failing index tells you where the client inserted an opcode.
4. Only then run anything live. The live run then verifies capabilities and scheduling, not the
   encoding, because the encoding is already proven.

**Risks that remain, stated plainly:**

- Enum drift past 90. The client has 94 slots and no tree here covers 91..93. Appending is the
  convention this evidence supports (`PREPVARARGS` and `CAPTURE` land where they should), but the
  three unknown opcodes are unverified. If a build inserts instead of appends, step 3 catches it.
- The 0x25A85C0 map is one of two interpreter copies (the other cluster is around 0x259Bxxx). One
  byte, 156, is valid there but decodes to the invalid marker. Do not treat 156 as an opcode.
- Madium. The installed client is a Madium hyperion-emulator build, so the Luau, the table and the
  dispatch are Madium's, not Roblox's. Every RVA and every table byte must come from that binary,
  which is what `tools/offsetctl` and the live table probe already do. Never copy a table from a
  public executor for this client.
- Proto capabilities. The engine loader builds the Proto, so `Proto::userdata` starts as the loader
  left it. Stamp it after load, before the first resume, or instance methods will gate on nil.

## 6. Sources

Primary, archived executor source (local, read only, never executed):

- `<archive>/games/roblox/2700__YuB-X Roblox Executor/YuB-X-Module/Exploit/Execution/Execution.cpp`
  (BytecodeEncoder with `Opcode * 227`, own `luau_load`, `task.defer`)
- `.../YuB-X-Module/Exploit/TaskScheduler/TaskScheduler.cpp` (`lua_newthread`, identity 8,
  `SetProtoCapabilities`)
- `.../YuB-X-Module/Roblox/Encryptions.hpp` and `EncryptionsHelper.hpp` (Proto field obfuscation)
- `.../YuB-X-Module/Roblox/Offsets.hpp` (`OpcodeLookupTable = REBASE(0x6f67bf0)`)
- `<archive>/games/roblox/1621__yubx update for latest/yub-x-updated-main/YuB-X-Module/Roblox/Offsets.hpp`
  (`LuaVMLoad = REBASE(0x1e63cd0)`, `OpcodeLookupTable = REBASE(0x5E47F90)`)
- `.../2973__Updated Luau for version-cec3ad5889b447cf/Luau`, `2758__0.741 luau/Luau`,
  `2874__luau library for latest/Luau`, `2975__Updated luau I updated it works I/Luau` (trees pinned
  per build)

Public documentation and write-ups:

- YuB-X public repository: https://github.com/vuxqzofx/YuB-X-Public
- DeepWiki, embedded Luau VM: https://deepwiki.com/vuxqzofx/YuB-X-Public/6-embedded-luau-vm
- DeepWiki, script execution pipeline: https://deepwiki.com/vuxqzofx/YuB-X-Public/5.3.2-script-execution-pipeline
- DeepWiki, memory offset system: https://deepwiki.com/vuxqzofx/YuB-X-Public/5.2.1-memory-offset-system
- zread, Luau compilation and opcode encoding: https://zread.ai/itz-vuxqzo/YuB-X-Public/7-luau-compilation-and-opcode-encoding
- Upstream Luau bytecode definition: https://raw.githubusercontent.com/luau-lang/luau/master/Common/include/Luau/Bytecode.h
- Luau repository: https://github.com/luau-lang/luau
- REWiki, Luau bytecode format: https://reverseengineering.wiki/index.php/Format:Luau_bytecode
- REWiki, Luau library identification: https://reverseengineering.wiki/index.php/Library:Luau
- LinusWare (VM hooking plus opcode remapping), listing: https://kitploit.com/es/tools/github/tekkenbugattii/linusware-source-code-internal
- CompletedExecutorSrc write-up on bytecode compilation and encoding:
  https://zread.ai/nildadevalt/CompletedExecutorSrc/8-luau-bytecode-compilation-and-encoding

Local evidence used for the arithmetic in section 2:

- `out/dump/host-52320.pe` (flat image, offsets equal RVAs)
- `module/generated/opcode_table.inc`
- `out/live/opcode-table.bin`, `out/live/opcode-table-probe.log`
- `docs/IDA-VERIFY.md` (encoder function 0x4390290, table RVAs, second permutation)

Forum coverage note: an UnknownCheats search for opcode and bytecode encoder material returned no
hits in the local index and the native forum search requires a login, so no forum thread is cited
here. Everything above is either archived source, the local binary dump, or public documentation.

## 7. Open questions

1. The three canonical opcodes 91..93 that the client has and our tree does not. Identify them from the
   interpreter handlers behind dispatch slots for those bytes, or from a newer Roblox Luau tree. Until
   then, never emit anything past 90 and rely on step 3 of the alignment procedure.
2. Byte 156 in `S`. It decodes to the invalid marker 94. Probably a reserved slot for the second
   interpreter copy. Harmless while the compiler never emits it.
3. Whether the two interpreter clusters (0x258Exxx, 0x259Bxxx) really share one dispatch map, or
   whether the second copy carries its own with a one entry difference. The 156 anomaly is the only
   hint. Resolve by reading the second cluster's table reference.
4. Type encoding version. We emit 3 and the loader accepts 1..3 (upstream `LBC_TYPE_VERSION_MAX = 3`).
   Not probed against this build; if a load fails after the opcode fix, this is the second suspect.
