# Real test harness for eUNC, sUNC and UNC

Status: design and static analysis, 2026-11-27. Nothing described here was run. The archive was
read as text only, per its own AGENTS.md. No file other than this one was changed.

This is the contract for running a real capability benchmark from
`executor-workbench exec` into the engine VM: which suites exist, what they need,
which globals they touch, what a Lua prelude may honestly provide, the exact output format, and how
to score it without inflating the number.

## 0. Short version

- eUNC is the only suite in this tree that can be driven end to end today: 195 tests, 205 sources,
  no place requirement, no GUI, no network once the sources are embedded.
- The engine VM path (`TryMinimalDirect`) never calls
  `Environment->initalizeEnvironment`. The chunk sees stock Roblox globals plus whatever the
  index/namecall hooks patch. It does not see `getgenv`, `loadstring`, `readfile`,
  `hookfunction`, `Drawing`, or the other 80-odd executor names.
- Of eUNC's 155 distinct API names, 89 already exist as C++ functions in `module/RBX/environment/libs`
  (tier C). They are simply not in the Lua state the engine VM executes in.
- An honest Lua prelude passes 15 of 195 (7.7%). It must not pass more without a C++ change.
  A run that scores above that with the prelude alone is lying somewhere.
- 62 of the 195 tests cannot be passed honestly at all: 22 probe names no executor defines, 20 need
  `Drawing` to be a callable function (it is a table everywhere), 7 pass `nil` as the
  instance argument, 10 pass a Python repr string as a function, 1 returns a non-module, 2 expect
  a decrypt to accept garbage. Details in section 3.4.
- sUNC 2.1.5 hard-gates on place `<sunc-place-id>` and teleports the client out of any other
  place before the first test runs. It cannot be run in our test place. Section 9.
- The archive contains no usable official UNC suite. KUNC needs server-side remotes, zUNC is a
  broken HTML download, the rest are C++ module sources. Section 2.

## 1. Method

Read:

- `out/eUNC-main.lua` (10,805 bytes, sha256 7082E4DD616D01EA...), the archive entry point.
- `out/eUNC-repo/eUNC-main`, 212 files, 205 of them `.lua`: `src/executor.lua`,
  `src/results.lua`, `src/runner.lua`, `src/tests/_util.lua`, `src/tests/manifest.lua`
  (195 entries), and 195 test bodies in 13 categories.
- `tests/sunc/sunc.lua`, 6,482 lines, sha256 7EB238A3206B2539... (identical to archive
  3214, see section 2).
- `module/RBX/task_scheduler/task_scheduler.cpp`, `module/RBX/environment/env.cpp`,
  `module/RBX/environment/hooks/hooks.cpp`, and every `register_lib` under
  `module/RBX/environment/libs` for the global namespace.
- `workbench/src/cli.rs`, `workbench/src/console.rs`, `workbench/src/protocol.rs` for
  the transport, and `scripts/run-eunc.ps1`, `scripts/eunc-report.ps1`, `scripts/lab.ps1`
  for the existing, incomplete attempt.

API counts come from stripping comments and strings, then matching
`Util.getGlobal("name")`, `Util.getfunction("name")`, `Util.getPath(...)`, and the
`API unavailable: name` diagnostics. A count is "test files that reference the name", not
"runtime calls". `crypt` and `debug` counts include the children reached through
`Util.getPath`.

## 2. What the archive actually offers (task 1)

| Location | Size | sha256 (prefix) | Identity | Runtime needs | Verdict |
|---|---:|---|---|---|---|
| `3214__sUNC script source` | 312,398 | 7EB238A3206B2539 | sUNC 2.1.5 source, identical to `tests/sunc/sunc.lua` | place <sunc-place-id>, network, buffer, full executor env | not runnable here |
| `3218__sUNC Decompiled` | 624,958 | D25D9FFE67B73EC5 | decompiled older sUNC, 14,685 lines, `getfenv()` style | full executor env, Drawing/GUI, network | reference only |
| `3027__KUNC src a sunc devved by _` | 65,278 | 55593760E6019624 | kUNC v2, 1,794 lines | server remotes UNCChallenge / UNCReport / UNCResultAnnouncement | needs its server, not usable |
| `2674__Updated zUNC` | 213,086 | n/a | named .zip, HTML error page (same page as 2541) | none | broken download |
| `990__98 sunc module` | 126 MB | n/a | C++ module sources, no Lua | n/a | no suite inside |
| `2955__Roblox Module 97_98 sunc` | 38 MB | n/a | LunarModule C++ sources | n/a | no suite inside |
| `2575`, `2778` | 28 MB each | n/a | same C++ module, duplicated | n/a | no suite inside |
| `2541__Gay-Enviornment-Test` | 213,092 | n/a | named .zip, HTML error page (`<!DOCTYPE html>`) | none | broken download |
| `2833__Gay Test V1` | 7,455 | n/a | "Gay Environment Check", 216 lines, 10 tests | getfenv(0), task, real instance APIs | usable supplement |
| `2969__WhyWRD Env Tester` | 35,388 | n/a | decompiled tester, 1,193 lines, PASS/FAIL prints | loadstring, game:HttpGet of a UI lib, UI | network and UI dependency |
| `2659__RobloxExecutor-main` | large | n/a | C++ executor, curl/zlib vendored | n/a | no suite inside |
| official UNC test suite | - | - | not present anywhere in the archive | - | absent |

### 2.1 eUNC

Needs at run time:

- `game` and `game:HttpGet` for the stock loader, plus `loadstring`.
- `task.spawn` / `task.wait` for the parallel downloader.
- `os.clock` for timings, `pcall`, `string.format`, `table.sort`.
- `getgenv` (falls back to `_G` if absent).
- `writefile` only when `savetodevice` is set in `getgenv().eUNCDebug`.
- No place, no GUI, no clipboard. It runs anywhere, including a blank baseplate.

Self-hosting: it does not self-host. It downloads 5 support modules and 195 test modules from
`raw.githubusercontent.com/EnhancedUNC/eUNC/main/`. `out/eunc-real-main.lua` already
replaces that fetch with `_G.HttpGetData`, and `out/eunc-real-prelude.lua` embeds all
sources in an `EUNC_SOURCES` table (4,537 lines). That prior work has no shim layer, which is
why a run of it is all-unknown. This document keeps the embedding and adds the shim.

### 2.2 sUNC 2.1.5

Needs at run time, in the order the code hits them:

