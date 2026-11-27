# sUNC 2.1.5 preflight: required API surface and offset priority

Static preflight for `tests/sunc/sunc.lua`. No execution, no network, no Roblox, nothing from
`<archive>` loaded or run. Read-only against `module/`.

## What was parsed

- Source: `tests/sunc/sunc.lua`, 6,483 lines, sha256 `7eb238a3206b25391ff58b8bd014029d...` (whole file parsed, not sampled).
- Ordered run list: `TEST_PLAN` at lines 5997-6074, 72 entries. That table, plus the
  `before`/`after` checkpoint labels and `environment.<name>` references, is the authority for
  order and for the API names below.
- Distinct names: 136. Executor-provided: 81.
  Roblox/Luau builtins the suite also touches: 42. Suite-internal fixture values
  (telemetry strings, tokens): 13.
- Machine-readable output: `out/sunc-requirements.json` (name, group, line, expected provider,
  direct reference count, owning test, plan order, network/filesystem/prerequisite flags).

## Surface by group

| Group | Names | Expected provider |
|---|---:|---|
| script (getgenv, getreg, getgc, getloadedmodules, getscripts, getscriptclosure, getscripthash, getscriptbytecode, decompile, identifyexecutor, filtergc, getrawmetatable) | 18 | `module/RBX/environment/env.cpp` (build/obj/env.obj) |
| closures (hookfunction, hookmetamethod, restorefunction, clonefunction, newcclosure, iscclosure, islclosure, isexecutorclosure, checkcaller, getnamecallmethod, getcallingscript) | 11 | `module/RBX/environment/hooks/hooks.cpp` (build/obj/closures.obj) |
| instances (getinstances, getnilinstances, compareinstances, cloneref, gethui, getcallbackvalue, gethiddenproperty, sethiddenproperty, setscriptable, isscriptable, setreadonly, isreadonly, setthreadidentity, getthreadidentity, getthreadcapabilities) | 15 | `module/RBX/environment/env.cpp` (build/obj/execution.obj) |
| debug (debug.getproto/getconstant/setconstant/getupvalue/setupvalue/getprotos/getupvalues/getstack/setstack/getinfo/getconstants, debug.info) | 4 | Luau debug extension (build/obj/debug.obj) |
| signals (getconnections, firesignal, replicatesignal, fireclickdetector, firetouchinterest, fireproximityprompt) | 6 | `module/RBX/environment/hooks/hooks.cpp` (build/obj/hooks.obj) |
| filesystem (writefile, readfile, appendfile, isfile, isfolder, makefolder, listfiles, delfile, delfolder, loadfile, getcustomasset) | 11 | build/obj/filesystem.obj |
| drawing (Drawing.new, Drawing.Fonts, cleardrawcache, isrenderobj, getrenderproperty, setrenderproperty) | 5 | `module/Renderer/graphics.cpp` (build/obj/drawing.obj, drawingimmediate.obj) |
| http (request, setclipboard, WebSocket.connect) | 3 | `module/Utilitys/Communication/Communication.cpp` (cpp-httplib, ixwebsocket) |
| encoding (base64encode, base64decode, lz4compress, lz4decompress) | 4 | build/obj/crypt.obj |
| cache (cache.invalidate, cache.iscached, cache.replace) | 4 | build/obj/cache.obj |

Note: 42 of the 136 names are Roblox/Luau builtins (`task`, `typeof`, `Instance`, `Vector3`, `buffer`,
`newproxy`, `loadstring` ...). They are not executor libraries, but several (`buffer`, `newproxy`,
`loadstring`, `debug.info`) are probed as compatibility gates and will fail a test if the Luau
runtime is too old.

## Priority for a first pass

Offset status from `out/offsets-resolved.json`: 9 confirmed, 20 unresolved or
candidate. Order below is the order that unblocks the most tests per unit of work.

### P0, execution core (nothing runs without these)

| Symbol | Status | RVA | Why first |
|---|---|---|---|
| Print | confirmed 0.98 | 0x1BF4F90 | no console output means the suite looks hung instead of failing |
| Luau_Execute | confirmed 0.97 | 0x258E0C0 | entry point for every `loadstring`/`load` chunk |
| luaD_throw | confirmed 0.80 | 0x2551BB0 | wrong value turns a caught Luau error into a process kill |
| LuaVMLoad | **unresolved** | none | no compiled chunk loading, so no closures and empty getreg |
| ScriptContextResume | candidate 0.80 | 0x49E7330 (recorded 0x41D21D0) | resume path for task/script context; two independent RVAs disagree, 176/512 body bytes differ |
| GetLuaStateForInstance | **unresolved** | none | instance to script binding behind getsenv, getscriptfromthread, getscriptbytecode |

