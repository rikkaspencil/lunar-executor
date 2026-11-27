# Suite sources: UNC, Myriad, sUNC, eUNC

Research date: 2026-11-27. Everything below was fetched and read only. No suite was
executed, and nothing from the local paste archive was run.

Target: the executor in this repo must reach 98 percent on the suites below. This
document records where each suite actually lives, what it measures, how it scores,
what it needs at runtime, and how many failures 98 percent still allows.

## 1. Summary table

| Suite | Version / pin | Source | SHA256 (entry script) | License | Runtime requirements | Scoring | Place dependency | Network dependency |
|---|---|---|---|---|---|---|---|---|
| UNC (UNCCheckEnv) | commit `305c31e4f469c056812c9f412c9a4d78293021bc`, 2024-05-04, retired | https://github.com/unified-naming-convention/NamingStandard | `068447242986b338036a4a80288762ea20be51e6b2d6e4c14530a83e33cbb1a9` (UNCCheckEnv.lua, 29163 B) | none in repo (no LICENSE file) | Luau executor; file API plus a writable `.tests` folder; `request`, `WebSocket`, Drawing | `rate = round(passes / (passes + fails) * 100)` over 83 functional checks | none, any place | yes: httpbin.org, ws://echo.websocket.events |
| Myriad standards | v2.2.1 (release 2026-11-24), repo HEAD `7c5f0ef913cfe21c81f10b264414742da45bf660` | https://github.com/Standard-2/Myriad | `e849e37a9008a9d7b33c69672967631f4377d406aeb528ec684388191c30796c` (myriad.luau, 968420 B) | MIT, (c) 2026 Standard-2 | Luau executor with UI input; game RemoteEvent `connected`; result upload | status 200 = pass, everything else fails; summary tested/passed/failed/excluded | yes: game 79035306837882 | yes: request/WebSocket checks and result upload to myriad.tools |
| sUNC | no version string published; script build last changed 2026-04-14 | https://script.sunc.io/ (loader) -> https://github.com/senS24th/es-unk-stuff | `d7140e4f75468f89c1d7317862c9395c89619314fee1acde1f1c2f3871cf79f8` (sUNCm0m3n7.lua, 2111605 chars) | closed source, obfuscated, no license | Luau executor, console, Result upload (`r.sunc.io`), Drawing, filesystem | per-function pass/fail, final score, signed result page; formula not published | yes: place <sunc-place-id>, ReplicatedStorage `Let em in` and `poooop` | yes: bot upload plus request/WebSocket checks |
| eUNC | snapshot `c6b81a9a92e4f5a8c46cb73f5d103800129ba635`, 2026-11-27, no tags/releases | https://github.com/EnhancedUNC/eUNC | `7cbcbcf485d2839f4aa91eae56b842e39b694dfaed3498229882b86bfe641f83` (src/main.lua, 10805 B) | MIT, (c) 2026 EnhancedUNC | `game:HttpGet` and `loadstring` required (it downloads its own test files), console only | `score = passed / total * 100`, unknown and skipped count against it | none, any place | yes, hard requirement: about 194 HTTPS fetches from raw.githubusercontent.com before any test runs |

Every downloaded file is listed with its SHA256 in
`out/tests/MANIFEST.sha256` (223 files).

## 2. What 98 percent actually allows

The pass budget differs a lot per suite. eUNC counts "unknown" and "skipped" as
misses, and Myriad fails any check whose call errors, so a dead network can drag a
perfect implementation under the bar.

| Suite | Checks that count | Max non-passing at 98 percent | Pass rate at that budget | Next failure |
|---|---|---|---|---|
| UNC | 83 | 1 | 82/83 = 98.80 | 81/83 = 97.59 |
| Myriad standards | 145 | 2 | 143/145 = 98.62 | 142/145 = 97.93 |
| sUNC | 105 | 2 | 103/105 = 98.10 | 102/105 = 97.14 |
| eUNC | 194 | 3 | 191/194 = 98.45 | 190/194 = 97.94 |

Practical reading: Myriad and sUNC are the binding constraints. eUNC is by far the
softest (see 3.4), and UNC is retired and frozen, so passing it is a side effect of
implementing Myriad's closure, instance and debug checks properly.

## 3. Per suite

