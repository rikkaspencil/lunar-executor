# CLI into the engine VM (2026-11-27)

## Working end to end

`executor-workbench exec <file>` -> TCP 1212 -> module request queue -> poller -> engine execution -> engine VM -> real game.

Proof from a live run (module build125, client log FLog::CreatorOutput):

```
script: print('CLI2', game.gameId or game.GameId, #game:GetChildren())
[TaskScheduler] minimal: exec request received (64 bytes): print('CLI2', ...)
[TaskScheduler] engine exec: 64 bytes
[TaskScheduler] engine exec: interpreter status=16
Info [FLog::CreatorOutput] CLI2 9271746647 103
```

Real GameId 9271746647 and real top-level instance count 103, through the engine's own globals, from a
CLI-injected script. The CLI path runs entirely on our own module, no external executor involved.

## Implementation

- `Shared::EngineVmMode` / `Shared::EngineVmThread` set in the minimal engine path
- `StartRequestPoller` thread drains `Shared::ExecutionRequests` and calls `ExecuteEngineScript`
- `ExecuteEngineScript`: compile via `Execution::CompileScript` (serialized opcodes), `LoadDirect`
  through the engine loader, `SetupFrame` with the engine CallInfo layout, `RunInterpCpp`
  (interpreter 0x259B710 under C++ catch)

## Capability wall found this round

Reading real game values works. Writing a property does not yet:

```
script: local p=workspace:FindFirstChild('Baseplate'); print('PART', p.Name, p.Transparency); p.Transparency=0.25
[TaskScheduler] engine exec: 201 bytes
[TaskScheduler] interpreter lua_exception: The current thread cannot access 'Part' (lacking capability Basic)
Info [FLog::CreatorOutput] PART Baseplate 0
```
The read succeeded, the write threw. Thread userdata fields were set per our headers
(identity 0x48 = 8, capabilities 0x80 = MaxCapabilities, ScriptContext 0x58), but the engine's property
guard does not read capability bits from there for this call path.

Reverse engineering of the guard:
- error formatter `sub_7FF659DB12C0` (RVA 0x1C312C0) takes a missing-capability bitmask
- capability checker `sub_7FF6588FC790` (RVA 0x77C790): object with caps at +0x28, lazy compute fn at
  +0x30, arg at +0x18; throws when `required & caps != required`
- callers pass a capability-set object (rcx) and a required mask (rdx); the object is not the thread
  userdata block we were writing

## Next

1. find how the capability-set object is resolved for a running closure (likely ScriptContext /
   script sandbox / Proto metadata) and set it for our loaded chunk
2. then LocalPlayer, character movement, remote events, and the Infinite Yield test
## Capability guard reverse engineering (round 5)

Guard chain confirmed from the dump:
- error formatter `sub_7FF659DB12C0` (RVA 0x1C312C0) takes the missing-capability bitmask and throws
- checker `sub_7FF6588FC790` (RVA 0x77C790):
  `caps = Obj[5]` (offset 0x28), optional lazy compute at `Obj[6]` (0x30) with arg `Obj[3]` (0x18);
  `if ((required & caps) != required) throw required & ~caps`
- 18 direct call sites; property access passes the capability-set object in rcx and the required mask in rdx

Global-hook experiment and result:
- inline patched 0x77C790 with a stub returning the required mask, with all other process threads
  suspended during the patch and instruction cache flushed
- hook installed and engine booted (MINI_BOOT_OK printed), but the engine crashed a few seconds later
  while running its own script sandbox work; a global capability bypass is not safe on this build
- hook has been disabled again; the CLI engine path is stable and verified after the revert

Next approach for round 6: find the capability-set object the property guard receives for a running
closure (likely ScriptContext / script instance / Proto sandbox metadata), set its caps to
MaxCapabilities once, or attach the closure to a real script instance so the engine computes full caps
itself. Also worth checking whether a thread-level identity/capability setter exists in the engine
(search for writes to userdata+0x48 / +0x80 patterns) instead of hand-writing the fields.

## Round 6 capability attempts and results

1. global inline hook of the checker (0x77C790) with all threads suspended: engine booted, then crashed;
   reverted. Shared sandbox code is not safe to stub globally.
2. heap scan for capability-set objects (filter: +0x30 pointer into image, +0x28 small mask, +0x18 arg)
   found ~115k candidates per pass; patching 64 of them crashed the client. Filter too loose, reverted.
3. engine TLS identity: `Offsets::RobloxThread::IdentityPtr` (0x835AD38) reads garbage on this build
   (looks like a string constant), so ForceIdentityTLS no-ops and engine identity stays default.
4. crafted userdata identity 8 + caps MaxCapabilities (+0x80) is structurally correct per our headers and
   is applied, but the property guard still answers 'lacking capability Basic'.
5. running on a freshly picked engine thread with no crafted userdata: same denial.

Conclusion: the guard resolves capabilities from a per-script capability-set object, not from the thread
userdata fields we control. The remaining work is to identify that object (allocation site seen at
sub_7FF659DBD1E0: new capability set allocated then checker called with required mask v4[7]) and attach
MaxCapabilities to the set for our closure, or to bind the closure to a real script instance so the
engine computes caps itself.

Stable state at end of round: CLI -> engine VM -> real game reads verified (CLI2 GameId/instance count),
property writes still denied, no crashes in the stable build.

## Round 7 capability work

- extra capability writes at userdata +0x50 in addition to +0x48 identity and +0x80 caps: guard still
  answers 'lacking capability Basic'. Confirmed the guard does not read the userdata fields we control.
- lab.ps1 now clears stale flag files (nouserdata, boot, mainonly, enginevm) so runs are reproducible.
- spawned an offline agent to trace the property-write guard to the capability-set source (Proto,
  Closure, script instance, ScriptContext) and return the exact patch recipe.

Stable: CLI reads still work, client survives, no crashes from this round's experiments.
