# eUNC run harness: sequence, records, and scoring

Status: implementation of `docs/REAL-TEST-HARNESS.md` sections 5 to 8. Nothing in this
document was run against a client. The files it describes are static and were syntax-checked
offline only.

This harness runs the real eUNC suite (195 tests, 13 categories) on the engine VM path, with a Lua
shim prelude that only installs capabilities it can genuinely provide, an inlined source bundle
that replaces `game:HttpGet` and `loadstring`, an ASCII record protocol, and a scorer that
refuses to print a number for an incomplete run.

## 1. Files

| File | Role |
|---|---|
| `out/eunc-prelude.lua` | Capability probe, honest shims, EUNC record helpers, local source-table loader. One chunk, ASCII, non-yielding, idempotent. |
| `scripts/eunc-bundle.mjs` | Generator. Reads `out/eUNC-repo/eUNC-main/src/**/*.lua`, inlines 195 tests plus 5 support modules as `function() <bytes> end`, writes `out/eunc-bundle.lua`. |
| `out/eunc-bundle.lua` | Generated suite. Reproducible from the pinned sources; do not edit. |
| `out/eunc-split/` | Optional split bundle, one chunk per module, written by `--split`. |
| `scripts/eunc-score.ps1` | Scorer. Parses `EUNC|` records from the client log and validates the run before reporting. |
| `docs/EUNC-RUN.md` | This file. |

## 2. Regenerate and verify the artifacts

From the repository root:

```powershell
node scripts\eunc-bundle.mjs
node scripts\eunc-bundle.mjs --split     # optional compile-isolation chunks
node --check scripts\eunc-bundle.mjs
```

The generator walks the whole `src` tree, refuses to run unless the manifest has exactly 195
entries and all of them exist as files, and prints the per-file sha256 pins into the bundle
header. Files present under `src/` but absent from the manifest (`main.lua` and the unused
helper modules under `tests/`) are listed as skipped, never silently inlined. The header digest is a
deterministic aggregate over the sorted source list, so a silent upstream change is visible in the
diff. Re-running the generator on the same sources produces byte-identical output.

Offline syntax check, if a Luau tool is available (none is vendored in the repo; a local
`luau-lsp analyze` works):

```powershell
luau-lsp analyze --platform standard out\eunc-prelude.lua out\eunc-bundle.lua
```

Expect zero `SyntaxError` lines. `TypeError: Unknown global 'game'` and similar are expected
without Roblox definitions files; they are not syntax failures.

The bundle preserves upstream bytes, including the emoji in `results.lua` and the timer glyph in
`runner.lua`. Those bytes are display-only. Every `EUNC|` record the harness emits is ASCII, and
the scorer does not read the emoji lines.

## 3. Preconditions

- Client injected, module on the minimal engine path (`minimode.txt` present; flags set through
  `scripts/lab.ps1 -Action flags`).
- `executor-workbench status` reports the CLI listening on 1212.
- A private or empty place. The prelude writes globals into the game VM's `_G`; on a live server
  that is a detection surface and a collision risk.
- `out/eunc-prelude.lua` and `out/eunc-bundle.lua` exist and were reviewed.
- Do not run sUNC in the same session. sUNC hard-gates on its dedicated place and teleports the
  client; one run, one suite, one log.

## 4. Exact run sequence

Set the paths once:

```powershell
$repo  = "<home>\Documents\<harness>\<workspace>\executor-rebuild"
$build = "$repo\module\buildNNN"          # the injected build
$log   = "$build\Logs.log"
$wb    = "$repo\workbench\target\release\executor-workbench.exe"
```

Clear the previous log first, otherwise the scorer sees stale records for an older run id:

```powershell
Remove-Item -LiteralPath $log -Force -ErrorAction SilentlyContinue
```

Step 1, shims and capability probe:

```powershell
& $wb exec "$repo\out\eunc-prelude.lua"
Start-Sleep -Milliseconds 700
```

Step 2, the suite:

```powershell
& $wb exec "$repo\out\eunc-bundle.lua"
```

Step 3, wait for the tail marker:

```powershell
$deadline = (Get-Date).AddSeconds(180)
while ((Get-Date) -lt $deadline) {
    if (Test-Path -LiteralPath $log) {
        if (Select-String -LiteralPath $log -Pattern "EUNC\|DONE\|" -Quiet) { break }
    }
    Start-Sleep -Milliseconds 500
}
```

