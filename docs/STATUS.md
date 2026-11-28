# Project status (2026-11-28)

Single source of truth for what is verified, what is not, and what blocks the goal.

## Suites (real runs only)

| Suite | Result | Method | Evidence |
| --- | --- | --- | --- |
| eUNC | 193 of 195 = 98.97% (latest fresh run) | scripts/eunc-run.ps1, retries on launch stalls | docs/eunc/history.jsonl |
| UNC | median 66 of 83 (79.5%), best 67 (80.7%); 9 valid samples | scripts/unc-run.ps1 (median of N) | docs/evidence/unc-measurement-window-2026-11-28.txt, docs/unc/history.jsonl |
| deferred item | debug.getproto | deferred | needs a closure-from-proto factory (engine closure creation from a child Proto); current attempts would have to fabricate the function, which the project rules forbid | docs/PROTO-LAYOUT.md |
| Myriad | no completed score | suite loads and spawns tests in place 79035306837882, but the place handshake never returns | docs/evidence/unc-*.txt notes |
| sUNC | not run | test place <sunc-place-id> does not accept the join (client falls back to the default place); the self-contained mirror suite loads but printed no verified result | docs/evidence/sunc-attempts-2026-11-28.txt |

Rules in use:

- a number is only quoted if the suite printed its own summary in a real client session
- UNC is quoted as a median because identical runs vary by 2-3 tests
- every measurement and revert is recorded in the history JSONL files

## Verified environment capabilities

Working, with real behaviour: loadstring (own compiler + engine loader), HttpGet/HttpGetAsync/request (chunked bodies, real network), filesystem, base64, AES-CBC crypt with IV and roundtrip, getgc/filtergc/getreg, getupvalues/setupvalue/getconstants, getconnections/firesignal/fireclickdetector/fireproximityprompt (via real connection walk), getrawmetatable/setrawmetatable/hookmetamethod for tables, setreadonly/isreadonly, identity, thread identity natives, getinstances/scripts filters, Drawing.new with real object tables (Visible/Destroy/Remove) and Remove support.

## Known blockers (all VM-level)

1. Bridge global storage: two confirmed causes. (a) The engineenv bridge registrations run before the globals table is made writable, so their writes fail. (b) Even when writable, the globals table rejects table-valued writes while accepting function values, so tables must be stored in a container table instead. See docs/evidence/bridge-storage-findings-2026-11-28.txt. Container storage gets the registry and metatable created (probe D4A/D4B); DrawNew then returns a string instead of an object table, so the next debug target is its return path (PushValueCopy of the constructed table). This blocks full Drawing, WebSocket and closure-table exposure.
2. RemoteEvent outbound send: FireServer from injected threads returns success and never reaches the server, which blocks Myriad's test categories.
3. Frame reflection (debug.getstack/setstack/getlocal/proto): CallInfo walk exposes base=0 C frames; not resolved.

## Repo state

- public tree audited: no absolute user paths, no username, no private IPs in tracked files; the build directories that had leaked them into the working tree are now excluded by the generator (module/build* pattern widened). tracked HEAD grep for the username returns 0, history has no build_agentA commits.

- main repo: <home>\Documents\<harness>\<workspace>\executor-rebuild
- public mirror: ...\lunar-executor-public (sanitized, pushed to GitHub and GitLab on every tag)
- latest tag: v0.13.19
- UI: Madium-style shell rendered in the real client, screenshot assets on both release pages

## Next engineering steps

1. Isolated read path for the drawing registry only (do not touch bridge::GetGlobal).
2. Outbound RemoteEvent send through the engine's own send routine from the main thread.
3. CallInfo frame filtering for the debug stack family.

Each step is gated on a median UNC measurement or a direct probe, and any regression is reverted in the same round.

## Update 2026-11-28 late: stock client wall and UI state

- Stock client is back on the genuine signed loader (17,910,768 bytes) and joins place 95206881.
- Stock injection is blocked by image-write denial: the game image decrypts at ~1531 ms but
  VirtualProtect PAGE_READWRITE on the block-branch page fails err=5 and NtProtectVirtualMemory
  returns 0xC0000022, before the ~3.9 s ClientBlockedImage check. Hardware breakpoint arming is
  detected and stalls the client. Direct CreateProcess children always die; only launches through
  the roblox:// protocol handler are valid test subjects.
- Loader replacement (tools/proxyloader) gets the game running and provides pre-init code
  execution; the blocked-image check still kills it. Current attempts: mitigation-policy hook and
  loader file swap (see docs/ATTEMPTS-LOG.md; do not repeat documented failures).
- External product UI: webui/ Vue 3 + Monaco, browse-hosted through server.js on 127.0.0.1:7878,
  live console from module Logs.log, settings, save-as, attach flow, sanitized status bar.
  Screenshot: docs/evidence/webui-beta2-2026-11-28.png. Tauri 2 build exists but WebView2 cannot
  start on this machine; Electron crashes at startup.
- Branches 0.1.0alpha / 0.1.0beta / 0.1.0stable are synced to GitHub and GitLab; a historical
  v0.1.0 tag exists on the remotes and is not on the current stable head. No release tags made.
- Suites have not been re-run since the environment changes; no scores are claimed from stale runs.
