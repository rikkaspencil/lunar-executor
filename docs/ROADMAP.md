# Roadmap and progress trace

This file traces what was built, in order, with the measurement that justified each step.
Every claim below is backed by a run recorded in docs/unc/history.jsonl, docs/eunc/history.jsonl
or the evidence files in docs/evidence/.

## Baseline (session start)

- eUNC: 193/195 = 98.97% (stable)
- UNC: median 46-47 of 83 = 55-57%, with the environment committed at v0.13.11
- Myriad: blocked (no completed score, remote handshake never returns)
- sUNC: blocked (test place refuses joins)
- UI: Madium-style shell rendered live, screenshot assets published

## Milestones, in order

1. Drawing bridge unblock (v0.13.31): globals writable before bridge registration, bridge
   tables in a container because globals reject table values, MakeTable through
   luaL_register with serial-name cleanup, direct metatable attach. UNC 46-47 -> 50.
2. Identity and environment fixes (v0.13.32): V17 identity natives were defined but never
   registered; getgenv added, distinct getrenv view, Drawing.Fonts. UNC 50 -> 55.
3. LZ4 and drawing cache (v0.13.33): real LZ4 block codec, cleardrawcache via the internal
   clear entry. UNC 55 -> 56.
4. Hidden properties (v0.13.36): gethiddenproperty/sethiddenproperty/isscriptable/
   setscriptable through engine property aliases with per-instance scriptable state.
   UNC 56 -> 60.
5. Script APIs (v0.13.37): getscripts/getrunningscripts class filtering, getloadedmodules,
   SHA-256 source getscripthash. UNC 60 -> 62.
6. Deterministic crypt.generatekey (v0.13.39): 32 native random bytes instead of the
   intermittent engine key. UNC 62 -> 63.
7. setfpscap through the real TaskSchedulerTargetFps flag (v0.13.40). UNC 63 -> 64.
8. Debug reflection (v0.13.41): constant accessors preserve nil, real debug.getinfo table.
   UNC 64 -> 66 (79.5%).

## Current state

| Suite | Result | Evidence |
| --- | --- | --- |
| eUNC | 193/195 = 98.97% | docs/eunc/history.jsonl (latest fresh run) |
| UNC | median 66/83 = 79.5% | docs/evidence/debug-reflection-2026-11-28.txt |
| Myriad | blocked | docs/STATUS.md |
| sUNC | blocked | docs/evidence/sunc-attempts-2026-11-28.txt |

## Deferred with reasons

- debug.getproto: needs a real engine closure factory for a child Proto.
- cache.invalidate/iscached/replace: needs the engine instance reference cache invalidation.
- hookfunction/newcclosure/isexecutorclosure/loadstring bytecode/getscriptclosure: the bridge
  hook path stalls the suite and ProtectedCall has no isolated reproducer.
- getcallbackvalue/getnamecallmethod/getsenv: engine reflection internals.
- Image drawing objects: two attempts, three stalls, never a completed run.

## Next targets

1. Bind the engine closure factory and implement debug.getproto and getscriptclosure on top.
2. Locate the instance reference cache invalidation routine for cache.*.
3. Give ProtectedCall a standalone reproducer via an isolated bridge function, then revisit
   the closure family.

## Version trace

Every published version is tagged in both remotes (GitHub and GitLab): v0.13.11 through
v0.13.42 in this span, with the public repo regenerated and leak-scanned on each push.

## UI track (Madium shell)

- v0.14.0: Scripts tab lists and loads real workspace .lua files; Settings tab has
  persisted Confirm before Run (with preview modal), Auto-clear console and Show FPS
  toggles; Console tab shows filter count and no-match state. Verified live with
  screenshots published as release assets on GitHub and GitLab.
- Next: window geometry and active tab persistence, console history navigation,
  Scripts autoexec, console height and font-size sliders.
- v0.14.1: shell geometry and active tab persistence (clamped to the desktop), console history
  with Up/Down and draft restore, Scripts modification times and one-shot Autoexec, Console
  height and Font size sliders. Verified live by dragging the shell, restarting the client
  and capturing the restored position, then re-running UNC (66/67) and eUNC (98.97%).