Step 4, score:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File "$repo\scripts\eunc-score.ps1" -Build buildNNN
```

Ordering: the module drains `Shared::ExecutionRequests` in order, so the prelude always runs
before the bundle even without the sleep. The sleep exists so the CAP lines can be read before the
suite starts.

One-chunk variant: concatenating the prelude and the bundle into one file is allowed and more
reproducible, but concatenate bytes, not text (`cmd /c copy /b`), because the bundle carries
upstream display glyphs. Keep the two-send sequence during bring-up: each stage has its own marker.

### 4.1 Split mode, compile isolation

Use this whenever the bundle changes, or once per build after a compiler upgrade:

```powershell
node scripts\eunc-bundle.mjs --split
$dir = "$repo\out\eunc-split"
Get-Content -LiteralPath "$dir\RUN-ORDER.txt" -Encoding ascii | ForEach-Object {
    & $wb exec (Join-Path $dir $_)
}
```

The order file starts with `000-support.lua`, lists the 195 test chunks, and ends with
`900-run.lua`. Each test chunk is its own compilation unit, so one syntax error fails that one
request with the compiler message naming the chunk, instead of killing the whole bundle. The run
chunk warns when `splitCompiled` is lower than the manifest count. The prelude still runs
first, exactly as above.

## 5. Expected records

The prelude and the bundle write one record per line, `|` separated, with no field containing
`|`, CR, LF or tab. Engine `print` lands in `Logs.log` as
`Info [FLog::CreatorOutput] <text>`; module-console prints land as `print: <text>`. The
scorer takes the substring from the first `EUNC|` in a line, so both channels parse the same way.

Grammar:

```text
EUNC|HDR|<runid>|total=195|prelude=<0|1>|started=<epoch>
EUNC|CAP|<name>|<luau type or "error">
EUNC|SHIM|<name>|<A|B|C>|<ok|conflict|kat-failed|partial>
EUNC|NOPE|<name>|unimplemented
EUNC|PRELUDE|DONE|shims=<n>|runid=<runid>
EUNC|T|<runid>|<category>|<name>|<pass|not_passed|unknown|skipped>|<seconds>|<detail>
EUNC|SUM|<runid>|total=195|pass=<n>|not_passed=<n>|unknown=<n>|skipped=<n>|score=<0.00>
EUNC|DONE|<runid>|<elapsed>
```

A healthy start of a run:

```text
EUNC|HDR|1764278000-1234|total=195|prelude=1|started=1764278000
EUNC|CAP|getgenv|nil
EUNC|CAP|loadstring|nil
EUNC|CAP|game.HttpGet|function
EUNC|SHIM|getgenv|A|ok
EUNC|SHIM|getrenv|A|ok
EUNC|SHIM|identifyexecutor|A|ok
EUNC|SHIM|getexecutorname|A|ok
EUNC|SHIM|getexecutorversion|A|ok
EUNC|SHIM|base64encode|B|ok
EUNC|SHIM|base64decode|B|ok
EUNC|SHIM|hash|B|ok
EUNC|SHIM|hmac|B|ok
EUNC|SHIM|crypt|B|partial
EUNC|NOPE|loadstring|unimplemented
EUNC|NOPE|Drawing|unimplemented
EUNC|PRELUDE|DONE|shims=10|runid=1764278000-1234
```

Then, at the end of the suite:

```text
EUNC|SUM|1764278000-1234|total=195|pass=15|not_passed=0|unknown=180|skipped=0|score=7.69
EUNC|T|1764278000-1234|crypt|base64_encode|pass|0.001|Encoded Base64 correctly
EUNC|T|1764278000-1234|environment|getgenv|pass|0.000|API returned a value
EUNC|T|1764278000-1234|drawing|drawing_new|unknown|0.000|API unavailable: Drawing
EUNC|DONE|1764278000-1234|1.23
```

`SUM` is printed before the per-test rows so a log truncated after the summary still shows the
totals. The scorer never assumes ordering.

The CAP block is diagnostic, not a shim: it tells you what the engine VM really exposes on this
build. Two lines decide open questions from the design doc:

- `EUNC|CAP|game.HttpGet|function` means the index hook treats this thread as executor; the
  bundle does not need it, but option 2 in section 9 could.
- `EUNC|CAP|bit32|table` means the SHA-256 gates can run. Without `bit32` the hash and hmac
  shims print `kat-failed` and stay absent, which is the honest outcome.

## 6. Scoring

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\eunc-score.ps1 -Build buildNNN
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\eunc-score.ps1 -LogPath out\run.log
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\eunc-score.ps1 -LogPath out\run.log -Json
```

