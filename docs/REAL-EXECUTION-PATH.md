# Real execution path: how the engine compiles and runs a script

Client: version-2c6fd5e09aaf4cfa, dump out/dump/host-52320.pe (flat image, file offset == RVA).
IDA imagebase 0x7FF658180000, so live address = base + RVA. All RVAs below are image RVAs.
Status: offline research only. Nothing here was executed against a live client.

## 1. Verdict

There is no Luau source compiler in this client build. No bytecode encoder either. The engine
consumes bytecode that was produced somewhere else (server side / Studio), wraps it in a small
container, deserializes it into a Proto with its own loader, and runs it through its own
interpreter.

Evidence, in order of strength:

1. The Studio-facing compile entry is a stub in this build. RVA 0x58B78E0 builds a failure
   result whose message is the literal at 0x7549E58: "compilation is unsupported on client
   builds". It has exactly one caller (0x58B8850). It never touches the Luau parser.
2. The script load pipeline never calls the parser or any compiler code. Every engine function
   that hands bytecode to the loader (list in section 4) has a call graph that stays inside
   Luau VM/deserializer RVAs (0x254xxxx to 0x25Axxxx). The parser lives at 0x252E3D0 to
   0x254Axxx and is reached only from non-script code (see point 3).
3. The parser strings at 0x72C8000 to 0x72C9400 are shared with the animation graph expression
   language, not with scripts. RVA 0x2D12130 (5,683 bytes) calls the parser entry points
   0x2545250 / 0x25462D0 / 0x25492A0 and carries the strings "LuauExpression::evaluate" and
   "expression failed to parse". That is the only consumer of the parser in the image. It
   evaluates the AST directly; it does not emit bytecode.
4. The opcode decode map at 0x72C97B0 (256 byte permutation, live verified) has no inverse
   anywhere in the image. A full-image scan for the exact inverse byte sequence returns zero
   hits, and the inverse is not derivable from the multiplication rule. An in-process compiler
   would have to own that inverse. Nothing does.

Consequence for our module: source text has to be compiled outside the client (the iso/Luau tree,
which the module already does), the resulting chunk has to be re-numbered into this build's
opcode space, and it should then be handed to the ENGINE loader at 0x4123AB0 instead of our own
`luau_load`, so the Proto is built by the same code that the engine interpreter expects.

## 2. Container formats accepted by the engine loader

The loader first normalizes the blob in 0x41236A0 (RVA, 1,038 bytes). Three shapes are accepted.

### 2.1 Raw Luau bytecode

```
byte 0        : Luau bytecode version
byte 1        : type encoding version
byte 2..      : standard Luau chunk (string table, protos, main proto)
```

Version gate in the deserializer at 0x2578280:

```
v = blob[0];
if (v == 0)            -> error path ("%s%.*s" message, source name + detail)
if ((uint8_t)(v - 3) <= 0x0B)  -> accepted        // 3 .. 14 inclusive
if (v == 0x64)                 -> accepted        // 100, escape hatch
else                   -> error
```

So any version in 3..14 works. A one byte version bump is not a blocker.

### 2.2 8 byte envelope

```
52 7A 10 4A 5B 32 09 E0   (qword tag at 0x6A353A0)
then the raw chunk from 2.1
```

The loader strips the 8 bytes and continues. The tag is only ever COMPARED in the image, never
written, which is another hint that this blob arrives pre-packed from outside the build.

### 2.3 "RSB1" container with optional zstd

Used for large scripts. Layout after de-obfuscation:

```
+0x00  u32 checksum over the payload (verified with 0x7FF65AF96B00(ptr, size, 42))
+0x04  u32 decompressed size, or 0 when the payload is stored uncompressed
+0x08  payload
```

If the size field is non zero the payload at +8 must start with the zstd frame magic
28 B5 2F FD and is decompressed with 0x7FF65A38B4D0(dst, size, src, srcSize). The first four
header bytes are stored XORed with "RSB1" and biased by `- 41*i` per byte, and the four byte
"RSB1" magic is 0x31425352 when stored plainly.

There is also an in-process writer for this container at 0x428D4C0 (3,453 bytes): it writes the
"RSB1" dword, the size dword, and either a verbatim copy or a zstd frame. That is the engine's own
packer, usable if a chunk ever needs to go through the compressed path.

## 3. The loader: LuaVMLoad at 0x4123AB0

Function range 0x4123AB0 to 0x4127C67 (16,823 bytes). This is the Roblox equivalent of
`luau_load` plus container handling.

```c
int __fastcall LuaVMLoad(lua_State* L,          // rcx, target state
                         const StringView* blob, // rdx, {const char* data; uint64 size;}
                         const char* chunkName,  // r8, e.g. "=Lunar"
                         int env);               // r9d, 0 from every in-engine call site
```

