# Real engine execution proof (2026-11-27)

Our module now executes Luau source inside the game's own Lua VM, not the isolated IsoVM compatibility layer.

## Mechanism

1. Execution::CompileScript compiles source with the ported Luau compiler and rewrites opcodes to the
   SERIALIZED form (opcode * 227) & 0xFF. The engine deserializer then applies its remap table
   A[(word & 0xFF)] at RVA 0x72C97B0, producing the exact runtime bytes the interpreter dispatches.

2. The engine loader (RVA 0x4123AB0) builds a real Proto and closure, sets code at p+0x78, codeentry at
   p+0x20, sizecode at p+0xAC.

3. The module builds a CallInfo in the engine layout (p@0, func@8, base@0x10, top@0x18,
   savedpc@0x20=code value, nresults@0x28=-1, flags@0x2C=1), sets L->ci, L->base (L+0x78) and
   L->top (L+0x80), then calls the interpreter entry RVA 0x259B710 under a C++ try/catch so Lua
   errors come back as lua_exception messages instead of taking the process down.

## Live evidence (client log, engine FLog::CreatorOutput, module build125)

```
[TaskScheduler] minimal: engine frame codeentry=0x1A5083AAF80 maxstack=7
[TaskScheduler] minimal: interpreter direct status=16
Info [FLog::CreatorOutput] RT <place-id> Workspace 16
Info [FLog::CreatorOutput] GAMEID 9271746647
```

Script executed in the engine VM:
```lua
print('RT', game.PlaceId, workspace.Name, #workspace:GetChildren())
print('GAMEID', game.GameId)
```

That is the real place id (<place-id>), the real workspace instance name, the real child count,
and the real GameId, read through the engine's own globals inside the game process. Not a fake table.

## Earlier evidence in the same pipeline

- live engine tree probe read real Workspace children (Camera, spawn, Baseplate, Terrain, player models)
  and real services through raw engine memory (build113)
- engine loader accepted our blobs and returned closures (status 0, type 7)
- interpreter errors surface as lua_exception with real messages, e.g. the earlier
  'minimal:1: attempt to perform arithmetic (div) on string' caused by the old double-scrambled opcodes

## Still missing for full goal completion

- CLI request path into the engine VM (currently boot.txt drives the chunk; the TCP 1212 CLI still
  targets IsoVM)
- player/character property work (a LocalPlayer probe raised 'error in error handling', needs a proper
  error handler frame or pcall wrapper)
- Infinite Yield startup test
- GUI/UI layer

## Repro

```
Set-Content module\build125\boot.txt "print('RT', game.PlaceId, workspace.Name, #workspace:GetChildren())"
powershell scripts\lab.ps1 -Action probe -Build module\build125 -Flags minimode,mainonly
```
## Real game mutation through the engine VM (2026-11-27, round 8 verification)

Capability wall resolved. The Instance __newindex guard (RVA 0x410F5E0) resolves capabilities as:
  caps = [[L+0x48]+0x48] & provider(Proto+0x28)
where Proto+0x28 is p-f encoded (field + stored) and the loader leaves it null, and the fallback
provider global (RVA 0x8CDD0E8) is zero. So loader-built closures got caps 0 and Basic (0x100000) was
missing.

Patch now applied after load, before frame setup:
- root Proto and children (Proto+0x50 f+p encoded) get +0x28 = &g_proto_caps - (proto+0x28)
  with g_proto_caps = 0x803FFFFFFFFFFF00 (engine CapabilitySet mask)
- base mask [[L+0x48]+0x48] gets Basic | Players ORed in when missing

Proof, engine console log, CLI driven (executor-workbench exec out/cli-proof.lua):
```lua
local p=workspace:FindFirstChild('Baseplate')
p.Transparency=0.25 print('POST', p.Transparency)
local pl=game.Players.LocalPlayer print('PLAYER', pl and pl.Name)
local hrp=pl.Character:FindFirstChild('HumanoidRootPart')
if hrp then hrp.CFrame = hrp.CFrame + Vector3.new(0,10,0) print('MOVED', hrp.Position.Y) end
```
```
Info [FLog::CreatorOutput] POST 0.25
Info [FLog::CreatorOutput] PLAYER <player>
Info [FLog::CreatorOutput] MOVED 13.096319198608398
```

That is a real property write on a real Baseplate, the real LocalPlayer instance, and a real character
CFrame move, all through our CLI and our module in the game VM.

## Known regression