Output is ASCII text, or one JSON object with `-Json` (optional `-OutFile` writes UTF-8 without a
BOM). Text output starts with one machine-readable line:

```text
run=1764278000-1234 total=195 pass=15 not_passed=0 unknown=180 skipped=0 score=7.69
```

followed by a per-category table and the list of passing `category/name` keys.

The scorer throws, and prints no score, when any of these hold:

- no `EUNC|HDR` line, or no test rows matching any header run id;
- the header total is not 195 (or not the `-ExpectedTotal` value);
- the number of unique `category/name` rows differs from that total (incomplete run);
- no `EUNC|DONE` for the scored run id (crash mid-run);
- a duplicate `category/name` with conflicting statuses;
- a `EUNC|SUM` whose counts or score disagree with the rows;
- an unknown record type, an invalid status, or an unparseable seconds field.

If a log contains several runs, the scorer scores the newest header run id that has test rows,
prints a note about the older ones, and still requires `DONE` for the run it scored. Clear
`Logs.log` between runs to avoid ambiguity entirely.

## 7. The honest baseline: 15 of 195 (7.69%)

With the prelude and no C++ change, the expected result is 15 passes, 180 unknown, 0 failures,
score 7.69. The exact composition:

| Category | Tests | Names |
|---|---:|---|
| crypt | 7 | `base64_encode`, `base64_decode`, `base64_encode_binary`, `base64_decode_binary`, `hash`, `hash_sha256_vector`, `hmac` |
| environment | 5 | `getgenv`, `getrenv`, `identifyexecutor`, `getexecutorname`, `getexecutorversion` |
| identification | 3 | `identifyexecutor`, `getexecutorname`, `getexecutorversion` |

Why this is the honest number:

- The four base64 tests pass only after the prelude's KAT (`encode("Hello") == "SGVsbG8="`,
  `decode("SGVsbG8=") == "Hello"`). The binary variants exercise the same functions through
  `crypt.base64encode` and `crypt.base64decode`.
- `hash` and `hash_sha256_vector` pass only if the FIPS vector for `Hello` matches
  `185f8db32271fe25f561a6fc938b2e264306ec304eda518007d1764826381969`.
- `hmac` passes only if RFC 4231 case 2 matches
  `5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843`.
- The environment and identification passes come from the five tier A adapters, which describe this
  executor because it genuinely is the executor in this VM, not from any fixture.

If a gate fails on your build, the score drops and the reason is visible, with no fake in between:

| Condition | Score | Missing |
|---|---:|---|
| All gates pass | 15 (7.69%) | nothing |
| HMAC vector fails | 14 (7.18%) | `hmac` |
| SHA-256 vector fails | 12 (6.15%) | `hash`, `hash_sha256_vector`, `hmac` |
| base64 KAT fails | 11 (5.64%) | 4 base64 tests; the `crypt` table is not created |
| base64 and SHA-256 fail | 8 (4.10%) | only the 8 environment and identification passes remain |

Everything above 104 passes without a new C++ registration call is suspicious. The prelude
deliberately installs no name that would fake the following, and these are the pass patterns to
check first if a number looks too good:

- all 20 `drawing` tests passing: `Drawing` was made callable;
- any `websocket_*`, `request_*`, `metatable_*`, `*_isolation` or
  `*_persistence` pass: an invented name was defined;
- `decrypt` or `aes_decrypt` passing: a lenient decrypt was installed;
- `getchildren`, `getdescendants`, `cloneref`, `gethiddenproperty` passing:
  the nil instance argument was tolerated;
- `loadstring` passing: option 2 is in use, not option 1.

A run without the prelude scores 0: every test reports unknown with `API unavailable: <name>`
or the loader reports a missing support module.

## 8. What the score means

