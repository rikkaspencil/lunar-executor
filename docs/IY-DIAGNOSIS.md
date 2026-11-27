# Infinite Yield silent startup: diagnosis and fix plan

Status: offline analysis, read only. No client was launched, nothing was executed or injected.
Target: out/IY.lua (504,844 bytes, 14,043 lines, Infinite Yield 6.4.2), the module in module/, and
the leaked executor trees under <archive>/games/roblox (read as text only).
Companion documents: docs/REAL-ENGINE-EXECUTION-PROOF.md, docs/CLI-ENGINE-PATH.md,
docs/LEAK-EXECUTOR-PATTERNS.md, docs/CAPABILITY-RESOLUTION.md.

All paths below are repo relative unless they start with <archive>.

--------------------------------------------------------------------------------
## 0. Answer first

Infinite Yield prints nothing on a successful start. It has four print() sites in 14,043 lines and
two of them are inside an error handler (out/IY.lua:6462-6463); the other two are a debug line in a
command body (out/IY.lua:12037) and a commented out line (out/IY.lua:4444). Its success signal is a
GUI it parents itself (out/IY.lua:342) plus the global it writes at line 6, not the console.

The engine-thread path we execute with (module/RBX/task_scheduler/task_scheduler.cpp:1225-1377)
cannot report a Lua error either. It calls the chunk with luaD_call and logs a value that is not a
status, and it never surfaces a message. In every preserved module log, including runs of a
218-byte print probe, that path shows exactly:

    [TaskScheduler] engine-thread: run status=-1 top=0x...
    [TaskScheduler] engine-thread: post-run top type=0

So "no console output and no error" is the expected appearance of BOTH a successful IY start and a
startup that died at line 101. The two are currently indistinguishable, which is the actual bug.

Ranked causes, detail in section 4:

1. C1: IY ran to completion and the menu exists under CoreGui or PlayerGui. Nothing is broken, the
   success signal was simply not read. This is the most likely outcome given the evidence.
2. C2: a rerun returned immediately at out/IY.lua:3 because IY_LOADED was already set in the same
   table that getgenv() hands out (out/iy-prelude.lua:1-3 plus out/IY.lua:6).
