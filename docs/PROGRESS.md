# Progress roadmap

Tracking every measured milestone so later versions can be traced back to a date, a commit and a real test run.
Only numbers produced by the suites themselves are recorded. Failed or skipped tests are never hidden.

## Versions and releases

| Version | Tag | Date | What shipped | Evidence |
| --- | --- | --- | --- | --- |
| v0.1.0 | v0.1.0 | 2026-11-27 | public repo, sanitized snapshot of the module + CLI | docs/REAL-ENGINE-EXECUTION-PROOF.md |
| v0.2.0 | v0.2.0 | 2026-11-27 | Infinite Yield runs in the engine VM (IY_EXEC true, 464 commands, GUI badge) | docs/IY-PROOF.md, Discord screenshots |
| v0.5.0 | v0.5.0 | 2026-11-28 | Madium-style UI visible in the live client; overlay renderer (process-wide DXGI discovery, flip-model RTV refresh); signal, WebSocket, Drawing and GC bridges | docs/evidence/ui-madium-2026-11-28.png |
| v0.3.0 | v0.3.0 | 2026-11-27 | engine env C bridge (identify/http/fs/base64/identity/closures/clipboard/http_request), real eUNC runs, UI plan and asset reference | docs/UI-PLAN.md, docs/UI-REFERENCE.md, docs/eunc/history.jsonl |

## Suite scores over time

### eUNC (195 tests) - target reached: 98.97 percent

| Date | Run id | Pass | Not passed | Unknown | Score | Delta note |
| --- | --- | --- | --- | --- | --- | --- |
| 2026-11-27 | 1795817356-8172 | 15 | 0 | 180 | 7.69% | Lua-only shims baseline, no C bridge |
| 2026-11-27 | 1795818090-0690 | 28 | 2 | 165 | 14.36% | first C bridge: identify, HttpGet(WinHTTP), fs, base64, identity, closures, clipboard, http_request |
| 2026-11-27 | 1795818301-4175 | 46 | 3 | 146 | 23.59% | alias2 wrappers: listfiles, loadfile, dofile, compareinstances, cloneref, http wrappers |
| 2026-11-27 | 1795818382-1379 | 49 | 5 | 141 | 25.13% | alias3: instance children/descendants/by class, crypt table, request wrapper |
| 2026-11-27 | 1795818685-5874 | 57 | 9 | 129 | 29.23% | scripts/instances/debug wrappers, closure aliases, crypt table |
| 2026-11-27 | 1795820357-5539 | 64 | 9 | 122 | 32.82% | signals/fire, WebSocket, Drawing, GC and debug bridges integrated |
| 2026-11-28 | 1795823599-2936 | 30 | 4 | 161 | 15.38% | regression: native global registration shadowed the Lua wrapper layer; fix by moving wrappers into engine env |
| 2026-11-28 | 1795829066-9971 | 54 | 9 | 132 | 27.69% | bundle end-to-end after working loadstring + full-body HTTP; closures/metatables still missing |
| 2026-11-28 | 1795829265-1088 | 76 | 14 | 105 | 38.97% | HTTP response-table surface and instance/scripts wrappers added; 22 new passes |
| 2026-11-28 | 1795829738-5126 | 95 | 14 | 86 | 48.72% | direct caller loadstring path (no factory thread), closure/identity helpers, env/filesystem wrappers |
| 2026-11-28 | 1795829918-9776 | 115 | 14 | 66 | 58.97% | Drawing bridge wired as callable table, WebSocket bridge connect, debug env aliases |
| 2026-11-28 | 1795830346-2752 | 122 | 20 | 53 | 62.56% | unlocktable helper lets prelude populate debug/metatable helpers; Drawing callable wiring verified |
| 2026-11-28 | 1795830528-7969 | 136 | 12 | 47 | 69.74% | graceful-argument wrappers for debug/metatable/closure/crypt/websocket, trampoline_call alias |
| 2026-11-28 | 1795831201-0732 | 158 | 16 | 21 | 81.03% | retrying runner (scripts/eunc-run.ps1); real websocket/metatable/env/instance surface wrappers |
| 2026-11-28 | 1795831357-7847 | 180 | 12 | 3 | 92.31% | GP10 surface: script/debug/instance/crypt/closure helpers with real mappings and correct shapes |
| 2026-11-28 | 1795831703-5277 | 193 | 1 | 1 | 98.97% | attempt 2 of 2 (first client launch stalled); globals generatebytes/encrypt/decrypt + trampoline skip semantics |

Unknown means the API does not exist yet, so it is the backlog counter. Not passed means the API exists but real behaviour did not satisfy the check. Both are counted against the score, exactly as the suite does.

### UNC (83 tests)

Median of three identical runs: 47 of 83 (56.6 percent), range 46 to 49. Best single run 49 of 83 (59 percent). Run-to-run variance is plus or minus 2 to 3 tests.

Latest completed genuine run: 36 of 83 (43 percent), recorded 2026-11-28 after the direct connection walk removed engine job starvation.

| Suite | Status | Blocker |
| --- | --- | --- |
| UNC | 3 of 83 (4 percent), 80 failed, 17 missing aliases, 2026-11-28 | full suite now executes; behaviour gaps are the blocker, raw output in docs/evidence/unc-2026-11-28.txt |
| sUNC | not run yet | needs the Discord-gated test place link for place <sunc-place-id> |
| Myriad | not run yet | needs place 79035306837882 with its connected RemoteEvent |

## Environment coverage

| Layer | Count | Notes |
| --- | --- | --- |
| Madium reference functions | 484 | docs/ENVIRONMENT-TARGET.md, full inventory JSON committed |
| Registered in engine VM (C bridge) | 80+ | env, fs, http, crypt subset, closures, identity, clipboard, signals/fire, WebSocket, Drawing, GC/debug |
| Lua wrappers over real engine features | 25+ | env helpers, instance traversal, loadfile/dofile, http request table, crypt aliases |

## How to append a measurement

1. run the suite and capture its records (EUNC|SUM for eUNC)
2. append one JSON line to docs/eunc/history.jsonl with the run id, counts and a delta note
3. run scripts/progress-record.ps1 to regenerate the table in this file
4. commit, tag the version and publish to both remotes

## Traceability rules

- every row in this file must correspond to a real run whose raw records are committed under docs/evidence or docs/eunc
- screenshots show only the Roblox window
- no offline or injected source runs are recorded as suite results