A pass means: the named global existed and was callable inside the real game VM, in the game
process, on the engine interpreter path this module drives, and the test's own assertion held at
that moment. A `DONE` record also proves the engine survived the whole suite; a crash produces
no `DONE` and the scorer throws.

What a pass does not mean:

- Tier B passes (`base64*`, `hash`, `hmac`) prove our Lua algorithm, not the module's
  C++ crypt library. The C++ path was not exercised.
- Tier A passes prove a shared global table and a self-reported identity. They do not prove
  isolation from game scripts, account binding, or version negotiation.
- No pass proves that hooks, closures, filesystem, HTTP, Drawing or WebSocket work in C++. Those
  names stay absent until the tier C bridge exists, and unknown is the correct score for them.
- The suite ran with a replaced loader (the inlined bundle), not with `loadstring`. Test
  bodies, the runner, the results module, the manifest and the score formula are unmodified.
- The shims are visible globals in the game VM. The harness is not stealthy.
- The number is not comparable to a public executor's eUNC screenshot. That executor runs the stock
  loader with `loadstring` and its own C++ environment.

What a failure or unknown means: the name was not reachable from this Lua state. It is not evidence
that the module lacks the code, and until the tier C bridge exists it is not a regression signal.
Track the score for the same build over time.

## 9. Local source table instead of game:HttpGet

The prelude exposes a loader at `_G.__EUNC.fetchSource(path)`. It resolves a source by trying,
in order:

1. `_G.EUNC_SOURCES`, a plain table of path to source text. Both `src/tests/x.lua` and
   `tests/x.lua` spellings resolve against it, and a full URL is normalized to its repo path.
2. `game.HttpGet`, but only if it is a real function. There is no stub: if the network fails,
   the loader returns `nil, reason`.

This is the serving half of option 2 in the design doc: expose `loadstring` in the engine state
through the tier C bridge, assign a source table generated from the repo, and point the real eUNC
loader at the local table. Option 1 (this bundle) does not need either feature.

The loader records its own counters in `_G.__EUNC.sources` (`localHits`, `network`,
`misses`). It never defines `game.HttpGet`, `HttpGetData` or any other network-shaped
global, so it cannot mask a missing capability.

## 10. Failure modes

| Symptom in the log | Meaning | Next step |
|---|---|---|
| no `EUNC|HDR` | the chunk never ran | check the CLI's "sent N bytes" and the task scheduler line |
| `EUNC|HDR` then nothing | crash or engine thread died mid-run | check the client process and the crash log |
| all tests unknown with `API unavailable` | prelude did not run, or ran in another state | check for `EUNC|PRELUDE|DONE` |
| all tests not_passed with `Module loading failed` | bundle-level failure | rerun split mode; the failing chunk is named |
| `EUNC|CAP|game.HttpGet|nil` | index hook did not treat the thread as executor | expected variant; sources are embedded anyway |
| `EUNC|SHIM|x|conflict` | the game already had that global | rerun in an empty place; the shim was skipped by design |
| `EUNC|SHIM|hash|B|kat-failed` | SHA-256 vector mismatch, or no `bit32` | do not add a weaker hash; fix the implementation or leave it absent |
| scorer throws "incomplete run" | fewer unique rows than the header total | the client crashed or the log was truncated |
| scorer throws "did not finish" | no `DONE` for the run id | same as above |
| scorer throws "SUM disagrees" | the reporter and the rows differ | treat the run as suspect; do not quote the score |

Records are ASCII. If the log shows garbled bytes in `EUNC|` lines, the log itself was written
with the wrong encoding; re-read it with `-Encoding utf8` before scoring.

## 11. Open items

1. Run the harness once and collect the `EUNC|CAP` lines. They settle `game.HttpGet`, the
   real `debug` surface, and `bit32` presence on the build.
2. If the CAP lines show the tier C libraries are one registration call away, add
   `RegisterEngineEnvironment` behind `engineenv.txt` and re-score. Expect up to 104
   reachable tests at name level, behavior being the second gate.
3. Re-check the manifest against upstream before pinning a new eUNC revision. The generator fails
   on a count change for exactly that reason.
4. Decide whether the 10-test Gay Environment Check is worth adding as a second opinion. It is
   small and self-contained; its output needs the same ASCII reporter.