3. C3: a hard Lua error in the first 6,560 lines, most likely out/IY.lua:101 ("Invalid Service:
   CoreGui", raised from out/IY.lua:63) or out/IY.lua:100 (LocalPlayer nil), then out/IY.lua:342
   (parenting into CoreGui.RobloxGui). Fatal to the remaining 7,500 lines, and invisible.
4. C4: the one top-level yield, out/IY.lua:7, if the game was not flagged loaded yet. That raises
   "attempt to yield across metamethod/C-call boundary" (module/Dependencies/Luau2/VM/src/ldo.cpp:759)
   and is then swallowed by the same missing error path.

Everything that looks like the obvious culprit (getgenv, loadstring, script, HttpGet, readfile,
hookfunction, task.wait, "while true") is NOT a startup blocker. Section 5 has the line evidence.

--------------------------------------------------------------------------------
## 1. Evidence base, and what it does not prove

Read directly:

- out/IY.lua, full file, line numbered.
- out/iy-prelude.lua (2,116 bytes, 55 lines), the shim set written after the first IY attempt.
- module/RBX/task_scheduler/task_scheduler.cpp, the engine execution path.
- module/RBX/execution/execution.cpp, the other execution path (own VM).
- module/RBX/environment/env.cpp, hooks.cpp, yielding/yielding.cpp.
- module/Dependencies/Luau2/VM/src/ldo.cpp and lapi.cpp, for the yield rules the engine inherits.
- module/build125/Logs.log, the only surviving log of the engine-thread path.
- docs/REAL-ENGINE-EXECUTION-PROOF.md (the IY note is in the last section).
- <archive>/games/roblox/2955__Roblox Module 97_98 sunc (our own base tree), plus the
  executor comparison already compiled in docs/LEAK-EXECUTOR-PATTERNS.md.

Not available, and this limits the conclusion:

- The module log of the IY run itself was not preserved. Logs.log is opened per DLL directory and
  the runs around 21:00-21:20 UTC landed in module/build125, whose log contains only the boot and a
  218-byte HTTP probe, no "engine exec: 504844 bytes". No file anywhere in the workspace contains
  647764 or 504844 except the two copies of REAL-ENGINE-EXECUTION-PROOF.md.
- No live client was used, so the position of IY's execution could not be observed.

Two log lines that are easy to misread:

- "engine-thread: run status=%d" (task_scheduler.cpp:1357) prints the return value of
  reinterpret_cast<LuaDCallFn>(Base + 0x254D090)(L2, 0). luaD_call is void
  (module/Dependencies/Luau2/VM/src/ldo.cpp:364-366). The -1 in the log is the leftover register
  value, not a Lua status. "boot ok=0" (task_scheduler.cpp:3058) is derived from it and is
  therefore meaningless.
- "engine-thread: post-run top type=0" (task_scheduler.cpp:1360-1363) reads the slot below L->top
  after a call made with nresults=0, which has already been rewound (ldo.cpp:357-358). Type 0 there
  is expected whether the chunk succeeded or threw.

Conclusion: the current logging cannot distinguish success from failure on this path. Fixing that
is step F0 in section 7, and it must happen before any further IY attempt is worth running.

--------------------------------------------------------------------------------
## 2. IY top level: what actually runs, in order

IY is one flat chunk. There is no main(), no coroutine, no top-level pcall around the body, and no
os.exit style guard. Line 1 through line 14,042 are a single function body executed start to end.

| Lines | What runs |
| --- | --- |
| 1-4 | Idempotency guard: if IY_LOADED and not _G.IY_DEBUG then return end |
| 6 | pcall(function() getgenv().IY_LOADED = true end) |
| 7 | if not game:IsLoaded() then game.Loaded:Wait() end |
| 9-52 | Version string and the missing() shim layer for cloneref, gethui, syn, writefile, readfile, hookfunction, getgc, getconnections, checkcaller, newcclosure |
| 54-98 | Services metatable and 30 service globals; a failed GetService raises "Invalid Service: X" (line 63) |
| 100-102 | PlayerGui, COREGUI, IYMouse from Players.LocalPlayer |
| 104-112 | Mobile detection under xpcall; chat version |
| 115-159 | Asset table, getcustomasset, and the asset download block wrapped in one pcall |
| 161-294 | Instance.new for about 130 GUI objects |
| 304-330 | PARENT selection: gethui, else syn.protect_gui, else CoreGui.RobloxGui, else a new ScreenGui in COREGUI |
| 332-1400 | GUI construction, parents and properties |
| 2245-3237 | eventEditor, colors, settings, notification, tooltip plumbing |
| 3238 | function notify(text, text2, length) |
| 3414 | function updateColors |
| 4224 | cmds = {} (global) |
| 4474 | CMDs = {}, the help table |
| 5234 | function addcmd(name, alias, func, plgn) |
| 6553 | Players.LocalPlayer.OnTeleport:Connect(...) |
| 6560-13730 | 464 top-level addcmd(...) registrations |
| 13733-13758 | Mobile branch |
| 13760-13898 | Scale fix, updateColors passes, event registration, player hooks |
| 13918-13928 | IYMouse.Move, CaptureService connections |
| 13930-14024 | task.spawn(function() ... end) intro tween, contains task.wait(1) |
| 14026-14042 | task.spawn(function() task.wait() ... end) logo cleanup |

Two structural consequences:

2.1 One error ends everything. Nothing after the failing line runs: no command registrations, no
GUI parent assignment, no task.spawn blocks. A failure at line 101 leaves cmds empty and COREGUI
untouched, which is exactly the state a "nothing happened" report describes.

2.2 The only top-level yield in 14,043 lines is line 7. A full scan of column-zero statements finds
no other :Wait(, no task.wait(, no task.spawn before line 13930, and no while loop at
top level (the two "while true do" blocks are at 12170 and 12653 inside command bodies). So on a
loaded game the chunk is yield free until the task.spawn blocks at the very end, where yielding is
legal because task.spawn gives the body its own thread.

2.3 The only top-level pcall blocks are line 104 (mobile probe) and line 143 (asset download).
Line 143 is guarded by "if makefolder and isfolder and writefile and isfile then", so it does not
even enter when the filesystem globals are absent.

--------------------------------------------------------------------------------
## 3. The first three places it can block or fail, in execution order

P1. Line 7, yield with no resumable frame.

    7:  if not game:IsLoaded() then game.Loaded:Wait() end

This is the first statement that can suspend the chunk, and it is not inside any pcall. Our engine
path enters the chunk through luaD_call from a foreign C frame
(task_scheduler.cpp:1310-1345). Luau increments nCcalls and leaves baseCcalls alone on that path
(ldo.cpp:317-320), so the chunk is not yieldable, and lua_yield raises

    attempt to yield across metamethod/C-call boundary      (ldo.cpp:754-760)

There is no errorJmp frame at that point, so luaD_throw either longjmps to the engine's nearest
protected frame or, in the exception build, throws lua_exception (ldo.cpp:73-85, 86-100). Either
way our module only notices a return value it does not read. If the game is already loaded this
never fires, which is why it is P1 in execution order but only C4 in likelihood.

P2. Line 100-101, LocalPlayer and CoreGui.

    100: PlayerGui = cloneref(Players.LocalPlayer:FindFirstChildWhichIsA("PlayerGui"))
    101: COREGUI = Services.CoreGui or PlayerGui

Line 100 indexes LocalPlayer. Nil LocalPlayer (exec before the local player exists, or a thread
whose identity cannot see it) gives "attempt to index nil with FindFirstChildWhichIsA". Line 101
is worse: Services.__index does not return nil on failure, it raises

    63:  error("Invalid Service: " .. tostring(name))

so a CoreGui lookup that the current identity is not allowed to make aborts the chunk at line 101
with "Invalid Service: CoreGui". That single string, if it ever appears, is the whole diagnosis.
Line 321 then dereferences COREGUI unconditionally:

    321: elseif COREGUI:FindFirstChild("RobloxGui") then

P3. Line 342, parenting into a protected container.

    306-330: PARENT = gethui screen, else protected screen, else COREGUI.RobloxGui, else new ScreenGui in COREGUI
    342:     ScaledHolder.Parent = PARENT

The third branch parents the whole menu into CoreGui.RobloxGui, which is a RobloxSecurity container.
With our capability resolver override and identity stamping this normally works, but if the stamp
is not applied to the chunk the failure lands here, after about 180 lines of instance creation, as a
capability or lock error. The module's own log shows the provider field decoding to
0x7FFAD0B99590 while the expected mask is 0x803FFFFFFFFFFF00:

    engine-thread: provider field=0x1DEA7E2C7C8 stored=0x7E1C28D6CDC8 decoded=0x7FFAD0B99590 gmask=0x803FFFFFFFFFFF00

0x7FFAD0B99590 is outside this module's image (base 0x7FF7A7C30000, span 0x9368000), so the
provider stamp is either valid by accident or pointing at heap memory. Treat "capabilities are
definitely fine" as unproven until a probe prints the outcome of a write from the chunk itself.

Not in this list, deliberately: the task.wait calls inside the two task.spawn blocks at 13930 and
14026. task.spawn runs the body on a fresh resumable thread, so those waits are legal even from a
non yieldable caller. They only fail if task.spawn itself fails first.

--------------------------------------------------------------------------------
## 4. Likely causes, ranked, each with a falsification test

C1. IY completed and nothing was printed because nothing prints on success. (most likely)

Evidence: the four print sites (4444 commented, 6462-6463 inside a plugin error handler, 12037 in
a command body), the GUI parent write at 342, and the fact that a chunk that reaches line 14042 has
already created the menu. Also: the engine path logs no error ever, for any script (section 1).

Falsify in one exec:

    print('IYSTATE', type(cmds), cmds and #cmds, type(COREGUI), COREGUI and #COREGUI:GetChildren())

cmds is global (out/IY.lua:4224), addcmd runs 464 times, COREGUI is global (line 101). A loaded
IY answers roughly "IYSTATE table 464 userdata 3+". An IY that died before line 6560 answers
"IYSTATE nil nil userdata 1" or errors.

C2. The rerun guard returned at line 3. (likely if more than one run happened after the prelude)

IY reads the bare global IY_LOADED at line 1 and writes it through getgenv() at line 6. The shims
define getgenv as the calling function's environment:

    out/iy-prelude.lua:1  local genv = (getfenv and getfenv()) or _G
    out/iy-prelude.lua:3  getgenv=function() return genv end

Our engine path never calls luaL_sandboxthread (only module/RBX/execution/execution.cpp:63 does,
on the other path), so the chunk's environment is the shared global table, and getfenv() inside the
prelude returns that same table. IY_LOADED therefore lands exactly where line 1 looks, and every
later load returns at line 3 with zero output and zero error. Cost: nil. Test:

    print('GUARD', tostring(IY_LOADED), tostring(_G.IY_DEBUG), tostring(getgenv and getgenv().IY_LOADED))

C3. A hard error in the first 6,560 lines, swallowed by the missing error path. (possible)

Candidates in order: line 101 Invalid Service: CoreGui, line 100 LocalPlayer nil, line 321 COREGUI
nil, line 342 capability/lock, line 6553 LocalPlayer.OnTeleport nil. Any one of them produces the
observed silence because the chunk has no pcall and the module never prints the message.

C4. The line 7 yield, if the run happened before the DataModel was flagged loaded. (less likely)

5. What the prelude changes, for better and worse

The prelude is not neutral. With it installed:

- getgenv() becomes real, which arms the C2 guard.
- writefile/readfile/isfile/isfolder/makefolder become real functions
  (out/iy-prelude.lua:45-50), so out/IY.lua:143 now ENTERS its pcall and calls
  game:HttpGet(...) at line 153. game:HttpGet exists only when initialize_hooks has patched the
  DataModel metatable for an executor state (module/RBX/environment/hooks/hooks.cpp:155-161,
  gated by is_executor_state at hooks.cpp:87-108), and the engine path never calls
  initialize_hooks (only execution.cpp:61 and env.cpp:247 do). So line 153 raises, the pcall eats
  it, and the asset loop aborts on the first asset. Harmless, but it means the filesystem stubs buy
  nothing and cost one silent failure.
- getcustomasset becomes a function returning the string "rbxasset://" (out/iy-prelude.lua:53), so
  every Image property in the GUI is set to an asset that never loads. The menu appears with blank
  icons. That is cosmetic, but it makes "the GUI is broken" look like "the GUI is missing".
- hookfunction is "return f" (line 23). IY only uses it from the antikick/antiteleport commands
  (out/IY.lua:8110-8158), never at startup.
- loadstring is not defined at all, so the console, dex, remotespy, audio logger and animation
  logger commands will error when invoked (out/IY.lua:11026-11057).

Recommendation: if you keep a prelude, do not provide filesystem or getcustomasset stubs. Absent
globals are handled cleanly by IY's missing() layer; fake ones are not.

--------------------------------------------------------------------------------
## 5. What is NOT the cause (evidence, so it does not get chased again)

| Suspect | Verdict | Evidence |
| --- | --- | --- |
| getgenv missing (no prelude) | Not a blocker | Line 6 is the only writer, inside pcall. Line 1 stays false, IY runs with rbxassetid icons. |
| getgenv present | Guard risk only | See C2. Lines 1-3 are the only consumers. |
| script global | Not used at all | The only match in 14,043 lines is the word "script" inside a help string at out/IY.lua:4544 ("until the script is reloaded"). Nothing dereferences it. |
| loadstring | Lazy only | 10 call sites, all inside command bodies (6556, 9024, 9092, 11009-11057). Never at top level. |
| game:HttpGet | Not a blocker at startup | The only top-level use is line 153, inside the pcall at 144. The rest are inside commands (7082, 9024, 9092, 11006-11056). |
| readfile / writefile | Guarded | Lines 26-40 build wrappers only when the originals exist; line 143 checks all four before entering. |
| hookfunction / hookmetamethod | Command only | 8110-8158. Startup never calls them. |
| task.wait | Not at top level | First call is 3052, inside a function. The two top-level task.spawn bodies own their own threads. |
| while true loops | Command bodies only | 12170 (dncycle) and 12653. None at top level. |
| game:IsLoaded() itself | Safe | It does not yield; only the Wait at line 7 does. |
| HttpService:JSONEncode (2956), Enum.CoreGuiType (7889), GetEnumItems | Safe | Plain calls in this client version. |

The one real environment gap that matters for the commands (not startup) is that the engine path
installs none of our libraries. Environment::initalizeEnvironment (env.cpp:247) is only reached
from the own-VM fallback (task_scheduler.cpp:3238-3240). In engine mode there is no getgenv,
getrenv, loadstring, hookfunction, getconnections, writefile, getcustomasset or game:HttpGet unless
a prelude creates them, and Shared::ExploitThread is null, so even the existing getgenv
implementation (<archive> .../RBX/environment/libs/miscellaneous/miscellaneous.cpp:380-389,
which pushes Shared::ExploitThread's globals) could not be reused as is.

--------------------------------------------------------------------------------
## 6. How the leaked executors run IY (and why they never hit this)

The archive comparison in docs/LEAK-EXECUTOR-PATTERNS.md sections 1.2, 2.2, 3.2 and 4.2 is accurate
and readable directly in the trees. The pattern is identical across four generations:

| Executor | Thread | How the chunk runs | Environment | Yields |
| --- | --- | --- | --- | --- |
| Alpen (2659__RobloxExecutor-main) | lua_newthread, then lua_replace(Thread, LUA_GLOBALSINDEX) | luau_load, proto caps stamped, then task.defer + lua_pcall | fresh globals table per thread, caps by value on thread and on Proto | legal, inside the scheduler |
| YuB-X 1621 (1621__yubx update for latest) | lua_newthread on the engine state, caps by value | queue drained on RunService.Heartbeat, then lua_pcall | dedicated exec thread for getgenv | legal, Heartbeat context |
| Fluxus 5.2 (2549__Fluxus Windows Source) | NewThread + SandboxThread on a RenderStep hook | luaU_undump + Spawn | sandboxed thread | legal, RenderStep context |
| Our own base tree (2955__Roblox Module 97_98 sunc, same code as module/) | lua_newthread then luaL_sandboxthread (execution.cpp:55-63) | luau_load, SetProtoCapabilities, task.defer(closure) via lua_pcall (execution.cpp:66-99) | each script gets its own sandboxed env; getgenv returns the separate exploit thread globals | legal |
| Our module, engine path (task_scheduler.cpp:1225-1377) | factory thread 0x41D73E0, no sandbox | luau_load through the engine loader, then raw luaD_call | the game's shared global table | illegal, line 7 and any task.wait would raise |

Three transferable facts:

6.1 Nobody calls luaD_call on a user chunk from a bare C frame. They either defer to the scheduler
(task.defer) or execute inside a job step, which is why task.wait and :Wait() are routine for
those clients and fatal for us. Our own other path already does the right thing
(module/RBX/execution/execution.cpp:82-91); the engine path skipped it.

6.2 getgenv is a persistent table that is NOT the game's real globals. Alpen replaces the thread
globals; our base sandboxes the thread. That is what makes IY's line 6 safe and line 1 correct on
a second run: IY_LOADED persists, but it does not collide with the game's namespace, and a loader
that wants a clean run can clear that one key.

6.3 All of them create the thread and stamp caps BEFORE load, then set the proto mask after load.
We do the same, but on a factory thread whose identity path is unproven (section 3, P3).

There is no executor in the archive that ships an IY specific workaround, so there is nothing to
copy for IY itself. What they copy-protect is the execution frame.

--------------------------------------------------------------------------------
## 7. Fix plan, in order, smallest first

F0. Make the engine path observable. Do this before anything else; without it every IY result is
unfalsifiable.

F0a, source level, no rebuild of the execution internals. Send this instead of the bare source:

    task.defer(function()
      local ok, err = pcall(function()
        <IY source, unchanged>
      end)
      print('IY_EXEC', ok, tostring(err))
    end)

Why it is safe and why it works:

- IY's line 3 return is legal inside a function body.
- IY has no top-level varargs; the ... occurrences are all inside nested functions
  (out/IY.lua:16, 48, 2257-2258, 8103, 8159).
- Inside a deferred job the thread is yieldable, so line 7 and any task.wait in IY's own
  task.spawn bodies behave as they do in a real executor.
- The pcall captures the first error and the print runs from inside the job, where print reaches
  FLog::CreatorOutput (proven in docs/REAL-ENGINE-EXECUTION-PROOF.md).
- The chunk name stays "=engine" (task_scheduler.cpp:1269), so messages read "engine:101: ...".

F0b, module level. Replace the raw call in RunOnEngineThread with a call through the engine's own
pcall and read both results:

    // after LoadDirect/WrapperPOD succeeded, closure is at L->top - 1
    lua_getglobal(L2, "pcall");            // engine pcall, a C closure with continuation
    lua_pushvalue(L2, -2);                 // the chunk
    luaD_call(L2, L2->top - 2, 2);         // pcall(chunk) -> ok, err
    LOGF("TaskScheduler", "engine-thread: pcall ok=%d err=%s", ...);

and stop logging the void return as a status. Keep the source level wrapper from F0a as the
primary route; the C change only makes future failures legible. Verify with error('PROBE') first.

F1. Kill the guard ambiguity. Either clear the key before every run
(getgenv().IY_LOADED = nil in the prelude, or IY_LOADED = nil at the head of the wrapper), or
make the wrapper print it before running:

    print('IY_PRE', tostring(IY_LOADED), tostring(_G.IY_DEBUG))

A deliberate reload should be an explicit act, not an accident that looks like a hang.

F2. Give IY a real environment instead of the game's global table. In engine mode, create ONE table
per session, store it in the registry, set its metatable __index to the real globals, and load both
the prelude and IY with their closure env set to it:

    // engine mode, once per session
    lua_newtable(L);                       // GENV
    lua_newtable(L);                       // mt
    lua_pushvalue(L, LUA_GLOBALSINDEX);    // real globals
    lua_setfield(L, -2, "__index");
    lua_setmetatable(L, -2);
    GENVRef = lua_ref(L, -1);              // persist
    // per chunk, after load and before the call
    lua_pushvalue(L, -1);                  // closure
    lua_pushvalue(L, GENVRef);             // GENV
    lua_setfenv(L, -2);

Then register, in that table only: getgenv -> GENV, getrenv -> real globals, and the rest of the
shim set. This single change fixes C2 (IY_LOADED lives in GENV, visible to line 1, resettable),
stops IY's about 500 globals from polluting the game state, and makes getfenv(getgenv) answer with
the script env as sUNC expects (see the closures.hpp:1378-1400 comment in the base tree).

F3. Provide the globals IY actually uses, with correct semantics, in this order:

1. game:HttpGet / HttpPost: call initialize_hooks on the engine thread before the run
   (hooks.cpp:364), and make is_executor_state return true for it either by inserting the state
   into Shared::ExecutorThreads or by stamping caps == MaxCapabilities (hooks.cpp:87-108). This
   also enables the signal and namecall bookkeeping that getconnections and several commands need.
2. loadstring: a real compile-and-load into the caller's env. Needed by console, dex, moondex,
   remotespy, simplespy, audiologger, animationlogger.
3. hookfunction / hookmetamethod / newcclosure: only antikick and antiteleport, but cheap.
4. getconnections / getgc: several commands iterate them.
5. gethui: return a real container (a ScreenGui under CoreGui), or leave it nil so IY takes the
   CoreGui.RobloxGui branch. Never return a table: line 311 assigns Main.Parent = gethui(), and a
   table there raises "Unable to assign property Parent".
6. Filesystem and getcustomasset: leave them ABSENT until they are real. That makes line 143 skip
   entirely and lets getcustomasset fall back to rbxassetid (line 140), which is a working menu with
   real icons. Providing stubs is strictly worse than providing nothing.

F4. Only if F0-F3 still show an error at 100/101/321/342: treat it as a capability problem, not an
IY problem. The chunk needs identity 8 plus the CoreGui capability to select CoreGui and to parent
into it. Evidence to collect: the exact "engine:NNN:" message from F0, then a two line probe

    local ok, e = pcall(function() return game:GetService('CoreGui') end)
    print('CG', ok, tostring(e))

F5. Do not implement task.wait. The engine's task is correct and is what IY expects. The bug is
that our frame is not yieldable inside luaD_call. Route the run through task.defer (F0a) or through
the job step that already exists (GameStepHook, task_scheduler.cpp:2760-2786), and both
task.wait and :Wait() work with no shim at all. A hand written task.wait that busy-waits would
deadlock the client, because the waiting thread is the one the scheduler needs.

F6. Rebuild the IY expectation. Success is not console text. Success is:

    IYSTATE table 464 userdata N     -- cmds populated, COREGUI has children

plus a visible menu with icons (if F3.6 is followed) and a working command from the cmdbar
(for example ";ws 50", which needs no executor globals beyond the engine).

--------------------------------------------------------------------------------
## 8. Verification ladder (each rung falsifies one cause)

1. Wrapper only, no prelude, no IY:
   task.defer(function() local ok,e=pcall(function() error('PROBE') end) print('W', ok, tostring(e)) end)
   Expect "W false ...PROBE...". If not, F0 is not wired and nothing else is measurable.
2. Wrapper plus prelude plus print('IY_PRE', tostring(IY_LOADED)). Expect nil on a clean run.
3. Wrapper plus IY, no prelude. Expect either "IY_EXEC true nil" (C1, run completed) or
   "IY_EXEC false engine:NNN: ..." (C3/C4, with the line number).
4. If true, probe IYSTATE (section 4, C1). If nil/0, the chunk returned before 6560.
5. If false, read the message: "Invalid Service: CoreGui" points at 101, "yield across" points at 7,
   a capability string points at 342.
6. Only after a clean run: repeat with the prelude plus GENV env (F3), then run one command.

--------------------------------------------------------------------------------
## 9. Residual risks and open questions

- The capability provider stamp may be wrong on this build (section 3, P3). The decoded value in the
  log is outside the module image. If IY reaches line 342 and fails there, this is why.
- The engine's luaD_call error path is unproven in both directions: no log in the workspace has ever
  shown an "engine-thread: lua_exception" line, so we do not know whether a Lua error there arrives
  as a C++ exception (caught at task_scheduler.cpp:1347), as a longjmp to an engine frame, or as a
  panic. F0a avoids needing to know, because pcall catches it inside the VM.
- The factory thread's identity is not logged. Add identity and the capability mask to the
  engine-thread log line before drawing conclusions about 101 and 342.
- IY's own version drift: 6.4.2 is current, and its top level touches CoreGui, TextChatService,
  CaptureService and VoiceChatService, all of which are client version sensitive. If a future
  client removes one, the failure will again land in the first 6,560 lines and again look silent.
  The wrapper from F0a is the permanent answer to that class of failure, not a one time fix.

--------------------------------------------------------------------------------
## 10. Quick reference

Strings worth grepping in a future log:

- engine:101 or "Invalid Service: CoreGui": P2, identity cannot see CoreGui.
- engine:100: LocalPlayer nil.
- "attempt to yield across metamethod/C-call boundary": P1, line 7, non yieldable frame.
- engine:342 with a capability or "Parent property ... locked" text: P3.
- "engine-thread: pcall ok=" (after F0b): the new, trustworthy status line.
- IY_EXEC, IYSTATE, IY_PRE: the three probes this document adds.

Lines that matter in IY: 1-7, 63, 100-102, 143-159, 161, 306-342, 4224, 4474, 5234, 6553, 6560,
13733, 13918, 13930-14042.

Lines that matter in the module: task_scheduler.cpp:1225-1377 (engine-thread run), 1310-1345
(status write and raw call), 1347-1375 (catch and post-run read), 2089-2124 (CLI entry), 2760-2786
(job-step path), 2816-2827, 3238-3240 (the only env init call); execution.cpp:49-101 (the correct
shape); hooks.cpp:87-108, 155-161, 364; env.cpp:247; ldo.cpp:317-320, 357-366, 754-760; lapi.cpp:
1165-1190, 1241-1281.