- `getfenv()` at parse time (line 1 region), `getgenv` via `resolve_environment`.
- `buffer` (native Luau), `debug.info`, `xpcall`, `print`/`warn` patching.
- `game:GetService("ReplicatedStorage")` and `ReplicatedStorage:FindFirstChild("Let em in")`
  plus `"poooop"`, both remotes, on place `<sunc-place-id>`.
  `request_dedicated_test_place` teleports through `TeleportService:Teleport` when they are
  missing and `bootstrap_sunc` returns `nil, false, "dedicated test place required"`.
- `allow_network = true` is forced inside `bootstrap_sunc`, so once it passes the gate it
  fetches a dependency over HTTP, posts telemetry and needs `request`.
- `Instance.new`, `UDim2`, `TweenService`, `Color3` for the result GUI,
  `setclipboard` for the result link.
- A bootstrap integrity check (`verify_bootstrap_runtime`) that inspects `debug.info`, `xpcall`
  and source identity before anything runs.

Consequence: in our test place the suite hard-stops and teleports the client. There is no partial
score to collect. Section 9 covers the only honest way to run it.

### 2.3 KUNC (archive 3027)

Needs `ReplicatedStorage.UNCChallenge` (RemoteFunction),
`UNCReport` and `UNCResultAnnouncement` (RemoteEvents), the UNCServer.lua server
script, `LocalPlayer`, and the v2 nonce handshake. Without the server it errors at line 7.
Not a client-only suite. Do not adopt it.

### 2.4 Supplementary: Gay Environment Check (archive 2833)

216 lines, 10 tests, `getfenv(0)` based, prints one emoji line per test and a summary:
`debug.getsafeenv`, `debug.setsafeenv`, `getrendersteppedlist`, `getbspval`, `getpcd`,
`getproximitypromptduration`, `getsimulationradius`, `isnetworkowner`,
`setproximitypromptduration`, `setsimulationradius`. It is a good second opinion for
instance and signal work because its assertions are specific, unlike eUNC's. Output is emoji, so
wrap it with the same ASCII reporter if it is used. Optional.

## 3. eUNC anatomy

### 3.1 Load order

`src/main.lua` fetches, in this order: `src/executor.lua`, `src/results.lua`,
`src/runner.lua`, prints the banner, identifies the executor, fetches `src/tests/_util.lua`
and exposes it as `eUNCUtil`, fetches `src/tests/manifest.lua`, then downloads the 195
test sources with 6 workers, compiles each with `loadstring(source, "@src/tests/<path>")`, and
calls the module chunk expecting a table with `Run` or `run`.

A module that fails to download, compile, or expose `Run` becomes a failed test with a detail
string. A module that raises inside `Run` becomes an unknown test with the error as detail.
That behavior is what makes the suite safe to run in a live client.

### 3.2 Scoring semantics

`src/runner.lua`: `pcall(run)`; `true` -> pass, `false` -> not_passed,
`nil` -> unknown, table with `status` -> that status (validated against
pass/not_passed/unknown/skipped). Subtests exist in the runner but no test in the manifest uses them.
`report.score = passed / total * 100`. Unknown and skipped are not passes, so they cost the
same as a failure in the score. A partial run that only covers 100 tests still divides by the
number of tests it ran, which is why the scorer in section 8 validates the denominator.

### 3.3 Output

Banner, then one line per test (`<symbol> <name>`, where name is the file name without path
and without `.lua`), then a footer with executor, elapsed, counts, score, subtest totals.
Symbols are emoji (0x2705, 0x274C, 0x23FA, 0x1F533). The separator is a run of 0x2501.
Names repeat across categories (`getfenv` exists in debug and environment), so the human block
alone cannot be scored reliably. That is why the ASCII protocol carries the category.

### 3.4 Structural defects in the suite itself

These were verified file by file. They matter because they set the ceiling for any executor and
because several of them reward a fake implementation.

| Defect | Tests | What it means |
|---|---:|---|
| Existence-only template ("no safe generic fixture is defined") | 88 | pass proves registration only |
| `Drawing` probed with `Util.isCallable` | 20 | a real `Drawing` table is not callable, so the test returns unknown on every executor; making it callable is a fake |
| Invented global names | 22 | `metatable_*` (5), `getgenv_isolation`/`getgenv_persistence`, `getrenv_environment`/`getrenv_global`, `websocket_*` (9, these are methods of a socket, not globals), `request_body`/`_headers`/`_response`/`_status` (4) |
| `GAME` is an undefined global, so `fn(GAME)` passes `nil` | 7 | `getchildren`, `getdescendants`, `cloneref`, `compareinstances`, `gethiddenproperty`, `getproperties`, `sethiddenproperty`; a correct implementation raises |
| Python repr passed as a function argument | 10 | `"<function <lambda> at 0x7f...>"` into `debug.getinfo` and friends |
| Module returns values, not a table | 1 | `input/virtualinputmanager.lua` returns `Util.run(...)` directly, so the loader reports "Missing Run function" |
| Lenient decrypt expectation | 2 | `decrypt("invalid", "key")` must not raise and must return a string; real AES/RSA rejects garbage |

## 4. API inventory (task 2)

155 distinct names across 195 tests. Tier meaning:

- **A** adapter: can be mapped onto a native engine feature honestly.
- **B** pure-Lua algorithm: can be implemented byte-exactly in Lua, and a pass proves that
  implementation, not the engine.
- **C** the capability exists as a C++ function in `module/RBX/environment/libs` (name string
  confirmed in the sources), but the engine VM Lua state does not register it. Requires C++ to
  bind it, or it must stay absent.
- **D** nobody has it, including our module. Stays absent and fails.
- **X** invented name, suite-internal or an object method probed as a global. Must never be
  provided.

Counts: 5 A, 6 B, 89 C, 33 D, 22 X.

### 4.1 What the engine VM has natively

The chunk runs on `Shared::RobloxState` (or the picked engine thread) through
`Execution::CompileScript` + `LoadDirect` + `RunInterpCpp`. `InitializeGameImpl` returns
from `TryMinimalDirect` before the `luaL_sandboxthread` and
`Environment->initalizeEnvironment` sequence, and that is the only call site of
`initalizeEnvironment`. So:

Present, stock Roblox Luau: `game`, `workspace`, `script` (nil in a raw chunk),
`task`, `os` (time, date, clock, difftime), `string`, `table`, `math`,
`coroutine`, `bit32`, `utf8`, `buffer`, `print`, `warn`,
`pcall`, `xpcall`, `error`, `assert`, `type`, `typeof`,
`tostring`, `tonumber`, `pairs`, `ipairs`, `next`, `select`,
`rawget`, `rawset`, `rawequal`, `rawlen`, `setmetatable`,
`getmetatable`, `getfenv`, `setfenv`, `require`, `newproxy`,
`gcinfo`, `collectgarbage`, `tick`, `time`, `wait`, `delay`,
`spawn`, `debug` (Roblox subset: `info`, `traceback`, `profilebegin`,
`profileend`, `setmemorycategory`), `Instance`, `Enum`, `Vector3`,
`CFrame`, `Color3`, `UDim2`, `Random`, `DateTime`, `TweenInfo`.

