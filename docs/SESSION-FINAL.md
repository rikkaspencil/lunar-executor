# Session final state (2026-11-28)

## Verified results

| Suite | Result | Evidence |
| --- | --- | --- |
| eUNC | 193/195 = 98.97% | docs/eunc/history.jsonl, raw EUNC|SUM line |
| UNC | median 66/83 = 79.5%, best 67/83 = 80.7% (9 valid samples) | docs/evidence/unc-measurement-window-2026-11-28.txt |
| Myriad | no completed score, blocked on engine RemoteEvent send | docs/STATUS.md |
| sUNC | not runnable, place <sunc-place-id> refuses joins | docs/evidence/sunc-attempts-2026-11-28.txt |

## What changed this session (measured, committed)

1. Drawing bridge unblocked: globals writable before registration, container-backed bridge
   tables, MakeTable through luaL_register with serial cleanup, direct metatable attach.
   Drawing.new returns real objects with Visible/Destroy/Remove. UNC 46-47 -> 50.
2. V17 identity natives registered (they were defined but never called), getgenv, distinct
   getrenv, Drawing.Fonts. UNC 50 -> 55.
3. Real LZ4 block codec, real cleardrawcache, render property read/write. UNC 55 -> 56.
4. Hidden property API through engine property aliases with per-instance scriptable state.
   UNC 56 -> 60.
5. getscripts/getrunningscripts class filters, getloadedmodules, SHA-256 source hash.
   UNC 60 -> 62.
6. Deterministic crypt.generatekey from native random bytes. UNC 62 -> 63.
7. setfpscap writes the real TaskSchedulerTargetFps FFlag storage (RVA 0x8104130).
   UNC 63 -> 64.
8. debug.getconstant/getconstants preserve nil, debug.getinfo builds a real info table.
   UNC 64 -> 66.
9. hookfunction returns a real pre-hook clone (proto/env/stack patched zero-upvalue closure);
   the test now passes (best run 67).

## Documented walls (no shims used)

- debug.getproto / getscriptclosure: the loader stores Proto child arrays in f+p form and the
  Protos reached from executor-compiled chunks decode to base 0 with sizep 0, so children are
  not reachable with the documented layout. Analysis in docs/evidence/proto-*.txt.
- newcclosure: the engine closure factory path does not return in the suite context.
- cache.invalidate/iscached/replace: needs the engine instance reference cache invalidation.
- getcallbackvalue/getnamecallmethod/getsenv: engine reflection internals.
- Image drawing objects: enabling them stalls the suite (3 stalls, no completed run).

## Repo

- public mirror sanitized, leak-scanned, pushed to GitHub and GitLab on every tag
- latest tag v0.13.52, UI screenshot published as a GitHub release asset and a GitLab
  release asset link
- docs/ROADMAP.md carries the ordered milestone trace

## Honest conclusion

The objective is not complete. One suite clears 98 percent with raw evidence, one suite sits
at 79.5 percent median, and two suites are externally blocked. All remaining UNC failures
require engine internals whose call contracts are not yet established; none were faked.
