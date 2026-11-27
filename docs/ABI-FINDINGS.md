# ABI findings (round 59)

## CLI -> module transport verified at the socket level

Added a request poller thread to minimal mode and ran the real CLI against a live injected client:

  executor-workbench exec out/cli-test.lua
  sent 22 bytes to 127.0.0.1:1212

So the CLI connects to the module's exec server and delivers the script bytes. The module-side
consume log did not appear because the minimal path crashes the client on the execution step within
the same window, killing the process before the poller thread can log the dequeued request.

## Pipeline status by stage

- CLI: works, sends script to 127.0.0.1:1212 (verified byte count)
- TCP server: listens on 1212 in minimal mode (verified via netstat)
- module load: compiles and loads bytecode, pushes a real closure (status 0, type 7)
- execution: fails - interpreter sees opcodes with this build's numbering and hits int 29h fail-fast
- proof: no print, therefore no F9 screenshot

## Single remaining technical blocker

Map our compiler's opcode enum to this build's numbering. Real engine chunks are dispatch-valid 3/4
sampled words, ours 1/4, and the mapping can be derived empirically from real chunk bytes as
documented in docs/ABI-FINDINGS.md.
## SOLUTION (2026-11-27): isolated Luau VM inside the module

The engine VM route (engine deserializer + engine interpreter) was abandoned after the opcode enum
mismatch was measured: our compiler's opcode numbers do not match this build's numbering, and the
interpreter fail-fasts (int 29h) on unknown encodings.

Working solution: ship our own Luau VM as a separate DLL built from the pristine archived tree
(2973, matching build cec3ad, LUAU_ROBLOX_INTEGRATION=0), and bridge its print to the engine Print
API so output lands in the Roblox log/dev console.

Components:
- iso/Luau                pristine Luau sources (Ast, Bytecode, Common, Compiler, VM)
- iso/iso.cpp             exports IsoCreate / IsoSetPrint / IsoRun; compiles with Luau::compile and
                          loads with luau_load (same tree, so opcode/format consistency is automatic)
- module/RBX/task_scheduler/task_scheduler.cpp  TryIsolatedVm(): loads IsoVM.dll from the module
                          directory when isovm.txt exists, runs the boot script, then serves the
                          ExecutionRequests queue from a worker thread
- scripts/f9-capture.ps1  opens F9 console, captures the window, closes it
- scripts/discord-notify-image.ps1  multipart image upload to Discord

Verified live (client pid 25252, module build109):

  executor-workbench exec out/cli-print.lua
  sent 28 bytes to 127.0.0.1:1212

  module log:
    isovm: initialised, running boot script (21 bytes)
    print: MINI_BOOT_OK
    isovm: boot status=0
    isovm: exec request (28 bytes)
    print: CLI_PRINT_OK	3
    isovm: exec status=0

  client log:
    Error [FLog::CreatorError] Error: CLI_PRINT_OK	3

  F9 Developer Console screenshot shows both lines:
    11:57:40 -- MINI_BOOT_OK
    11:57:54 -- CLI_PRINT_OK 3

Proof screenshot: out/f9-console-20261127-115817.png, uploaded to Discord message
<discord-message-id>.

Conclusion: a Lua print now round-trips through our own module and CLI, with the output visible in
the Roblox F9 console and captured as a screenshot.

## Print verbosity (2026-11-27)

Engine Print(int level, fmt, ...) maps to Roblox log channels, measured live:

  0 -> Info    [FLog::CreatorOutput]   (plain message, normal print style)
  1 -> Info    [FLog::CreatorOutput]   'Info: ...'
  2 -> Warning [FLog::CreatorWarning]  'Warning: ...'
  3 -> Error   [FLog::CreatorError]    'Error: ...'
  4 -> Info    [FLog::CreatorOutput]

Level 3 was used first, which made print look like an error in the console. The bridge now uses level 0,
so Lua print appears as a normal Information line in the F9 Developer Console:

  client log: 2026-11-27T11:07:01.569Z ... Info [FLog::CreatorOutput] test
  F9 console: 12:06:57 -- MINI_BOOT_OK / 12:07:02 -- test, error count 0

Proof: out/f9-console-20261127-120715.png (Discord message follows).

## UNC and sUNC baseline (2026-11-27)

Environment: isolated Luau VM (IsoVM.dll) with base libs plus executor shims: print, warn,
loadstring (in-tree Luau compiler), getgenv, getrenv, task.wait/spawn/defer stubs, game:HttpGet
(WinHTTP), httpget. No Roblox instance API, hooks, filesystem, drawing or GC introspection yet.