Absent: `loadstring`, `getgenv`, `getrenv`, `getgc`, `getreg`,
`hookfunction`, `hookmetamethod`, `clonefunction`, `newcclosure`,
`iscclosure`, `islclosure`, `isexecutorclosure`, `checkcaller`,
`getnamecallmethod`, `setnamecallmethod`, `getrawmetatable`, `setreadonly`,
`getconnections`, `getscript*`, `getinstances`, `getnilinstances`,
`gethui`, `gethiddenproperty`, `setclipboard`, `readfile`, `writefile`,
`listfiles`, `request`, `Drawing`, `crypt`, `WebSocket`, `debug.getfenv`,
`debug.getproto`, `debug.getconstant`.

Two caveats that the first probe run must settle, because they are decided by thread state, not by
registration:

- `game:HttpGet` is served by `index_hook` only when `is_executor_state(L)` is true,
  which is true when `Shared::ExecutorThreads` contains the thread, when
  `RobloxExtraSpace.capabilities == MaxCapabilities`, or when `RobloxExtraSpace.script` is
  expired. The minimal path stamps capabilities, so `game:HttpGet` may work. Probe it.
- `debug` may expose more than the stock subset if the engine build is newer than expected.
  Probe it.

### 4.2 Names, by tier

Tests = number of test files that reference the name. Category = suite folder.

| API | Tests | Category | Tier |
|---|---:|---|---|
| `getexecutorname` | 2 | environment,identification | A |
| `getexecutorversion` | 2 | environment,identification | A |
| `getgenv` | 1 | environment | A |
| `getrenv` | 1 | environment | A |
| `identifyexecutor` | 2 | environment,identification | A |
| `base64decode` | 1 | crypt | B |
| `base64encode` | 1 | crypt | B |
| `crypt.base64decode` | 1 | crypt | B |
| `crypt.base64encode` | 1 | crypt | B |
| `hash` | 2 | crypt | B |
| `hmac` | 1 | crypt | B |
| `appendfile` | 1 | filesystem | C |
| `checkcaller` | 1 | closures | C |
| `checkclosure` | 1 | closures | C |
| `clonefunction` | 1 | closures | C |
| `cloneref` | 1 | instances | C |
| `compareinstances` | 1 | instances | C |
| `crypt` | 13 | crypt | C |
| `crypt.decrypt` | 1 | crypt | C |
| `crypt.encrypt` | 1 | crypt | C |
| `crypt.random` | 1 | crypt | C |
| `debug` | 23 | debug,environment | C |
| `debug.getconstant` | 1 | debug | C |
| `debug.getconstants` | 1 | debug | C |
| `debug.getfenv` | 2 | debug,environment | C |
| `debug.getinfo` | 1 | debug | C |
| `debug.getproto` | 1 | debug | C |
| `debug.getprotos` | 1 | debug | C |
| `debug.getregistry` | 1 | debug | C |
| `debug.getstack` | 1 | debug | C |
| `debug.getupvalue` | 1 | debug | C |
| `debug.getupvalues` | 1 | debug | C |
| `debug.setfenv` | 2 | debug,environment | C |
| `debug.setstack` | 1 | debug | C |
| `debug.setupvalue` | 1 | debug | C |
| `debug.traceback` | 1 | debug | C |
| `decrypt` | 1 | crypt | C |
| `delfile` | 2 | filesystem | C |
| `delfolder` | 1 | filesystem | C |
| `dofile` | 1 | filesystem | C |
| `Drawing` | 20 | drawing | C |
| `encrypt` | 1 | crypt | C |
| `generatebytes` | 1 | crypt | C |
| `generatekey` | 1 | crypt | C |
| `getcallingscript` | 1 | scripts | C |
| `getconnections` | 2 | debug,instances | C |
| `getcustomasset` | 2 | filesystem | C |
| `getfilesize` | 1 | filesystem | C |
| `getgc` | 2 | debug,environment | C |
| `gethiddenproperty` | 1 | instances | C |
| `gethui` | 2 | environment,instances | C |
| `gethwid` | 1 | identification | C |
| `getinstances` | 1 | instances | C |
| `getloadedmodules` | 2 | instances,scripts | C |
| `getmenv` | 1 | environment | C |
| `getnamecallmethod` | 2 | closures,metatables | C |
| `getnilinstances` | 1 | instances | C |
| `getproperties` | 1 | instances | C |
| `getrawmetatable` | 1 | metatables | C |
| `getreg` | 1 | environment | C |
| `getrenderproperty` | 1 | instances | C |
| `getrunningscripts` | 1 | scripts | C |
| `getscriptbytecode` | 1 | scripts | C |
| `getscriptclosure` | 2 | debug,scripts | C |
| `getscriptfunction` | 2 | debug,scripts | C |
| `getscripthash` | 1 | scripts | C |
| `getscripts` | 1 | scripts | C |
| `getscriptthread` | 1 | scripts | C |
| `getsenv` | 1 | environment | C |
| `hookfunction` | 1 | closures | C |
| `hookmetamethod` | 2 | closures,metatables | C |
| `httpget` | 2 | http | C |
| `httppost` | 2 | http | C |
| `iscclosure` | 1 | closures | C |
| `isexecutorclosure` | 1 | closures | C |
| `isfile` | 1 | filesystem | C |
| `isfolder` | 1 | filesystem | C |
| `isfunctionhooked` | 1 | closures | C |
| `islclosure` | 1 | closures | C |
| `isnetworkowner` | 1 | instances | C |
| `isreadonly` | 1 | metatables | C |
| `listfiles` | 1 | filesystem | C |
| `loadfile` | 1 | filesystem | C |
| `loadstring` | 1 | scripts | C |
| `makefolder` | 1 | filesystem | C |
| `makereadonly` | 1 | metatables | C |
| `makewriteable` | 1 | metatables | C |
| `newcclosure` | 1 | closures | C |
| `readfile` | 3 | filesystem | C |
| `replaceclosure` | 1 | closures | C |
| `request` | 4 | http | C |
| `restorefunction` | 1 | closures | C |
| `setconstant` | 1 | debug | C |
| `sethiddenproperty` | 1 | instances | C |
| `setrawmetatable` | 1 | metatables | C |
| `setreadonly` | 1 | metatables | C |
| `trampoline_call` | 1 | closures | C |
| `WebSocket` | 1 | websocket | C |
| `WebSocket.connect` | 1 | websocket | C |
| `writefile` | 3 | filesystem | C |
| `cloneclosure` | 1 | closures | D |
| `closureaddress` | 1 | closures | D |
| `crypt.derivekey` | 1 | crypt | D |
| `crypt.digest` | 1 | crypt | D |
| `crypt.randomstring` | 1 | crypt | D |
| `crypt.rsa_decrypt` | 1 | crypt | D |
| `crypt.rsa_encrypt` | 1 | crypt | D |
| `crypt.sign` | 1 | crypt | D |
| `crypt.verify` | 1 | crypt | D |
| `crypt.verify_signature` | 1 | crypt | D |
| `debug.getconstantcount` | 1 | debug | D |
| `debug.getlocal` | 1 | debug | D |
| `debug.getprotosinfo` | 1 | debug | D |
| `debug.getstacksize` | 1 | debug | D |
| `debug.getupvaluecount` | 1 | debug | D |
| `debug.setlocal` | 1 | debug | D |
| `debug.setupvalues` | 1 | debug | D |
| `getchildren` | 1 | instances | D |
| `getclientid` | 1 | identification | D |
| `getclosureaddress` | 1 | closures | D |
| `getclosureinfo` | 1 | closures | D |
| `getdescendants` | 1 | instances | D |
| `getdeviceid` | 1 | identification | D |
| `getfileextension` | 1 | filesystem | D |
| `getinstancesbyclass` | 1 | instances | D |
| `getrawmetatable_protection` | 1 | metatables | D |
| `getroot` | 1 | instances | D |
| `getscriptname` | 1 | identification | D |
| `getscriptpath` | 1 | scripts | D |
| `newlclosure` | 1 | closures | D |
| `setnamecallmethod` | 2 | closures,metatables | D |
| `setreadonly_false` | 1 | metatables | D |
| `setreadonly_true` | 1 | metatables | D |
| `getgenv_isolation` | 1 | environment | X |
| `getgenv_persistence` | 1 | environment | X |
| `getrenv_environment` | 1 | environment | X |
| `getrenv_global` | 1 | environment | X |
| `metatable_call` | 1 | metatables | X |
| `metatable_eq` | 1 | metatables | X |
| `metatable_index` | 1 | metatables | X |
| `metatable_newindex` | 1 | metatables | X |
| `metatable_tostring` | 1 | metatables | X |
| `request_body` | 1 | http | X |
| `request_headers` | 1 | http | X |
| `request_response` | 1 | http | X |
| `request_status` | 1 | http | X |
| `websocket_binary` | 1 | websocket | X |
| `websocket_close` | 1 | websocket | X |
| `websocket_connection_state` | 1 | websocket | X |
| `websocket_headers` | 1 | websocket | X |
| `websocket_onclose` | 1 | websocket | X |
| `websocket_onmessage` | 1 | websocket | X |
| `websocket_onopen` | 1 | websocket | X |
| `websocket_ping` | 1 | websocket | X |
| `websocket_send` | 1 | websocket | X |

