# Project status (2026-11-28)

Single source of truth for what is verified, what is not, and what blocks the goal.

## Suites (real runs only)

| Suite | Result | Method | Evidence |
| --- | --- | --- | --- |
| eUNC | 193/195 = 98.97% | scripts/eunc-run.ps1, retries on launch stalls | docs/evidence/eunc-2026-11-28-run17.txt, docs/eunc/history.jsonl |
| UNC | median 46-47 of 83 (~56%) | scripts/unc-run.ps1 (median of N) | docs/evidence/unc-*.txt, docs/unc/history.jsonl |
| Myriad | no completed score | suite loads and spawns tests in place 79035306837882, but the place handshake never returns | docs/evidence/unc-*.txt notes |
| sUNC | not run | test place <sunc-place-id> does not accept the join (client falls back to the default place); the self-contained mirror suite loads but printed no verified result | docs/evidence/sunc-attempts-2026-11-28.txt |

Rules in use:

- a number is only quoted if the suite printed its own summary in a real client session
- UNC is quoted as a median because identical runs vary by 2-3 tests
- every measurement and revert is recorded in the history JSONL files

## Verified environment capabilities

Working, with real behaviour: loadstring (own compiler + engine loader), HttpGet/HttpGetAsync/request (chunked bodies, real network), filesystem, base64, AES-CBC crypt with IV and roundtrip, getgc/filtergc/getreg, getupvalues/setupvalue/getconstants, getconnections/firesignal/fireclickdetector/fireproximityprompt (via real connection walk), getrawmetatable/setrawmetatable/hookmetamethod for tables, setreadonly/isreadonly, identity, thread identity natives, getinstances/scripts filters, Drawing table exposure (objects blocked, see below).

## Known blockers (all VM-level)

1. Bridge global lookup and write: both bridge::GetGlobal and bridge::SetGlobal fail in this environment. Verified by capturing the drawing API table directly from the Lua stack after luaL_register (bypassing GetGlobal) and observing that the registry still never appears, which means the SetGlobal step fails too. Drawing/WebSocket/closure-table registration therefore cannot complete. Direct node-scan attempts crashed startup or regressed UNC to 43/83.
2. RemoteEvent outbound send: FireServer from injected threads returns success and never reaches the server, which blocks Myriad's test categories.
3. Frame reflection (debug.getstack/setstack/getlocal/proto): CallInfo walk exposes base=0 C frames; not resolved.

## Repo state

- main repo: <home>\Documents\<harness>\<workspace>\executor-rebuild
- public mirror: ...\lunar-executor-public (sanitized, pushed to GitHub and GitLab on every tag)
- latest tag: v0.13.19
- UI: Madium-style shell rendered in the real client, screenshot assets on both release pages

## Next engineering steps

1. Isolated read path for the drawing registry only (do not touch bridge::GetGlobal).
2. Outbound RemoteEvent send through the engine's own send routine from the main thread.
3. CallInfo frame filtering for the debug stack family.

Each step is gated on a median UNC measurement or a direct probe, and any regression is reverted in the same round.