After this change the client can crash a few seconds after boot. Ruling out variables so far: even with
capability stamping and userdata patching disabled (nostamp + nouserdata flags), the boot execution on
the main engine thread still leaves state that the game later trips over. Next fix: run the chunk on a
fresh lua_newthread with crafted userdata instead of the main thread, and restore ci/top/base precisely.


## Round 8 stability investigation

After the capability fix, mutation worked (POST 0.25, PLAYER, MOVED) but the client can crash seconds
after boot. Tried and ruled out:
- capability stamping off (nostamp) and userdata patching off (nouserdata): still crashes
- restoring L->ci/top/base after interpreter returns: still crashes
- TaskDefer-based run: worse, instant death (helper signature/usage wrong for this build)
- executing on PickEngineThread's candidate: candidate filter accept returned garbage threads
  (stack=0, global=0), boot never ran
- engine luaD_call with capability stamp: prints no output, dies

Working hypothesis: our hand-built CallInfo is written at L->ci + 0x30, but on the main thread the ci
array may have exactly one slot (ci == end_ci), so we write past the allocation and corrupt the heap;
the crash then shows up seconds later during normal game work. Next: grow/push the ci properly with the
engine's own precall/grow routine, or run on a real engine-created Lua thread (lua_newthread RVA needs
to be identified), instead of writing a CallInfo by hand on the main thread.

Proven state remains: capability resolution solved, real mutation achievable (evidence in this doc),
CLI engine execution path works while the client lives.

## Round 9 thread/frame work

- tightened PickEngineThread filter (status==0, sane stack/top/global): real script threads are status!=0
  (suspended/running) so they are skipped, garbage nodes rejected; result is often 'no engine thread',
  which currently leaves init incomplete (queue not drained).
- lab.ps1 now also clears defer/nostamp stale flags.
- TaskDefer path with the closure passed as argument: still dies inside TaskDefer, the helper at
  0x4305390 does not accept our hand-made call frame.
- offline agent now designing the proper engine-thread approach: luaE_newthread RVA, RobloxExtraSpace
  creation, precall/ci growth rules, and a minimal safe per-script sequence (create thread, craft caps,
  load closure, run, cleanup) so the main thread is never touched.

State: mutation proof (POST/PLAYER/MOVED) still stands from the manual-frame path; stability remains the
open blocker; no regression in the CLI/loader/encoder/capability chain itself.

## REAL WRITES WORKING - capability resolver override + deferred job (2026-11-27, round 26)

Root cause of the write wall: the capability resolver at RVA 0x4120150 computes caps for threads the
engine creates for scheduled jobs, and those threads were not reachable through the thread-security
hook. Overriding the resolver to return ~0 (stub: mov rax,-1; ret) grants capabilities process-wide to
the executor's own chunks and is stable in testing.

Path that works:
- engine-created thread (factory 0x41D73E0) with own security ctx (mask widened), Proto+0x28 provider stamp
- chunk executes; property writes are issued inside task.defer so they run in the engine scheduler job
- capability resolver override 0x4120150 -> ~0
- parallel write raiser 0x4109BE0 patched to ret and phase byte G+0x55D zeroed

Live proof, engine console (screenshot out/f9-console-20261127-220434.png):
```
22:02:03 -- MINI_BOOT_OK
22:02:15 -- DWRITE true nil 0.25
22:02:15 -- DPLAYER <player>
22:02:32 -- POST 0.25
22:02:32 -- PLAYER <player>
22:02:32 -- MOVED 13.160526275634766
```
The script was delivered by executor-workbench exec over TCP 1212, compiled by our module (647 KB
Infinite Yield compiled in 24 ms as a side measurement), loaded by the engine loader, and executed in
the game's Lua VM on a scheduled job. The client survived the whole run (verified after 25s and again
later, process still alive).

Property write: workspace.Baseplate.Transparency = 0.25 and read back 0.25.
Player: game.Players.LocalPlayer.Name = <player>.
Movement: HumanoidRootPart.CFrame += Vector3.new(0,10,0), Position.Y = 13.16.

## Infinite Yield status

IY 504,844 bytes is accepted by the CLI, compiled to 647,764 bytes in 24 ms, loaded as a closure in
the engine VM. No startup output appears yet and no error is logged, so it is either still executing or
blocked in its own initialization; the client stays alive. Next: add executor-global shims (getgenv,
loadstring, hookfunction, etc.) to the engine environment before running IY, and capture its banner or
first error.