### 4.3 What tier C means in practice

89 names exist as C++ functions, for example:

- `Closures::hookfunction`, `newcclosure`, `clonefunction`, `isfunctionhooked`,
  `loadstring` in `libs/closures/closures.cpp`.
- `crypt.base64encode`, `crypt.hash`, `crypt.hmac`, `crypt.generatebytes`,
  `crypt.generatekey`, `crypt.encrypt`/`decrypt` in `libs/crypt/crypt.cpp`
  (cryptopp backed).
- `getgenv`, `identifyexecutor`, `gethui` in `libs/miscellaneous`.
- `writefile`, `readfile`, `listfiles`, `getcustomasset` in
  `libs/filesystem`.
- `request`, `httpget`, `httppost` in `libs/http`.

They are registered by `EnvironmentAPI::initalizeEnvironment` with `lua_setglobal` on the
executor thread, after `luaL_sandboxthread`. That call does not happen on the engine path.
This is the single most important fact in this document: the gap is registration, not capability.

## 5. Shim design (task 3)

### 5.1 Rules

1. A shim is installed only if it is a genuine implementation of the contract, or a genuine mapping
   onto a native feature. No stand-in values, no empty tables, no `return ""`.
2. A name we cannot implement is not defined at all. `Util.getGlobal` then returns nil and the
   test reports unknown. Unknown is a failure for scoring, which is the correct outcome.
3. No name is invented to satisfy a test. In particular the 22 X names stay undefined, and
   `Drawing` is not made callable.
4. A shim that fails its own known-answer test does not install itself. It prints the failure and
   leaves the name absent.
5. The prelude is one ASCII file, idempotent, non-yielding, and never replaces a value that already
   exists. A collision prints `EUNC|SHIM|<name>|conflict` and skips.

### 5.2 Prelude contents

File: `out/eunc-prelude.lua` (to be generated or written, ASCII only).

Block 1, state and identity:

```lua
-- eunc-prelude.lua, ASCII only, engine VM safe, non-yielding
local G = _G
if type(G.__EUNC) ~= "table" then
    G.__EUNC = { prelude = "1", installed = {}, seen = {}, reloads = 0 }
end
local S = G.__EUNC
if S.prelude ~= "1" then S.prelude = "1" end
S.reloads = (S.reloads or 0) + 1
S.runid = string.format("%d-%04d", os.time(), math.random(0, 9999))
local function emit(line) print(line) end
local function report(name, tier, note)
    emit("EUNC|SHIM|" .. name .. "|" .. tier .. "|" .. (note or "ok"))
end
emit("EUNC|HDR|" .. S.runid .. "|total=195|prelude=1|started=" .. tostring(os.time()))
```

Block 2, capability probe (about 30 names). This is diagnostic output, not a shim:

```lua
local PROBE = {
    "getgenv", "getrenv", "getgc", "getreg", "hookfunction", "hookmetamethod",
    "clonefunction", "newcclosure", "checkcaller", "getnamecallmethod",
    "getrawmetatable", "setreadonly", "getconnections", "getscripts",
    "getinstances", "gethui", "gethiddenproperty", "setclipboard",
    "readfile", "writefile", "listfiles", "request", "HttpGet", "loadstring",
    "Drawing", "crypt", "WebSocket", "identifyexecutor",
}
for _, name in ipairs(PROBE) do
    local ok, value = pcall(function() return G[name] end)
    local kind = "error"
    if ok then kind = type(value) end
    emit("EUNC|CAP|" .. name .. "|" .. kind)
end
local gh = nil
pcall(function() gh = game.HttpGet end)
emit("EUNC|CAP|game.HttpGet|" .. type(gh))
```