### 3.1 UNC: Universal Naming Convention environment check

What it is. The original standard, published by the UNC organization, with the
checker script in the root of the standard repo. The repo README says it plainly:

> UNC Has Retired ... Today, it's founders at (Script-Ware) have stopped engineering
> script execution software for Roblox where these functions are used.

It still defines the names most executors advertise, and the checker is still what
people mean by "UNC test". No tags, no releases, no LICENSE file (so no granted
rights to redistribute), 131 stars, last commit 2024-05-04.

Source layout: `api/*.md` (the spec), `UNCCheckEnv.lua` (the checker),
`CONTRIBUTING.md`, `TEMPLATE.md`.

How to get it:

```
curl -L -o out/tests/unc/UNCCheckEnv.lua https://raw.githubusercontent.com/unified-naming-convention/NamingStandard/305c31e4f469c056812c9f412c9a4d78293021bc/UNCCheckEnv.lua
```

How to run it: paste the script into the executor in any place, or

```luau
loadstring(game:HttpGet("https://raw.githubusercontent.com/unified-naming-convention/NamingStandard/main/UNCCheckEnv.lua"))()
```

Output is console only: one line per check, then a summary block. The old README
claim that results are written to a file is stale; the current script only writes
inside `.tests/` while testing the filesystem, and never dumps a report file.