Verified call sites, all of which pass env = 0:

| Call site | Caller |
| --- | --- |
| 0x4123C1B | inside 0x4123AB0 itself (format variants) |
| 0x41D9842 | loadstring builtin, 0x41D93E0 |
| 0x41E02F9 | loader facet, 0x41DF290 |
| 0x41E95D3 | ModuleScript require, 0x41E7B90 |
| 0x41EAAD7 | ModuleScript require, 0x41E9D80 |
| 0x41EDC71 / 0x41EF3A1 | module cache path, 0x41EBF10 |
| 0x41F9970 | ScriptContext::startScript, 0x41F79E0 |
| 0x428787D | coverage path, 0x4287420 |

Return value: 0 on success, which leaves the closure at the top of L's stack. Non zero is an
error status; the callers pop two stack slots and report through 0x41375600. An empty blob
(size 0) is not a no-op: the loader calls 0x4122AA0, which ends in luaD_throw.

Inside, the loader builds a reader context on the stack and calls the deserializer 0x25781D0 at
five sites (0x4123C1B, 0x412496E, 0x412557F, 0x4126241, 0x4126E99), so there are five format
branches after normalization.

### 3.1 Deserializer 0x25781D0

```c
void __fastcall luaU_Load(lua_State* L, ReaderCtx* ctx);   // rcx = L, rdx = ctx
```

Reader ctx layout as read by the function:

| Offset | Field |
| --- | --- |
| +0x18 | error reporting handle (address is taken, passed to the "%s%.*s" reporter) |
| +0x30 | chunk name (const char*) |
| +0x38 | bytecode data (const uint8*) |
| +0x40 | bytecode size (u32) |
| +0x48 | env (int) |

The first thing it does is read `ctx->data[0]` as the version byte and apply the gate in
section 2.1. It does not rewrite opcode bytes: nothing in 0x25781D0 references 0x72C97B0.

### 3.2 Opcode map, direction

0x72C97B0 is a 256 byte permutation, live verified, raw bytes in
module/generated/opcode_table.inc. 18 direct data references, all inside the two interpreter
clusters (0x258Exxx, 0x259Bxxx). Each site does:

```
mov  edx, imm            ; fixed per-opcode constant
lea  rcx, [0x72C97B0]
call 0x2576AE0           ; lea rax,[rdx+rcx]; ret  => rax = table + imm
movzx eax, byte [rax]    ; table[imm]
...
mov  ecx, [r15-8]        ; current instruction word
and  ecx, 0xFFFFFF00
or   ecx, eax
mov  [r15-8], ecx        ; patch the opcode byte in place
```

So the interpreter itself consults the table and, for the opcodes that go through that block,
rewrites the instruction byte to `table[byte]`. That is consistent with
`canonical = raw[encoded]`, i.e. the chunk fed to the loader must already be in this build's
numbering. The inverse used by our encoder is verified to be the exact mathematical inverse of
the live table (kOpcodeEncodeByCanonical[i] == index_of(i) in kOpcodeTableRaw, checked byte by
byte, 0 mismatches, both permutations of 0..255, exactly 1 fixed point).

This is still the single biggest unproven assumption: see section 8.

## 4. The run paths

All of these take a Script instance plus a ScriptContext, or a lua_State, and are identified by
the string literals they carry, which is how they were named here. Only the ones marked verified
were read at instruction level.

| RVA | Candidate role | Evidence | Confidence |
| --- | --- | --- | --- |
| 0x41F79E0 | ScriptContext::startScript | `Running Script "{}"`, `[FLog::ScriptContext] Running script %p`, `startScript re-entrancy has exceeded 3`; loads at 0x41F9970 | high |
| 0x41D21D0 | ScriptContextResume | docs match, 4,276 bytes, calls the pending-script helper | medium |
| 0x41D3540 | pending script setup | `[FLog::ScriptContext] Pending script name: %s`, called from 0x41D21D0 | high |
| 0x41DDF80 | LoaderFacet::addScript | `[FLog::ScriptContextAdd] LoaderFacet::addScript -- %s` | high |
| 0x41DF290 | LoaderFacet::removeScript | `Exception thrown while erasing Lua refs`, `ScriptContext is no longer available` path | medium |
| 0x41E9D80 | ModuleScript require wrapper | `oldResult, moduleRef = ...\nnewResult = require(moduleRef)\n`, `Not enough stack space to reload module script`, `runtime error: %s`, `syntax error: %s` | high |
| 0x41EBF10 | module cache / malicious check | `ModuleScript %s detected as malicious`, `Unexpected type in script compilation cache.` | medium |
| 0x41D93E0 | the `loadstring` builtin | `loadstring() is not available in RobloxScript context`, `loadstring_count`, `Attempted to call require with invalid argument(s)` | high |

