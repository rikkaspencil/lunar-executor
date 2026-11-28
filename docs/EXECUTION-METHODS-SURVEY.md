# Execution methods survey (archive, read-only)

Source: <home>\Documents\<harness>\<workspace>\<archive>\games\roblox
Rules followed: nothing executed; every claim below comes from reading source/config files.

## 1. How other projects execute

### A. Hyperion patch bypass + section remap + thread hijack
Project: `1633__roblox intergrity inj\Integrity`
Read: `Integrity\Integrity.cpp`, `Patches.h`, `Memory\Memory.cpp`, `Thread\Thread.cpp`, `ExternalChecks\External.cpp`

Flow (from main):
1. Open RobloxPlayerBeta with PROCESS_ALL_ACCESS.
2. `ExternalChecks::InstallHook()` installs an `NtOpenProcess` syscall hook in a helper process that denies `MAXIMUM_ALLOWED` opens, so the anti-cheat cannot open/inspect the injector.
3. Suspend the whole process.
4. `Memory::RemapMemory(hyperionBase, ".byfron")`: read the .byfron section, `NtUnmapViewOfSection` it, `VirtualAllocEx` the same range RWX, write the bytes back, then make it RX. This makes Hyperion's own code patchable (the mapped image is no longer backed by the signed file).
5. Apply a version-specific patch table (`Patches.h`):
   - integrity checks: general integrity NOP x6, 14 sub-integrity JNZs NOP x6, 21 static-integrity CMPs JMP, `remapCheck` NOP, `processScan` NOP (CE/x64dbg/Scylla), `dllMainInitCallIntercept` RET (instant loaded-module detection), `loadLock` JMP (blocks NtCreateSection SEC_IMAGE), `consoleCheck`, `certificateCheck` (force "valid"), `yaraCaller` NOP, `whitelist` (RWX->RW) JMP, `controlFlowGuard`, `blockPageEncryption`, `trampolineIntegrity`.
6. Resume.
7. Inject the module with shellcode that calls `LoadLibraryA`, executed through a **completion-port thread hijack**: enumerate process handles, find the `IoCompletion` handle, find a zeroed RW cave, build `TP_DIRECT` + shellcode, and queue it with `ZwSetIoCompletion` so a worker thread runs it. No CreateRemoteThread.

Rating: works on stock Hyperion because Hyperion itself is neutralised. Maintenance: brutal, every client update changes dozens of RVAs. Detection: high, the patch table is signature-visible and the .byfron remap is an integrity anomaly; process suspend + RWX allocation are also visible to behavioural checks. This is what "bypasses / disables Hyperion" actually looks like in source.

### B. Image section mapping + thread hijack (no Hyperion patch list)
Projects:
- `1726__roblox injector\Injector.cpp` (NtCreateSection/NtMapViewOfSection + ZwSetIoCompletion + SuspendThread context hijack)
- `1670__thread hijacking with iocomp inj\injector.cpp` (manual map into reserved sections of a cover DLL + iocomp hijack)
- `2548__executor injector\Injector\Injector.cpp` (same family)
- `2602__Mist Executor Leak\injector.cpp` (section mapping loader)

These avoid LoadLibrary/CreateRemoteThread: the DLL is mapped as an image section and executed via a hijacked thread or a queued completion. Cleaner than A on paper, but on current Hyperion the `loadLock` patch in A exists precisely because Hyperion blocks `NtCreateSection` with SEC_IMAGE; a loader in this family therefore either needs its own Hyperion patch step or only works on builds/loaders where that lock is absent.

Rating: cleaner and less invasive than A, but not sufficient alone against a stock, current Hyperion.

### C. Kernel driver + module stomping
Project: `974__rbx offsetless inj\Roblox-Injector-main\opensrcinj`
Read: `driver\main.c`, `injector\source\injector.cpp`, `injector\source\helper\*`
The injector loads a driver and maps a module into Roblox; the user-mode side loads `d3d10warp.dll` into the target and stomps/uses its section for the payload (offsetless, no RVAs for injection).

Rating: most powerful (nothing in user mode can block it), also the highest risk: kernel driver, signing/vulnerable-driver dependency, machine-wide visibility, worst portability and ban profile. Not suitable for a product branch.

### D. Executor frontends and their execution architecture
- Madium: WinForms/WebView2 + SvelteKit frontend (docs/UI-REFERENCE.md); execution goes through its own loader (the 9 MB `RobloxPlayerBeta.dll` replacement plus `Madium.dll`). That loader *emulates* the loader chain, which is why it accepts an unsigned module; it also broke join resolution in this environment when Madium.dll was present.
- Luna (`2592__Luna executor src`): Wails v2 (Go) + SvelteKit + Monaco. `nxinj.go` and `packages\Memory\memory\memory.go` show the module side: OpenProcess/VirtualAllocEx/WriteProcessMemory, ScriptContext capacity application, CoreGui `Bridge`. The actual injecting loader ("NX") is **not** in the archive.
- bunni-ui / Potassium: Tauri apps, no loader source included.

## 2. Our current path, honestly rated

| method | stock Hyperion | cleanliness | detection | maintenance | verdict |
| --- | --- | --- | --- | --- | --- |
| ours: CreateRemoteThread + LoadLibrary | fails silently (verified today) | poor, classic | high | low | unusable on stock |
| early injection (CREATE_SUSPENDED) | unverified; Hyperion initialises early and scans | medium | medium-high | medium | worth one test, not a product path |
| A: Hyperion patch + remap + iocomp | works (source-proven) | medium | high | very high | only real stock path here |
| B: section map + hijack | needs Hyperion patched first | best | medium | high | use as the injection *executor* behind A |
| C: driver | works | worst | highest | high | no |
| Madium loader | works for loading, breaks joins in our env | n/a | high | n/a | not ours, not product |

## 3. Recommendation for 0.1.0alpha

Port family A for this client build, with family B as the injection executor:
1. Remap `.byfron` exactly as `Memory::RemapMemory` does.
2. Replace the hardcoded patch table with a signature-scanned table (patterns for the integrity checks) so client updates need pattern updates, not 40 RVAs.
3. Inject with the completion-port hijack from `Thread.cpp` instead of CreateRemoteThread.
4. Gate everything behind a flag on alpha; verify with a joined baseplate (95206881) and the module's `MINI_BOOT_OK` marker before anything reaches beta/stable.

## 4. Why not just copy the archives

- The patch RVAs in `Patches.h` are for an older Roblox build; they will crash or do nothing on 0.748.
- No archive project ships a current-build Hyperion patch table for this client.
- Luna's loader is missing; driver injection is out of scope for a product.
So the technique is reusable, the numbers are not.