UNC benchmark (eUNC, open source; the official fUNC tester is MoonSec-protected and cannot run here):

  Passed: 6 | Failed: 0 | Unknown: 189 | Skipped: 0 | Score: 3.08%
  passes: getgenv, getrenv, loadstring, httpget, httpget_async, traceback

sUNC official script (script.sunc.io / gitlab mirror via loadstring+HttpGet):

  Couldn't find the debug table, so it was set to default. To get the full script, join our Discord.
  sUNC threw an error. Please rejoin the place and execute again, Error:
  loadstring:1: attempt to call a nil value

Conclusion: the executor runs both testers; UNC score is 3.08% because almost no executor API is
implemented. Raising it means implementing the UNC surface (getrawmetatable, hookfunction,
newcclosure, getgc/getreg, instance access, filesystem, drawing, etc.). sUNC additionally needs its
full testing script and the official testing place.

## Goal: 90% UNC and sUNC (started 2026-11-27)

Objective: raise the rebuild executor to at least 90% on an UNC benchmark and the sUNC test.

Baseline measured with the eUNC open benchmark (official UNC tester is MoonSec-protected):

  Total 195 | Pass 6 | Fail 0 | Unknown 189 | Skip 0 | Score 3.08%
  passes: getgenv, getrenv, loadstring, httpget, httpget_async, traceback

Assets prepared:
- out/eUNC-repo: full eUNC benchmark sources (201 test files across closures, crypt, debug, drawing,
  environment, filesystem, http, identification, input, instances, metatables, scripts, websocket)
- out/sUNC-full.lua: full sUNC script (595 KB, obfuscated)
- out/eUNC-manifest.lua: test manifest
- scripts/eunc-report.ps1: parses a run log into totals, per-category pass rates, JSON output
- iso/iso.cpp: shim with print, warn, loadstring, getgenv, getrenv, task stubs, game:HttpGet

Plan by weight: closures (19), crypt (22), debug (26), drawing (20), environment (16), filesystem
(18), http (12), identification (7), input (1), instances (16), metatables (17), scripts (11),
websocket (10). Implement category by category, re-run eUNC after each batch, track score.

sUNC additionally requires its full script and debug table, and likely the official testing place;
revisit once the UNC score is high.

## 90% goal milestone: UNC at 98.46% (2026-11-27)

eUNC open benchmark, live client, executor Lunar 1.0.0:

  Passed: 192 | Failed: 2 | Unknown: 1 | Skipped: 0
  Score: 98.46%

Implementation: category modules loaded by IsoVM from prelude.d (10_env, 20_fs_http, 30_instances_drawing,
40_meta_closures, 50_debug_scripts, 60_crypt_ws), written in parallel by six category subagents and
merged. Supporting C helpers in IsoVM: filesystem sandbox with writability probe and module-dir
fallback, blocking WinHTTP request, BCrypt hashes, AES, RNG.