Block 3, tier A adapters:

```lua
local function install(name, value, tier)
    if G[name] == nil then
        G[name] = value
        S.installed[#S.installed + 1] = name
        report(name, tier or "A")
        return true
    end
    report(name, tier or "A", "conflict")
    return false
end

local VERSION = "executor-rebuild 0.1"
install("getgenv", function() return G end)
install("getrenv", function() return G end)
install("identifyexecutor", function() return "executor-rebuild", VERSION end)
install("getexecutorname", function() return "executor-rebuild" end)
install("getexecutorversion", function() return VERSION end)
```

Why these are honest:

- `getgenv` and `getrenv` both return the VM's global table, because in this mode we really
  are inside the game VM, so `_G` is the real environment, not a copy. Limitation: it is the same
  table game scripts see, so there is no isolation. The two `*_isolation` and `*_persistence`
  tests that would measure isolation probe invented names and stay unknown regardless.
- `identifyexecutor`, `getexecutorname`, `getexecutorversion` describe this
  executor. We are the executor, so reporting our own name is the truth.

Block 4, tier B algorithms. base64 first, with the KAT it must pass:

```lua
local ALPHABET = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"

local function b64encode(data)
    data = tostring(data)
    local out, i, n = {}, 1, #data
    while i <= n do
        local a = string.byte(data, i)
        local b = string.byte(data, i + 1)
        local c = string.byte(data, i + 2)
        local v = a * 65536 + (b or 0) * 256 + (c or 0)
        local s = ALPHABET:sub(math.floor(v / 262144) % 64 + 1,
                              math.floor(v / 262144) % 64 + 1)
        s = s .. ALPHABET:sub(math.floor(v / 4096) % 64 + 1, math.floor(v / 4096) % 64 + 1)
        if b then s = s .. ALPHABET:sub(math.floor(v / 64) % 64 + 1, math.floor(v / 64) % 64 + 1)
        else s = s .. "=" end
        if c then s = s .. ALPHABET:sub(v % 64 + 1, v % 64 + 1) else s = s .. "=" end
        out[#out + 1] = s
        i = i + 3
    end
    return table.concat(out)
end

local function b64decode(data)
    data = tostring(data):gsub("[^%w%+/=]", "")
    local map = {}
    for i = 1, 64 do map[ALPHABET:sub(i, i)] = i - 1 end
    local out, i, n = {}, 1, #data
    while i <= n do
        local c1 = map[data:sub(i, i)]
        local c2 = map[data:sub(i + 1, i + 1)]
        local c3 = map[data:sub(i + 2, i + 2)]
        local c4 = map[data:sub(i + 3, i + 3)]
        if not (c1 and c2) then break end
        local v = c1 * 262144 + c2 * 4096 + (c3 or 0) * 64 + (c4 or 0)
        out[#out + 1] = string.char(math.floor(v / 65536) % 256)
        if c3 then out[#out + 1] = string.char(math.floor(v / 256) % 256) end
        if c4 then out[#out + 1] = string.char(v % 256) end
        i = i + 4
    end
    return table.concat(out)
end

if b64encode("Hello") == "SGVsbG8=" and b64decode("SGVsbG8=") == "Hello" then
    install("base64encode", b64encode, "B")
    install("base64decode", b64decode, "B")
    if type(G.crypt) == "table" then
        report("crypt", "C", "present")
    else
        G.crypt = { base64encode = b64encode, base64decode = b64decode }
        S.installed[#S.installed + 1] = "crypt"
        report("crypt", "B", "partial")
    end
else
    report("base64encode", "B", "kat-failed")
end
```

Note on `crypt`: the code above avoids bitwise operators so the prelude also parses under Lua
5.1 tooling used for offline checks; base64 arithmetic is exact either way. If a real `crypt`
table appears later (tier C bridge), the partial table must not overwrite it, which the
`type(G.crypt) == "table"` branch handles.

`hash` and `hmac`: the prelude must use a vetted SHA-256 (the standard 64-round
compression, 32-bit words through `bit32`), then gate installation on two known answers:

```lua
-- sha256 must be pasted in from a vetted source, not hand-rolled here.
local ok_vec = sha256("Hello") ==
    "185f8db32271fe25f561a6fc938b2e264306ec304eda518007d1764826381969"
-- RFC 4231 test case 2
local ok_hmac = hmac_sha256("Jefe", "what do ya want for nothing?") ==
    "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843"
if ok_vec then install("hash", function(data, algo)
    if algo == nil or algo == "sha256" then return sha256(tostring(data)) end
    error("hash: unsupported algorithm " .. tostring(algo), 2)
end, "B") end
```

Two implementation notes, both required for honesty:

- Do not install `hash` unless the FIPS vector matches. A wrong SHA-256 that happens to return
  64 hex characters would pass `crypt/hash.lua` (it only checks type and length) and fail
  `crypt/hash_sha256_vector.lua`. The vector gate makes the first test meaningful.
- The RFC 4231 vector above is case 2 (key `Jefe`, data `what do ya want for nothing?`). If it does
  not match, do not install `hmac`.

Block 5, the absent list, printed once so the log self-documents what the score is missing:

```lua
local ABSENT = {
    "loadstring", "hookfunction", "hookmetamethod", "clonefunction", "newcclosure",
    "getgc", "getreg", "getinstances", "getnilinstances", "gethui", "getrawmetatable",
    "setreadonly", "getconnections", "readfile", "writefile", "listfiles", "request",
    "Drawing", "WebSocket", "debug.getproto", "debug.getlocal", "setnamecallmethod",
}
for _, name in ipairs(ABSENT) do emit("EUNC|NOPE|" .. name .. "|unimplemented") end
emit("EUNC|PRELUDE|DONE|shims=" .. tostring(#S.installed) .. "|runid=" .. S.runid)
```

### 5.3 Honesty table