The important correction to the existing notes: 0x41D93E0 (`loadstring`) does NOT compile. It
takes the string value, hands it straight to 0x4123AB0 and returns the closure. In this build
`loadstring` is a bytecode injector, not a source compiler. That is independent confirmation of
section 1.

GetLuaStateForInstance at 0x412F350 (90 bytes) is the state getter:

```c
lua_State* __fastcall GetLuaStateForInstance(uintptr_t scriptContextFacet);
// reads state dword at +0x15E8, throws "Invalid Facet Access" if >= 3,
// then returns *(u64*)(*(u64*)(facet + 0x188) + 0x288) XOR that pointer  (obfuscated slot)
```

It ignores rdx and r8. The module currently passes identity and script out pointers that are never
written. Those have to come from RobloxExtraSpace instead, see section 5.

## 5. Required state for a real-context run

lua_State layout is confirmed at the RVAs in docs/ABI-FINDINGS.md and matches
module/Dependencies/Luau2/VM/src/lstate.h (sizeof 136, userdata at 0x38).

```
lua_State + 0x38  RobloxExtraSpace*   (never null on an engine script thread)
  + 0x18  shared_ptr<RbxShared>       (scriptContext + scriptVmState live behind this)
  + 0x48  uint64 identity             properties/texture access gate
  + 0x58  ScriptContext*              used for error reporting and require resolution
  + 0x68  weak_ptr<Script>            the `script` global and named errors
  + 0x80  uint64 capabilities         bitmask checked by instance methods
  + 0x88  weak_ptr<Instance>          instance defining capabilities
  + 0x98  weak_ptr<Actor>             parallel Luau actor
```

Capabilities are also attached per Proto, not only per thread: `Proto::userdata` (offset 0x38 in
lobject.h) is a `uint64_t*` capability array, and the module walks the proto tree to stamp it
(`task_scheduler::SetProtoCapabilities`). That is the right shape; the engine's own loader leaves
it to the spawn path to fill in.

Identity values seen in this codebase: 8 with MaxCapabilities for the executor context
(closures.hpp treats 8 as "ours"), and the engine's own game scripts use the low identities
(2 for a game script). Identity 8 is above every instance method gate we exercise, so it is the
right choice for the executor thread.

## 6. Minimal call sequence for the injected module

Recommended shape. The key change against the current `Execution::ExecuteScript` is step 6:
load through the engine loader instead of our statically linked `luau_load`, so the Proto is
built by the exact code the engine interpreter was compiled against.

```c
using LuaVMLoad_t = int(__fastcall*)(lua_State*, const void* view16, const char* name, int env);

// 1. state
lua_State* L = GetLuaStateForInstance(scriptContext);          // 0x412F350
if (!L) return;

// 2. thread, on the main state so it shares global_State
lua_State* L2 = lua_newthread(L);
if (!L2) return;
lua_pop(L, 1);                        // keep only our handle

// 3. identity and capabilities. Probe first: if lua_newthread did not inherit
//    RobloxExtraSpace, copy the pointer from L (or from a live script thread).
if (!L2->userdata) L2->userdata = L->userdata;
if (L2->userdata) {
    L2->userdata->identity     = 8;
    L2->userdata->capabilities = MaxCapabilities;
    L2->userdata->scriptContext = (ScriptContext*)scriptContext;   // +0x58
}

// 4. compile offline (iso/Luau) with the encoder, see section 3.2
std::string bc = Execution::CompileScript(source);            // already encodes opcodes

// 5. name the chunk (the engine passes this into the reader ctx at +0x30)
struct { const char* data; uint64_t size; } view{ bc.data(), bc.size() };

// 6. engine load: closure lands at the top of L2
int st = ((LuaVMLoad_t)(base + 0x4123AB0))(L2, &view, "=Lunar", 0);
if (st != 0) { /* pop 2, report */ return; }

// 7. capabilities on the proto tree
Closure* cl = clvalue(luaA_toobject(L2, -1));
SetProtoCapabilities(cl->l.p, &MaxCapabilities);

// 8. run. Either hand it to the scheduler so yields work, or resume directly.
lua_getglobal(L2, "task");
lua_getfield(L2, -1, "defer");
if (lua_isfunction(L2, -1)) {
    lua_remove(L2, -2);
    lua_insert(L2, -2);
    lua_pcall(L2, 1, 0, 0);           // scheduler resumes the closure later
} else {
    lua_pop(L2, 2);
    lua_pcall(L2, 0, 0, 0);
}
```

Notes that matter:

- Do not call `Luau_Execute` (0x258E0C0) directly on a Proto built by our own deserializer unless
  every struct in Luau2 matches the client exactly. That is the path that produced the int 29h
  failure. The engine loader removes that class of bug for the Proto layout; it does not remove
  the opcode numbering question.