Remaining three items: hookfunction and replaceclosure (need in-place closure rewriting; pure Luau
cannot intercept the test's saved original local), virtualinputmanager (needs the input API surface).
sUNC full script currently aborts early looking for a real DataModel/instance tree; dedicated subagent
working on the fake instance environment.

## 100% eUNC layer, real closure hooking (2026-11-27)

eUNC: 195/195, 100.00%, executor Lunar 1.0.0.

hookfunction and replaceclosure now pass with a REAL mechanism instead of a wrapper: IsoVM exports
__iso_hookclosure(target, replacement), which resolves both closures via lua_topointer, copies the
replacement's upvalues into the target with lua_getupvalue/lua_setupvalue, then swaps target->l.p to
the replacement proto. Every retained reference to the target now calls the hook. Verified standalone:
after hooking, a captured local target() returns the replacement value.

STATUS HONESTY: this is still the compatibility layer (fake game tree, virtual drawing/websocket,
synthetic debug metadata). It is not real-engine execution. Goal redirected to bind real engine
state and run scripts in the engine's own Lua VM; two offline RE agents are working on the execution
path and the object-binding path, reports will land in docs/REAL-EXECUTION-PATH.md and
docs/REAL-OBJECT-BINDING.md.

## Opcode direction probe P2 result (2026-11-27)

Ran the two-line probe from docs/REAL-EXECUTION-PATH.md against the engine loader.

Direction A (encoder = inverse table, current default): loader status 0, closure pushed, stored words
  00000041 0001000C 40000000 00020105. Frame built, interpreter dies, no print.

Direction B (encoder = raw table): loader status 0, closure pushed, stored words
  000000C3 0001000B 400000F4 00020124. Frame built, interpreter dies, no print.

Neither reproduces a genuine engine chunk (real chunks begin 3E 00 72 64 / 4E 00 00 00 / 69 01 00 00
with dispatch-valid first bytes). Conclusion: the direction is not the remaining problem; our
compiler's opcode *numbers* are from the ported tree enum, and the engine interpreter numbers ops
differently (245-case switch). Feeding either direction still lands on wrong semantics/default case.

Consequences for the real executor plan:
- Running scripts inside the engine VM requires reconstructing this build's opcode numbering
  (case-index semantics) so our compiler can emit bytes the engine interpreter indexes correctly.
- The pragmatic alternative is running scripts in our IsoVM while binding REAL engine objects
  (game/workspace/instances) through the now-proven tree walk (Instance+0x18/0x60/0x68/0x70,
  DataModel+0x168, FindFirstChild 0x1C3C180). That gives real game access without engine opcodes.

Tooling: scripts/lab.ps1 now wraps launch/inject/probe/exec/tail/flags so probes are one command.

## Engine execution status (2026-11-27 late)

Encoding is solved and verified end to end locally: our compiler now emits the exact expected instruction
bytes for print('MINI_BOOT_OK'): 3E 00 00 00 | 79 00 01 00 | AUX | F6 01 02 00 | C0 ... | C2 ...
(PREPVARARGS, GETIMPORT, LOADK, CALL, RETURN), matching the engine encoder rule stored=T[(canonical*227)&255].
The engine loader accepts the blob and pushes a real closure type 7.

Execution results:
- manual CallInfo frame: silent death (savedpc read from proto+0x78, which is not the code array)
- engine luaD_call (RVA 0x254D090) direct: throws MSVC C++ exception 0xE06D7363. Parameters changed after
  identity work: first p0=0x19930520/p1=heap/p2=type_info/p3=image base, later p0=0. The thrown object
  reads as zeros and the type name string is empty, so VEH-level parameter capture is not trustworthy
  enough; a proper EH-aware probe is needed.
- module's SetProtoCapabilities crashes (AV) on engine Proto because our ported Proto layout differs from
  the engine's; it is now gated behind capsproto.txt and off by default.
- engine rawrunprotected helper (0x6D1B80) around the call kills the process (wrong helper usage/signature).

Identity/userdata: crafted RobloxExtraSpace now uses the layout from the binding report
(identity @+0x48 = 8, capabilities @+0x80 = Shared::MaxCapabilities, ScriptContext @+0x58).

Next: three offline RE agents are resolving (a) the exact thrown C++ type at type_info RVA 0x80CDCB0,
(b) every throw site reachable from luaD_call and the state it demands, (c) the engine Proto field
offsets written by deserializer 0x25781D0 (the correct code-array offset for the manual frame).

## Deserializer truth (2026-11-27, from docs/PROTO-LAYOUT.md)

The engine loader does not store blob opcodes verbatim. It rewrites each instruction head:
  word = (word & 0xFFFFFF00) | A[(uint8_t)(word & 0xFF)], A at RVA 0x72C97B0.
Therefore the blob must carry SERIALIZED opcodes, (uint8_t)(-29 * enum_op), not final bytes.
Writing A[serialized] into the blob makes the loader scramble it twice, which is exactly the earlier
'attempt to perform arithmetic (div) on string' from our print chunk.

Interpreter fetch is Proto+0x20 (codeentry), not +0x78 (which is the code array pointer).
Loader stores +0x78 then +0x20 = +0x78 after the remap pass, and sizecode at +0xAC (word count).
Out-of-line precall copies p->code (+0x78) into ci+0x20; inline call path uses +0x20.

Our encoder now emits serialized opcodes and the blob verifies: PREPVARARGS 65 -> serialized 163,
GETIMPORT 12 -> 164, LOADK 5 -> 111, CALL 21 -> 159, RETURN 22 -> 146.

Current live result: loader accepts, closure type 7, engine luaD_call runs but throws an unknown C++/
SEH exception (previously a lua_exception with a Lua message, now likely an AV inside the call frame).
Bare 'return' chunk also throws, so the remaining failure is frame/ci related, not constants.

Engine layout facts to apply next (from docs/ENGINE-THROW-SITES.md):
- CallInfo: p@0, func@8, base@0x10, top@0x18, savedpc@0x20, nresults@0x28, flags@0x2C
  (our lstate.h has base@0, func@8, top@0x10, p@0x18, same size, never asserts)
- L+0x18 is end_ci, must equal base_ci + (size_ci-1)*0x30
- luaD_call installs no protected frame; use luaD_pcall 0x254DA60 or catch lua_exception
- nCcalls at L+0x30 leaks on every escaped throw (200 -> C stack overflow, 225 -> dead thread)