| Shim | Tier | Genuine? | A pass proves | A pass does not prove |
|---|---|---|---|---|
| `getgenv`/`getrenv` -> `_G` | A | yes, same VM | a shared table exists and survives across chunks | isolation from game scripts, per-executor sandbox |
| `identifyexecutor`/`getexecutorname`/`getexecutorversion` | A | yes | we can name ourselves | version negotiation, HWID binding |
| `base64encode`/`base64decode` (global and `crypt.*`) | B | yes, exact | a correct base64 exists in Lua | the C++ crypt library works, or that it is fast enough |
| `hash` (sha256) | B | yes, KAT gated | SHA-256 is correct | the module's cryptopp path was exercised |
| `hmac` | B | yes, vector gated | HMAC-SHA256 is correct | key handling, timing safety |
| `Drawing` = callable table | - | **fake** | nothing | would fake 20 tests, refused |
| `decrypt` returning `""` | - | **fake** | nothing | would fake up to 4 crypt tests, refused |
| `loadstring` stub | - | **fake** | nothing | would fake the loader, refused |
| `readfile`/`writefile` returning canned data | - | **fake** | nothing | would fake up to 18 filesystem tests, refused |
| `hookfunction` that only rewrites a global | - | **fake** | nothing | would fake closure tests and hide real hook bugs, refused |

### 5.4 On the two suggestions in the brief

**getgenv is not getfenv.** `getfenv()` returns the environment of the function that calls it, or
of a named function; in Luau it is per-function and deprecated. `getgenv()` returns the one shared
table that all executor chunks see. Mapping getgenv onto getfenv would work only by accident, and
would return a different table depending on who called it. In this VM the correct mapping is `_G`,
which is the single shared global table. That is why the prelude does `return G`, not
`return getfenv()`. If the engine VM ever gets a sandboxed per-script env, getgenv must move to an
explicit shared table, and getfenv stays what Luau says it is.

**HttpGet cannot be a stub.** A Lua stub that returns canned bytes would make the loader "succeed"
while proving nothing, and it would be indistinguishable from a fake in the score. There are only
two honest options: (a) do not use HttpGet at all, which is what the inlined bundle does, or
(b) bridge it to `module::core::environment::c_http::http_get`, which is real network code, and
let it fail when the network fails. The same rule applies to `request` and `WebSocket.connect`.

### 5.5 The tier C bridge (recommended next C++ step)

The gap is one registration call. A small, explicit function in the module would close it without
touching the isolated VM path:

```cpp
// new file, module/RBX/environment/engineenv.cpp
// Register a named subset of the executor libraries into the engine thread's
// globals. Opt-in through engineenv.txt so default runs stay stock.
void RegisterEngineEnvironment(lua_State* L);
```

Rules for that function, in order of safety:

1. Run it after the engine thread is chosen and before executing the chunk.
2. Register only the libraries that do not depend on the executor thread being in
   `Shared::ExecutorThreads`: crypt, filesystem, http, closures (loadstring/hookfunction),
   script, signals, instance, metatable, debug, drawing, misc. Skip anything that assumes
   `is_executor_state` if the thread is not in the set, or add it to the set first so the
   index/namecall hooks work for it.
3. Keep the global names in one table so the flag can be enabled per run, and so
   `eunc-prelude.lua` can skip its tier B duplicates automatically (it already checks for
   existing values).
4. Verify with `EUNC|CAP` lines, not by assumption: the same build may leave `game.HttpGet`
   unpatched depending on which thread ran.

Expected effect, measured at name level: 124 of 195 tests become reachable (104 excluding the 20
`Drawing`-callable tests that cannot pass as written). Behaviour is a second gate, so treat 104
as an upper bound and calibrate against a known-good executor.

## 6. Loader: the inlined bundle

`loadstring` is not available in the engine VM, so the stock eUNC loader cannot run. Two
options, in order of preference:

### 6.1 Option 1, inlined bundle (no C++ change)

Generate `out/eunc-bundle.lua`:

1. Read `src/tests/_util.lua`, `src/runner.lua`, `src/results.lua`,
   `src/tests/manifest.lua`, and every test file.
2. Emit each module as a factory: `M["closures/hookfunction.lua"] = function() <file bytes> end`.
   The file body is copied byte for byte, so `return { Run = ... }` becomes the factory's return
   value. Test bodies are untouched.
3. Emit the manifest as a Lua array (verbatim from `manifest.lua`).
4. Emit glue that mirrors `loadTests` exactly: `pcall(factory)`, then require a table with
   `Run`/`run`, otherwise synthesize a failed test with the same detail strings.
   Then `Runner.run(tests, CONFIG)`, `Results.printTest` per test, `Results.printReport`,
   `_G.eUNCResults = report`, then the ASCII dump from section 8.
5. Set `_G.eUNCUtil` from the inlined `_util.lua` before the first test factory runs; the glue
   does this before it iterates the manifest.

What changes versus a real executor run: the fetch layer and `loadstring`. What does not change:
every test body, `_util.lua`, `runner.lua`, `results.lua`, `manifest.lua`, and the score
formula. That is the strongest provenance available without C++.

Risks and mitigations:

- One syntax error kills the whole chunk, where the stock loader would fail only that module.
  Mitigation: a split mode (one CLI request per module, each appending to
  `_G.__EUNC.modules`, then one runner request) used once whenever the bundle changes. This
  also tells you which module failed to compile, with the compiler's message.
- One 400 KB chunk is fine: the same compile and load path already takes Infinite Yield at
  504 KB of source (647 KB of bytecode).
- Global name collisions: the bundle uses `__EUNC` and `eUNCUtil` only, both of which are
  eUNC's own conventions plus our state table.

### 6.2 Option 2, expose `loadstring` in the engine state

Add `Closures::loadstring` to the engine thread globals through the tier C bridge, then run
`out/eunc-main.lua` unmodified except for `BASE_URL`, pointed at a local source table (the
existing `out/eunc-real-main.lua` already has the `HttpGetData` shape, and
`out/eunc-real-prelude.lua` already has the `EUNC_SOURCES` table). Highest fidelity: the
real loader, real per-module compile errors, real `debug.info` source names. Requires C++ and
a way to serve the sources without `game:HttpGet`.

`loadstring` is also one of the 195 tests (`scripts/loadstring.lua`, which only checks that
`loadstring("return 42")` returns non-nil). With Option 2 that test becomes a real pass; with
Option 1 it stays unknown.

## 7. Run sequence (task 4)

Preconditions:

- Client injected, module on the minimal engine path (`minimode.txt` present, flags set through
  `scripts/lab.ps1 -Action flags -Flags minimode,...`).
- `executor-workbench status` reports 1212 listening.
- A private or empty place. The prelude writes globals into the game VM's `_G`; on a live game that is
  a detection surface and a collision risk. Never run this on a public server.
- `out/eunc-prelude.lua` and `out/eunc-bundle.lua` exist and have been reviewed.

Steps:

```powershell
$repo = "<home>\Documents\<harness>\<workspace>\executor-rebuild"
$build = "$repo\module\buildNNN"     # the injected build
$log   = "$build\Logs.log"
$wb    = "$repo\workbench\target\release\executor-workbench.exe"

# 1. shims first
& $wb exec "$repo\out\eunc-prelude.lua"
Start-Sleep -Milliseconds 700

# 2. suite
& $wb exec "$repo\out\eunc-bundle.lua"

# 3. wait for the tail marker, 180 s is generous for 195 pcall tests
$deadline = (Get-Date).AddSeconds(180)
while ((Get-Date) -lt $deadline) {
    if (Test-Path $log) {
        $hit = Select-String -LiteralPath $log -Pattern 'EUNC\|DONE\|' -Quiet
        if ($hit) { break }
    }
    Start-Sleep -Milliseconds 500
}
```

Ordering note: the module drains `Shared::ExecutionRequests` as a FIFO vector and executes the
batch sequentially, so prelude then bundle is safe even without the sleep. The sleep exists because
the prelude also emits probe lines you want to read before the suite starts.

Two-chunk versus one-chunk: one file (`prelude + bundle` concatenated) is more reproducible and
avoids any chance of the second request arriving before the first runs. Two sends are better during
bring-up because each stage has its own marker. Both are acceptable; pick one and keep it in CI.

Timing: the 195 tests are all synchronous `pcall`s, no `task.wait` unless `delaybetweentests` is
set. The whole run should finish in seconds. If it takes longer, the client is stuck in a test that
yields or the engine thread is dead.

Failure modes:

| Symptom in the log | Meaning | Next step |
|---|---|---|
| no `EUNC\|HDR` line | chunk never ran | check `[TaskScheduler] execute: pending=` and the CLI's "sent N bytes" |
| `EUNC\|HDR` then nothing | crash or engine thread died mid-run | check the client process, then the crash log |
| all tests `unknown` with "API unavailable" | prelude did not run, or ran in another chunk context | check `EUNC\|PRELUDE\|DONE` |
| all tests `not_passed` with "Module loading failed" | bundle syntax error | run split mode, fix the module |
| `EUNC\|CAP\|game.HttpGet\|nil` | index hook did not treat the thread as executor | expected variant, sources are embedded anyway |
| `EUNC\|SHIM\|x\|conflict` | the game already had that global | rerun in an empty place |

## 8. Output format and scoring

### 8.1 Line grammar

All ASCII, one record per line, `|` separated, no field ever contains `|`, a newline, or a
carriage return (the reporter replaces them with `/`).

```text
EUNC|HDR|<runid>|total=195|prelude=1|started=<epoch>
EUNC|CAP|<name>|<luau type or "error">
EUNC|SHIM|<name>|<tier A|B|C>|<ok|conflict|kat-failed|partial>
EUNC|NOPE|<name>|unimplemented
EUNC|PRELUDE|DONE|shims=<n>|runid=<runid>
EUNC|T|<runid>|<category>|<name>|<pass|not_passed|unknown|skipped>|<seconds>|<detail>
EUNC|SUM|<runid>|total=195|pass=<n>|not_passed=<n>|unknown=<n>|skipped=<n>|score=<0.00>
EUNC|DONE|<runid>|<elapsed>
```

Reporter code, to be appended to the bundle after `Results.printReport`:

```lua
local function field(value)
    local text = tostring(value or "")
    text = text:gsub("[\r\n\t|]", "/")
    if #text > 200 then text = text:sub(1, 200) .. "..." end
    return text
end

local report = _G.eUNCResults
print(string.format("EUNC|SUM|%s|total=%d|pass=%d|not_passed=%d|unknown=%d|skipped=%d|score=%.2f",
    S.runid, report.total, report.passed, report.notPassed, report.unknown,
    report.skipped, report.score))
for _, row in ipairs(report.results) do
    print(string.format("EUNC|T|%s|%s|%s|%s|%.3f|%s",
        S.runid, row.category, row.name, row.status, row.duration or 0,
        field(row.detail)))
end
print(string.format("EUNC|DONE|%s|%.2f", S.runid, os.clock() - S.started))
```

The reporter prints `SUM` before the per-test rows so a log truncated after the summary still
shows the totals. The scorer must therefore not assume ordering.

### 8.2 Scoring recipe

The client log is `<build>Logs.log`. Engine `print` lands there as
`Info [FLog::CreatorOutput] <text>`. Module-console prints land as `print: <text>`. Find the
first `EUNC|` in the line and parse from there, so both channels work.

Expect the run to be scored from `Logs.log`, not from the console port. The console listener on
1213 only receives frames that the module's own `print` hook enqueues, and that hook is installed
on the isolated VM's state, not on the engine thread. Keep `executor-workbench console` for
module-env work; it will stay silent for an engine-VM run.

```powershell
$lines = Get-Content -LiteralPath $log -Encoding utf8
$marks = foreach ($line in $lines) {
    $i = $line.IndexOf("EUNC|")
    if ($i -ge 0) { $line.Substring($i).TrimEnd() }
}

$hdr = $marks | Where-Object { $_ -like "EUNC|HDR|*" } | Select-Object -Last 1
if (-not $hdr) { throw "no EUNC header, run invalid" }
$runid = ($hdr -split "\|")[2]
$total = [int](($hdr -split "\|")[3] -replace "total=", "")

$rows = foreach ($m in $marks) {
    if ($m -like ("EUNC|T|" + $runid + "|*")) {
        $p = $m -split "\|"
        [pscustomobject]@{ Category=$p[3]; Name=$p[4]; Status=$p[5]; Seconds=[double]$p[6]; Detail=($p[7..($p.Count-1)] -join "|") }
    }
}
# dedupe, last wins
$byKey = @{}
foreach ($r in $rows) { $byKey[$r.Category + "/" + $r.Name] = $r }
$rows = @($byKey.Values)

if ($rows.Count -ne $total) { throw ("incomplete run: " + $rows.Count + " of " + $total) }
if ($total -ne 195) { throw ("unexpected manifest size: " + $total) }
if (-not ($marks | Where-Object { $_ -like ("EUNC|DONE|" + $runid + "|*") })) { throw "run did not finish" }

$pass = @($rows | Where-Object Status -eq "pass").Count
$fail = @($rows | Where-Object Status -eq "not_passed").Count
$unk  = @($rows | Where-Object Status -eq "unknown").Count
$skip = @($rows | Where-Object Status -eq "skipped").Count
$score = [math]::Round(100.0 * $pass / $total, 2)
"run=$runid total=$total pass=$pass fail=$fail unknown=$unk skip=$skip score=$score"

$rows | Group-Object Category | ForEach-Object {
    $p = @($_.Group | Where-Object Status -eq "pass").Count
    "{0,-15} {1,3}/{2,-3} {3,6}%" -f $_.Name, $p, $_.Count, [math]::Round(100.0 * $p / $_.Count, 1)
}
```