Scoring. `rate = math.round(passes / (passes + fails) * 100)`, printed as
"Tested with a N% success rate (passes out of total)". Missing aliases from the
second argument of each `test()` are counted separately ("N globals are missing
aliases") and do not change the rate.

Check counts. 106 `test()` entries: 83 have a functional callback and form the
denominator. 23 are presence-only placeholders that print "no test" and are not
scored: getcallingscript, rconsoleclear/create/destroy/input/print/settitle, dofile,
mouse1click, mouse1press, mouse1release, mouse2click, mouse2press, mouse2release,
mousemoveabs, mousemoverel, mousescroll, setrbxclipboard, messagebox,
queue_on_teleport, setclipboard, Drawing, WebSocket.

How a real executor passes it:

- Identity, not equality. `cloneref` must return a value that is `~=` the original
  while `compareinstances` returns true for the pair, and writes through the clone
  must land on the original instance.
- Closure plumbing must be real: `hookfunction` returns the original closure,
  `newcclosure` hides the Luau closure from `iscclosure`/`islclosure`,
  `clonefunction` produces an independent closure, `getscriptclosure` recovers a
  closure from a script instance.
- Metatable work needs the raw table plus a working readonly toggle:
  `getrawmetatable` -> `setreadonly(false)` -> mutate -> `setreadonly(true)`,
  and `hookmetamethod` must return the original and let `getnamecallmethod` report
  `__namecall` from inside the hook.
- Instance reflection must hit a real property: `gethiddenproperty` and
  `sethiddenproperty` on a property that is actually hidden, `isscriptable` and
  `setscriptable` on the same property.
- Script APIs must return live data: `getscriptbytecode` must be loadable bytecode
  for a real script, `getscripthash` must be stable for the same script,
  `getrunningscripts`, `getloadedmodules`, `getscripts` must not be empty lists.
- Debug constants and stack edits: `debug.getconstant(s)`, `debug.setconstant`,
  `debug.getstack`, `debug.setstack`, `debug.setupvalue` all mutate a live proto.
- Drawing enum values are fixed: Fonts UI=0, System=1, Plex=2, Monospace=3;
  `isrenderobj` true for a Drawing object and false for a plain table;
  `getrenderproperty`/`setrenderproperty` round-trip on Visible.
- `fireclickdetector` needs a ClickDetector it creates in Workspace, so the signal
  path has to work, not just the function.
- `request` builds `{Url = "https://httpbin.org/user-agent"}` and expects a body;
  `WebSocket.connect` dials `ws://echo.websocket.events` and expects
  Send, Close, OnMessage, OnClose.

Known tricky tests, specifically:

- `request` and `WebSocket.connect` fail on an offline machine. They are part of
  the 83, so an offline run caps at 81/83 = 97.59, under the bar.
- Filesystem checks write `.tests/...`, including a file without an extension
  (`.tests/writefile`) that must still be readable as `.tests/writefile.txt`.
  The test tolerates either behaviour but reports which one the executor chose.
- `getcustomasset` writes a file then expects an `rbxasset://` style path back.
- `getconnections`, `firetouchinterest`, `getcallbackvalue`, `sethiddenproperty`
  and `setthreadidentity` all need the real userdata path; faking a table fails.

Version drift: frozen since 2024-05-04. It predates `filtergc`, `saveinstance`,
`decompile`, `getfunctionhash`, the console API split and the file dialog API, so
passing UNC says nothing about those.

### 3.2 Myriad: the current general validity test

What it is. "An open-source standardization, functionality, and mitigation testing
suite for executors", maintained by Standard-2, and explicitly built to replace the
fragmented post-UNC forks. It is the successor that the executor community quotes
now, and the repo this project's UI already points at.

- Repo: https://github.com/Standard-2/Myriad (MIT, (c) 2026 Standard-2)
- Mirror: https://github.com/Proton-Utilities/Myriad carries the same description and
  the same 2026-11-27 push timestamp. The `loadstring` URL hardcoded in this repo's
  `module/Renderer/ui/ui.cpp` uses that mirror and resolves to the identical
  `myriad.luau` (968420 bytes), so it works, but the canonical source to cite is
  Standard-2.
- Release: v2.2.1, published 2026-11-24; repo HEAD 2026-11-27
- Docs: https://docs.myriad.tools, results site https://myriad.tools
- Testing game: https://www.roblox.com/games/79035306837882

It is four suites in one script:

| Part | Size | What it does |
|---|---|---|
| Standards | 145 check modules, 19 groups | Behavioural checks of the UNC-plus-extra surface |
| Vulnerabilities | executor / escapes / leaks / services blocklist | Expects the executor to block or refuse unsafe operations; produces a 0-100 rating |
| Stress | 4 checks | Threads, metatable churn, Drawing throughput, spam of the standards suite |
| Manual FileDialog | 33 view scripts | Interactive: a human has to pick files and folders in the dialog |

Standards groups (module counts): Actors 5, cache 3, Closures 10, crypt 9, debug 11,
Drawing 6, Environment 5, External 10, FileDialog 4, Filesystem 12, Input 15,
Instances 10, Metatable 7, Miscellaneous 10, Reflection 8, Scripts 11, Signal 1,
Signals 7, WebSocket 1.

How to get it:

```
curl -L -o out/tests/myriad/myriad.luau https://github.com/Standard-2/Myriad/releases/download/v2.2.1/myriad.luau
curl -L -o out/tests/myriad/api.luau    https://github.com/Standard-2/Myriad/releases/download/v2.2.1/api.luau
```

How to run it:

```luau
-- must be inside game 79035306837882, else the script refuses and copies the link
loadstring(game:HttpGetAsync("https://github.com/Standard-2/Myriad/releases/latest/download/myriad.luau"))()
```

Keybinds from `src/config.luau`: Ctrl+Shift+S standards, Ctrl+Shift+V
vulnerabilities, Ctrl+Shift+T stress. `src/main.luau` compares `game.PlaceId` to
79035306837882, then requires the `connected` RemoteEvent from `gameRefs`; if the
remote is missing it warns "Can't find dependency 'connected'" and returns. So the
first run after joining must be after the place finished replicating.

For automation, `api.luau` exposes `Standards.Checks.<group>.<name>()`,
`Standards.OnResult`, `Standards.OnComplete` and
`Standards.Run({ timeout, includes, excludes, checkpointDelay })`.

Scoring, exactly:

- Status codes: 200 pass, 0 call errored, 400 global not found, 401 dependency not
  found, 500 failed functionality, 501 missing alias. Only 200 counts as a pass.
- The upload summary is `{ tested, passed, failed, excluded }`; `failed` lists every
  non-200 check. Rate is passed/tested, with `includes`/`excludes` able to shrink
  `tested` (that is what `excluded` counts).
- Vulnerabilities invert the meaning: 200 secured, 400 vulnerable, 404 ambiguous, and
  `summary.rating` is the 0-100 score (example in the docs: 1 of 2 secured = 50).
- Results are uploaded and viewable at `https://myriad.tools/view/s/<id>` and
  `/view/v/<id>`, with JSON at `https://myriad.tools/api/results/{s|v}/{id}`.

How a real executor passes it. The suite is behavioural, so presence-only stubs get
caught by the per-case checks:

- Closures: `hookfunction` (17.8 KB of test code: layered hooks, original return,
  restore, `isfunctionhooked` around it), `restorefunction` (12 KB: closure pairs,
  layered hooks, an unhooked function), `getfunctionhash` stable per proto,
  `newcclosure` identity and metatable, `clonefunction` independence.
- Actors: `run_on_actor`, `isparallel`, `getactors`, plus
  `create_comm_channel`/`get_comm_channel` (8 KB each), so real Actor and
  communication-channel plumbing.
- Debug: `getinfo`, `getconstant(s)`, `setconstant`, `getstack`, `setstack`,
  `getupvalue(s)`, `setupvalue`, `getproto(s)` including an inactive proto.
- Environment: `getgenv` (shared write plus function environment), `getrenv`
  (a write visible to the caller), `getreg`, `getgc`, `filtergc` (name, hash,
  return shape, executor-ignore, single-field filters).
- Instances: `cloneref` with an xref-safe fixture, `compareinstances`,
  `getcallbackvalue` callback identity, `getconnections` field checks
  (Enabled, LuaConnection, ForeignState, Function, Thread), `firetouchinterest`,
  `fireproximityprompt`, `fireclickdetector`, `gethui`, `saveinstance`.
- Scripts: `decompile`, `getscriptbytecode`, `getscripthash`, `getscriptclosure`,
  `getsenv`, `loadstring`, `require`, `getrunningscripts`, `getloadedmodules`.
- Input: the whole input matrix (keyclick/keypress/keyrelease, mouse buttons, move
  abs/rel, scroll, clipboard).
- External: the console split (rconsoleprint/err/warn/info/name/clear/show/hide/input)
  and `messagebox`.
- Signals and Signal: `getsignalarguments`, `getsignalargumentsinfo`,
  `getsignalwhitelist`, `cansignalreplicate`, `replicatesignal`, `firesignal`,
  and `Signal.new` for custom signals.
- Reflection: `setsimulationradius`, `getrendersteppedlist`,
  `gethiddenproperty`/`sethiddenproperty`, `isscriptable`/`setscriptable`,
  `getthreadidentity`/`setthreadidentity`.
- Miscellaneous: `getfflag`/`setfflag`, `getfpscap`/`setfpscap`,
  `lz4compress`/`lz4decompress` with roundtrip, `request`, `identifyexecutor`,
  `queueonteleport`/`clearqueueonteleport`.

Known tricky tests:

- `hookfunction` and `restorefunction` are the heaviest checks in the suite; a
  trampoline that only swaps one proto will fail the layered cases.
- `filtergc` hash mode and `getfunctionhash` must agree with each other; a made-up
  hash function passes one and fails the other.
- `cloneref` is checked through a detached folder so a workspace listener cannot
  keep the original userdata alive (changed in 2.1.0 after issue 33). Naive
  implementations leak and fail the xref case.
- Actor checks fail hard if `Actor` / `run_on_actor` are stubbed, and the 8 KB
  channel tests need real message passing.
- The FileDialog group has 4 automated checks and 33 manual ones; the manual view
  needs a human in the loop, so a headless run should exclude FileDialog explicitly
  and say so, otherwise the rate is not comparable to published scores.
- Vulnerabilities is separate from standards: a 98 percent standards run says nothing
  about the rating, and `request` with a `file://` URL must be refused there.

Version drift: active, but let the tag be the pin, not main. HEAD was already one
commit past v2.2.1 at fetch time.

### 3.3 sUNC: senS' Unified Naming Convention

What it is. A closed-source, obfuscated checker that is stricter than UNC because it
verifies behaviour instead of presence. The docs are explicit about why it is
obfuscated: executors were faking their environments to satisfy UNC.

- Docs: https://docs.sunc.io (repo: https://github.com/sUNC-Utilities/docs)
- Version: not published (closed source, obfuscated build, no license)
- Official script: https://script.sunc.io/ (a 165 byte loader that chains to
  https://raw.githubusercontent.com/senS24th/es-unk-stuff/refs/heads/main/gitlab_just_doing_anything_ts_days/sUNCm0m3n7.lua)
- Original mirror named by the docs:
  https://gitlab.com/sens3/nebunu/-/raw/main/HummingBird8's_sUNC_yes_i_moved_to_gitlab_because_my_github_acc_got_brickedd/sUNCm0m3n7.lua

Note that the two builds differ: the GitHub copy served by script.sunc.io is
2,110,605 characters, the GitLab one 595,420. They are not the same build, and the
GitHub one is what the official loader actually pulls. Both are recorded in
`out/tests/sunc/`.

Scope: 105 functions across 13 libraries, per the live metadata API
(`https://docs.sunc.io/api/jumbo.json`, fetched 2026-11-27):
Environment 7, Scripts 11, Metatable 7, Debug 12, Reflection 8, WebSocket 2,
Signals 5, Drawing 6, Filesystem 13, Miscellaneous 4, Instances 11, Encoding 6,
Closures 13. The mini dump has 79 keys, and the docs site has 95 function pages, so
treat 105 as the check count and the docs as the per-check description source.

Place requirement, confirmed. As of sUNC v2.0 the script only runs inside the
official testing game. The readable "sUNC, liberated" variant in the local archive
(`<archive>/games/roblox/3214__sUNC script source/3214__sUNC script source.lua`,
read only, never executed) states it directly:

```
local SUNC_DEDICATED_PLACE_ID = <sunc-place-id>
-- gate:  ReplicatedStorage:FindFirstChild("Let em in")
-- report: ReplicatedStorage:FindFirstChild("poooop")
```

Behaviour on the wrong place: it logs
`sUNC auth[stage=place_check]: ReplicatedStorage.'Let em in' not found.` with the
current and expected PlaceId, calls `TeleportService:Teleport(<sunc-place-id>, LocalPlayer)`,
and expects the operator to re-run the script after the place loads. Missing the
reporter remote `poooop` breaks result submission. The place is distributed through
the sUNC Discord (https://discord.gg/FNNfTUpFYv), not as a public game link, so a
builder has to get that link from the server before the suite can run at all.

Handshake, as implemented in that variant: `'Let em in':InvokeServer(...)` primes the
session, then `'poooop':InvokeServer(...)` takes a warm-up payload and a challenge
string, and the server must echo the challenge back verbatim. The probe needs a real
`buffer` library (`create`, `writestring`, `writei8`) and an `identifyexecutor()`
that returns a string, because the executor name is serialized into the request and
must survive RemoteFunction marshalling along with nil positional arguments. In that
variant a rejected handshake is logged and the suite still runs ("auto-permit",
explicitly marked as a bypass); the stock build documented at docs.sunc.io gates the
run on the dedicated place, so treat a clean handshake as required for a comparable
result and do not read the variant's bypass as stock behaviour.

How to get it:

```
curl -L -o out/tests/sunc/script.sunc.io.loader.lua https://script.sunc.io/
curl -L -o out/tests/sunc/sUNCm0m3n7.github-mirror.lua https://raw.githubusercontent.com/senS24th/es-unk-stuff/refs/heads/main/gitlab_just_doing_anything_ts_days/sUNCm0m3n7.lua
```

How to run it, in the sUNC place:

```luau
getgenv().sUNCDebug = {
    ["printcheckpoints"] = false,
    ["delaybetweentests"] = 0,
    ["printtesttimetaken"] = false,
}
loadstring(game:HttpGet("https://script.sunc.io/"))()
```

Optional `["functionstotest"] = { ["cloneref"] = true, ["filesys"] = true, ["Drawing.new"] = true }`
restricts the run. Unselected functions show as untested, which is why a partial run
cannot be reported as a full score.

Scoring. Per function pass/fail with the failure reason printed at the top of the
Developer Console, then a final score. The result is uploaded and turned into a
short `r.sunc.io` redirect that leads to Numelon Rubis, where the result is
cryptographically signed and flagged unverified if tampered with. The exact
percentage formula is not published and cannot be audited because the script is
obfuscated; treat the reported "passed out of 105" as the number to quote.

How a real executor passes it. Every check is exercised as if a script used it:

- `cloneref` must hold identity semantics when the clone is used as a table key or
  compared with `compareinstances`; returning the same userdata fails.
- `hookmetamethod` plus `getnamecallmethod`: the hook has to fire for `__namecall`,
  report the method name, and be restorable.
- `getscriptbytecode` must return bytecode that actually loads, and
  `getscripthash` must match that bytecode for the same script.
- `gethui` must return a container that is not reachable from `game` through normal
  parent walks.
- `getconnections` must expose the real connection objects with their fields, not
  wrapper tables.
- Drawing must produce render objects whose properties read back and that appear in
  the draw list (`getrenderproperty`, `isrenderobj`).
- Filesystem is checked as a working tree: write, read, append, list, folders,
  delete, and custom assets.
- `filtergc`, `getgc`, `getreg` must return real GC and registry contents with the
  documented option shapes.

Known tricky tests:

- The whole suite is the tricky test. The docs warn spoofed globals fail because the
  checks drive the API and inspect the result, so an executor that ships a table of
  function names scores near zero.
- Console and identity checks depend on the real thread identity; a fake
  `getthreadidentity` is caught by round-tripping `setthreadidentity`.
- Running outside the dedicated place produces an auth failure, not a test result.
  Any CI-shaped workflow has to log into that place first.
- `buffer` and `identifyexecutor` are part of the handshake, not just the tests. An
  executor that strips nil varargs or cannot serialize buffer userdata through a
  RemoteFunction fails auth before a single check runs.

Version drift: no version string in the served build. The GitHub mirror's last
commit is 2026-04-14, so any score quoted against it is a 2026-04 build. The docs
mention v2.0 as the dedicated-place cutover.

### 3.4 eUNC: Enhanced UNC benchmark

What it is. A small, open-source, console-only benchmark by EnhancedUNC, MIT
licensed, advertising "No spoof, just proof". No tags, no releases; the pin is the
commit `c6b81a9a92e4f5a8c46cb73f5d103800129ba635` (2026-11-27).

Scope: 194 tests in 12 categories, all present on disk: closures 19, crypt 22,
debug 26, drawing 20, environment 16, filesystem 18, http 12, identification 7,
instances 16, metatables 17, scripts 11, websocket 10. The README still claims
"planned 193 but right now we have 39", which is stale: the manifest and the files
on disk carry 194, so quote the manifest, not the README.

How it runs, and this is the important part: `src/main.lua` does not bundle the
tests. It fetches each manifest entry at run time:

```
BASE_URL = "https://raw.githubusercontent.com/EnhancedUNC/eUNC/main/"
game:HttpGet(BASE_URL .. "src/tests/" .. path)  ->  loadstring(source, "@" .. path)
```

with 6 concurrent workers. So eUNC requires a working `game:HttpGet`, a working
`loadstring`, outbound HTTPS to raw.githubusercontent.com, and it executes whatever
is on the `main` branch at that moment, not the pinned snapshot. Offline, every test
becomes unknown and the score collapses.

How to get it:

```
curl -L -o out/tests/eunc/eUNC-c6b81a9a92e4f5a8c46cb73f5d103800129ba635.zip https://codeload.github.com/EnhancedUNC/eUNC/zip/c6b81a9a92e4f5a8c46cb73f5d103800129ba635
```

How to run it: execute `src/main.lua` in any place with a standard executor. Output
is console only (banner, one line per test, then executor name, duration, passed /
failed / unknown / skipped, score, eID). There is no upload.

Scoring, exactly:

```lua
report.score = report.total > 0 and (report.passed / report.total) * 100 or 0
```

`report.total` includes unknown and skipped, so an inconclusive test is as expensive
as a failure. A test is "pass" only if its `Run` returns true (or `Util.expect` with
a true condition); a thrown error becomes unknown, not a fail.

How a real executor passes it: the functional subset is ordinary UNC work
(`hookfunction` round trip, `checkclosure`, `newcclosure`, `crypt` vectors,
`debug.*`, `drawing.*`, filesystem round trip, instances, metatables, scripts).
The real catch is the fetch path:

- `game:HttpGet` must work from an executor thread and return the file text.
- `loadstring` must accept a chunk name and run 194 separate chunks.
- No place restriction, but the http and websocket categories still need real
  network egress if they are to be anything better than unknown.

Known tricky tests, and a warning about the score:

- 88 of the 194 tests are existence-only stubs that return
  `Util.expect(true, "API exists and is callable; no safe generic fixture is defined")`.
  They pass as soon as the function exists. That is why a 98 percent eUNC score is
  cheap and should never be reported as evidence of behavioural support.
- Because unknown counts in the denominator, a flaky fetch or a missing optional API
  costs exactly as much as a broken implementation. Fix the transport before
  trusting the number.
- The suite executes remote code from an unpinned branch. If reproducibility
  matters, run it from a vendored copy and record which commit was actually served,
  or the score is not comparable over time.

Version drift: fast-moving (README stale, code ahead of it), no tags, so pin by
commit and re-pin deliberately.

## 4. Local archive corroboration (read only)

These copies were hashed and read, never executed. They are useful for offline
comparison, not as a source of truth.

| File | Bytes | SHA256 | Note |
|---|---|---|---|
| `<archive>/games/roblox/2573__internal executor/YuB_X_J2_/myriad.luau` | 781773 | `6509dd72a967ad032f3b439bdd7e89891508f639448c837d6f98fcbea56c8af4` | older Myriad build, not v2.2.1 (968420) |
| `<archive>/games/roblox/3214__sUNC script source/3214__sUNC script source.lua` | 312398 | `7eb238a3206b25391ff58b8bd014029dcd2545822438451e84b9af1f910887db` | readable "sUNC, liberated" variant; source of the place id and remote names above |
| `<archive>/games/roblox/2545__external executor/Syntax Executor (Open Source)/src/execution/unc_payload.h` | 27548 | `1ee4ee7c32f4fee5b9928f88ea6fde638f034f60e3de2ad39e2c6a21bb3e63e8` | an executor's embedded UNC copy |
| `.../src/execution/sunc_payload.h` | 7207 | `d111a4a0e3a95afe61562646d7f1564149f02e66179edacffe7f048eca0a0032` | embedded sUNC stub, 7 KB, far too small to be the real suite |

The 7 KB `sunc_payload.h` deserves a closer look: it is not a copy of the suite, it
is a spoof shim. It fabricates `cloneref` as a `newproxy(true)` table with an
`__index` forwarder, an `__eq` that compares through a weak map, and a
`print("[SUNC] cloneref OK")` line, then does the same for `compareinstances`.
That is exactly what sUNC's identity checks and Myriad's detached-folder xref case
are built to catch. Treat "we pass sUNC" claims from leaked executor sources with
that in mind, and ask for the `r.sunc.io` / `myriad.tools/view` link instead.

## 5. What is in out/tests

```
out/tests/
  MANIFEST.sha256            223 lines, "<sha256>  <relative path>"
  unc/                       UNCCheckEnv.lua, README.md, CONTRIBUTING.md
  myriad/                    myriad.luau (v2.2.1), api.luau, CHANGELOG.md, LICENSE
  sunc/                      script.sunc.io.loader.lua, sUNCm0m3n7.github-mirror.lua,
                             sUNCm0m3n7.gitlab.lua
  eunc/                      eUNC-<sha>.zip plus the extracted tree (src/, docs/, LICENSE)
```

Verification, from the repo root:

Linux, from `out/tests`:

```
sha256sum -c MANIFEST.sha256
```

Windows, from `out/tests`:

```powershell
Get-Content MANIFEST.sha256 | ForEach-Object {
    $h, $p = $_ -split '  '
    if ((Get-FileHash $p -Algorithm SHA256).Hash.ToLower() -ne $h) { "MISMATCH $p" }
}
```

## 6. Caveats and open items

- Nothing here was executed. Every claim about behaviour comes from reading the
  scripts, the docs, or the release metadata.
- sUNC's exact per-check list and scoring formula are not auditable while the build
  is obfuscated. 105 is the documented function count, not a guarantee that each
  function is exactly one scored check.
- Myriad's FileDialog manual view needs a human. A headless 98 percent run should
  exclude that group and the exclusion should be stated next to the number.
- UNC has no license file, so vendoring it is legally murkier than Myriad (MIT) or
  eUNC (MIT). Keeping it under `out/tests` as a fetched artifact rather than in the
  shipped source tree is the safer arrangement.
- The 98 percent budgets in section 2 assume Myriad is run without includes/excludes
  and eUNC is run with a healthy network.