### P1, environment and closures (32 of 81 executor names)

Needs the P0 set plus `Scheduler_TaskScheduler` (0x8DA5D98, cited), `FakeDataModelPointer`
(0x8E16368, cited), `TaskDefer` (0x310E230, confidence 0.55, candidate differs from recorded), and
the closure/proto structures. This is the tier that decides whether hookfunction, getgc, filtergc
and newcclosure pass; almost every later test declares one of them in `requires`.

### P2, instances and signals

`GetCapabilities` (0x1C31460, confirmed 0.85), `ClassDescriptor_GetProperty` (0x1C2F7D0, confirmed
0.98), `DisconnectConnect` (0x40F6670, confirmed 0.72), `FireMouseClick` family (0x3B3CAC0,
0x3B3E030, 0x3B3E1D0, all confirmed). Still unresolved: `InstanceBridge_Push`, `CastArgs`,
`FireProximityPrompt`, `FireTouchInterest`. Consequence of a wrong value here is narrower: one or
two tests fail, not the whole suite.

### P3, filesystem, http, encoding (no new dump offsets)

Pure module code. Two plan entries are gated by `filesystem = true` (filesystem, getcustomasset) and
seven by `network = true` (base64encode, base64decode, request, loadstring[simple],
loadstring[complicated], getcustomasset, WebSocket.connect). In a no-network run those must be
skipped, not failed. This is worth knowing before reading a result table: the two base64 tests are
network-gated, so a green encoding group does not prove encoding works offline.

### P4, drawing

Depends on the D3D11 Present hook and the renderer in `module/Renderer/graphics.cpp`, not on dump
offsets. Last, because no other test requires it.

## Expected failure signature per wrong offset

- **Print**: silent console, no "STARTING sUNC test" banner, runner reports a timeout with zero results.
- **Luau_Execute**: loadstring returns an error for every chunk, loadstring[basic] and
  loadstring[environment] fail, getgc/getreg empty.
- **luaD_throw**: the first Luau error that pcall should catch terminates the client instead, so results
  stop mid-table and the log ends without a summary.
- **LuaVMLoad**: no closures produced, hookfunction and newcclosure fail as "required function is
  unavailable" rather than as behavioural mismatches.
- **ScriptContextResume**: coroutine yield/resume inside a test kills the process or leaves the wrong
  thread identity; firesignal and getconnections can look fine while loadstring[environment] fails.
- **GetLuaStateForInstance**: getsenv, getscriptfromthread, getscriptbytecode and decompile fail
  together, while getscripts and getrunningscripts still pass.
- **TaskDefer / TaskScheduler**: `wait_until` burns its 120 attempts and every async test times out
  at once, which reads like a hang rather than a per-test failure.
- **GetCapabilities**: setthreadidentity, getthreadidentity, getthreadcapabilities. Both identity
  tests are already marked `prerequisite_reason` in the plan, so treat a failure there as expected
  for the first pass, not as a regression.
- **ClassDescriptor_GetProperty**: gethiddenproperty, sethiddenproperty, isreadonly, setreadonly fail
  together; sethiddenproperty is prerequisite-flagged too.
- **InstanceBridge_Push / CastArgs**: property read/write of non-trivial types fails while simple
  properties pass, which looks like a per-property bug instead of one bad offset.
- **Fire* family**: fireclickdetector, fireproximityprompt, firetouchinterest fail with a structural
  error from the target instance, not a silent no-op.

## Gaps to close before a live run

1. Re-match `ScriptContextResume` and decide between 0x49E7330 and 0x41D21D0 from an independent
   xref, do not average them.
2. Resolve `LuaVMLoad`, `GetLuaStateForInstance`, `InstanceBridge_Push`, `CastArgs`,
   `FireProximityPrompt`, `FireTouchInterest` (currently no signature or a mismatch).
3. Raise `TaskDefer` confidence from 0.55 or mark it candidate in the header generator.
4. Confirm the env actually registers the 81 executor names above; `out/sunc-requirements.json`
   is the checklist. Anything missing will be skipped silently by the suite's prerequisite logic.
5. Only then run a live pass with `allow_network = false` and expect the seven network-gated tests
   to be skipped.

## Uncertainty

- Group and provider mappings are heuristic name-based assignments, not imports of the module's
  registration table. The module sources available here are the environment/hooks/execution files;
  the library bodies for closures/debug/crypt/cache appear only as build objects in
  `module/build/obj/`, so provider attribution for those is inferred from object names.
- Line numbers are first static reference, not first runtime call.
- `sUNC_SIMPLE_LOADSTRING_URL` / `sUNC_COMPLICATED_LOADSTRING_URL` and the other fixture strings
  are excluded from the API count; they are suite internals, not executor surface.