Invalidating conditions, all of which must throw rather than produce a number:

- no `HDR`, or several headers with different run ids and rows that do not match one of them.
- row count not equal to the header's total, or total not 195.
- no `DONE` for that run id (crash mid-run).
- duplicate `category/name` with conflicting statuses (the reporter should never emit that; if it does,
  the run is suspect).
- a `SUM` line whose counts disagree with the recomputed counts.

The existing `scripts/eunc-report.ps1` cannot be reused as-is: it parses `print: `, keys on
emoji, and derives the category by splitting the test name on `_`, which produces wrong buckets
(`base64_encode` becomes category `base64`). Replace it with the script above.

## 9. sUNC and UNC

### 9.1 sUNC, live

Only one honest configuration exists: the client must be in place `<sunc-place-id>`, with
`ReplicatedStorage` containing `Let em in` and `poooop`, and network on. Otherwise
`bootstrap_sunc` returns `nil, false, "dedicated test place required"` and teleports the
client away. Do not put it in the eUNC run: one run, one suite, one log.

Capture: wrap the last line.

```lua
-- last line of the bundled sUNC chunk, one line changed
return bootstrap_sunc((getgenv and getgenv()) or _G)
```

Then emit, from the returned `ordered_results` and the third return table:

```text
SUNC|T|<runid>|<test>|<pass|fail|skip>|<detail>
SUNC|SUM|<runid>|total=<n>|pass=<n>|fail=<n>|skip=<n>|rate=<pct>
SUNC|DONE|<runid>
```

Fields on each `ordered_results` entry: `test` (`name` is a duplicate), `passed`,
`skipped`, `detail`. The third return value already carries `passed`, `failed`,
`skipped`, `total`, `evaluated`, `success_rate`; trust the recomputed counts and
print both if they disagree.

Do not score sUNC from its own console output: it prints "Total tests failed: N" and a Discord
result link, not a per-test table, and the strings contain emoji and Cyrillic. Score the returned
table.

### 9.2 sUNC, static

Keep using `out/sunc-requirements.json` and `docs/SUNC-PREFLIGHT.md` as the requirement list.
That is the honest artifact until the client can sit in the dedicated place. 81 executor names, 42
Luau builtins, 72 ordered plan entries, 7 network-gated and 2 filesystem-gated tests.

### 9.3 UNC

There is no official UNC suite in the archive. Options and their cost:

- KUNC (archive 3027): requires a server with three remotes and a nonce handshake. Adding that
  server to a place we control is possible, but it is a new service to maintain, and the anti-spoof
  design means results are only as good as the server.
- WhyWRD tester (archive 2969): 1,193 lines, needs `loadstring` and `game:HttpGet` for a UI
  library before the first test. Two unavailable features for one optional suite.
- Gay Environment Check (archive 2833): small, self-contained, no network, 10 tests with real
  assertions. Best value per line of work, but not a 195-test benchmark.

Recommendation: eUNC is the UNC-family coverage for this harness. Add the 10-test environment check
as a smoke test. Revisit KUNC only if a server is already being stood up for other reasons.

## 10. Honesty checklist

### 10.1 A passing test proves

- The named global existed and was callable inside the real game VM, in the game process, on the
  engine interpreter path our module drives.
- For behavioral tests, that the specific assertion in that file was true at that moment.
- For tier B shims, that our Lua implementation of that algorithm is correct, nothing about the
  module.
- That the engine survived the test and printed the record (a crash produces no `DONE`).

### 10.2 A passing test does not prove

- That the capability is implemented in C++ by this module. Tier B passes are ours, not the
  executor's.
- That hooks exist at the C level, that `hookfunction` chains behave, that closures survive
  `newcclosure`. All of that stays unknown with the prelude alone.
- That the feature works in another place, after a respawn, or on another client version.
- That the suite ran unmodified. The loader is replaced by the inlined bundle; test bodies and
  scoring are not.
- That a game cannot detect the harness. The shims are visible globals in the game VM.
- Comparability with an executor's own eUNC score. A real executor runs the stock loader with
  `loadstring` and would pass some tests that stay unknown here (and fail others for its own
  reasons).

### 10.3 Expected numbers

| Configuration | Expected passes | Note |
|---|---:|---|
| No prelude, bundle only | 0 | every test reports unknown or fails to load |
| Honest prelude, engine VM, no C++ change | 15 (7.7%) | 4 base64, 2 hash, 1 hmac, 5 environment, 3 identification; 14 if the HMAC vector gate is skipped, 13 if base64 is also dropped |
| Prelude plus the tier C bridge | up to 104 (53%) at name level | behaviour is a second gate, calibrate |
| Any run above 104 without new C++ | suspicious | find which fake was installed |
| Drawing category all pass | fake | `Drawing` was made callable |
| `websocket_*`, `request_*`, `metatable_*`, `*_isolation` pass | fake | invented names were defined |
| `decrypt`, `aes_decrypt` pass | suspicious | lenient decrypt expected |
| `getchildren`, `getdescendants`, `cloneref`, `gethiddenproperty` pass | suspicious | they call `fn(nil)`; a pass means nil was tolerated |

### 10.4 What a failure means

A failed or unknown test means the name was not reachable from this Lua state. It is not evidence
that the module lacks the code, and it is not a regression signal until the tier C bridge exists.
Track the score for the same build over time, not against a public executor's screenshot.

## 11. Open items

1. Write `out/eunc-prelude.lua` per section 5.2, with a real SHA-256 and a real RFC 4231 vector,
   and run it once to collect `EUNC|CAP` lines. Those lines decide several open questions
   (`game.HttpGet`, the actual `debug` surface, whether `bit32` is present).
2. Write the bundle generator (section 6.1) plus split mode. Keep the eUNC sources pinned by
   sha256 in the generated header so a silent source change is visible.
3. Add `engineenv.txt` and `RegisterEngineEnvironment` (section 5.5). That is the only
   honest path above 15 passes.
4. Replace `scripts/eunc-report.ps1` with the scorer in section 8.2, or keep both and mark the
   old one deprecated.
5. Decide the sUNC policy: dedicated place only, or static-only. Do not run it in the test place.
6. Re-check eUNC's manifest against upstream before pinning. 22 of its 195 entries are not testable
   as written; a fork that fixes the fixtures would be a better long-term benchmark, and this
   document is the list of what to fix.