- The engine's own spawn path also sets `userdata->script` (weak_ptr at +0x68). Without it
  `script` is nil inside our chunk and error messages have no name. Cheap to add later.
- Call the loader from a scheduler-safe place (the heartbeat job the module already drains), not
  from a raw thread while the VM may be running.
- Keep chunk names prefixed with `=` so the engine does not treat them as a file reference in
  error strings.

## 7. What the engine does end to end, for reference

1. A LocalScript or ModuleScript instance has a bytecode blob (network or module cache).
2. ScriptContext::startScript (0x41F79E0) or the require path (0x41E9D80, cache 0x41EBF10) or
   loadstring (0x41D93E0) calls 0x4123AB0 with that blob.
3. 0x4123AB0 normalizes the container (0x41236A0: 8 byte tag strip, or RSB1/zstd unwrap), then
   calls the deserializer 0x25781D0 with the reader ctx.
4. The deserializer validates the version byte and builds the Proto graph, pushing the closure.
5. startScript then binds the Script instance and the ScriptContext into the thread's
   RobloxExtraSpace, sets identity/capabilities, and the scheduler (0x41D21D0 resume, 0x41D3540
   pending script) drives it.
6. Instance methods called from the script check `L->userdata->capabilities` and
   `Proto::userdata`.

## 8. Open questions and risks

Ranked by how much they threaten the plan.

1. Opcode direction is still an assumption. Everything in section 3.2 says encoded input, but
   nobody has yet shown a real engine chunk decoding correctly under that map. If the direction is
   inverted, the fix is to build with the raw table instead of the inverse, i.e. flip which array
   `BytecodeEncoder` uses. This is a two run experiment (section 9, probe P2).
2. Luau revision drift. The module statically links its own Luau (Luau2, headers assert
   global_State 19664 or 19200, lua_State 136, CallInfo 48) but redirects luaD_throw and
   luau_execute into the client. Every struct between the two must agree byte for byte. The engine
   loader does not fix that for the interpreter's own bookkeeping (CallInfo, stack layout), only
   for the Proto.
3. `lua_newthread` inheritance of RobloxExtraSpace is unproven here. If userdata comes back null,
   `SetThreadCapabilities` silently returns and the script runs with identity 0, which looks like
   "everything is locked" rather than a crash. Probe P1 covers it.
4. startScript does more than the naked path: coverage, script-test hooks, malicious-module
   checks, and the Script instance binding. The naked path skips all of it. That is fine for our
   scripts, but services that consult `userdata->script` (error reporting, `Instance:GetFullName`
   in errors, require from our chunk) will see nil.
5. Calling the engine loader with a chunk that fails the version or container check can end in
   luaD_throw (0x2551BB0) inside the game's error machinery. Wrap the call in SEH, which the
   module already does elsewhere.
6. The 8-byte envelope tag and the RSB1 header are compared only, never produced, by the engine.
   If a future client build changes either, only the loader path is affected, not our compiler.

## 9. Probe plan for the parent (no live client touched here)

Offline, already done in this pass, no action needed:
- inverse check of kOpcodeEncodeByCanonical against kOpcodeTableRaw: passes, 0 mismatches
- image-wide scan for the inverse byte sequence: 0 hits, so the encoder is not in the client
- version gate 3..14 and 100 read from 0x2578280

Live probes, in this order. Each one is one script and one log line.

P1, thread state inheritance. Before any load, log
  `L->userdata` for the executor thread, and for a fresh `lua_newthread(L)`.
Pass condition: the fresh thread has non-null userdata with identity matching the parent. If it
is null, copy the pointer as in step 3 and re-check that identity 8 survives.

P2, opcode direction, the decisive one. Run the same two-line script twice from the same build:
  A) compile with kOpcodeEncodeByCanonical (current behaviour)
  B) compile with kOpcodeTableRaw instead (no inversion)
Whichever reaches `print` is the correct direction. Both use the ENGINE loader at 0x4123AB0 so the
only variable is the opcode byte mapping. Expected failure signature for the wrong one is the
int 29h fail-fast in the interpreter default case.

P3, proto capability stamping. After a successful load, log `cl->l.p` and `cl->l.p->userdata`
and confirm the capability array pointer is non-null before the first resume.

P4, identity gate sanity. From the running chunk, call one capability gated method
(`game:GetService("Players")` then `LocalPlayer`) and confirm no "lacking capability" error.
That string is at 0x7282060 and is the exact gate text.

P5, container path, only if a chunk ever exceeds the raw path. Feed the loader an
`RSB1 + size 0 + payload` blob and confirm status 0, then repeat with the zstd branch. Both are
optional; the raw path is what normal scripts use.
