# ACG and Hyperion module blocking: what the archive shows

Read-only research on <home>\Documents\<harness>\<workspace>\<archive>\games\roblox,
written for executor-rebuild on branch 0.1.0beta. Nothing in the archive was
executed, loaded, registered or debugged. Every claim below is either a source
quote with a path, a measurement already recorded in this repo, or explicitly
marked as inference.

## 0. Scope, corpus and method

Corpus measured for this survey: 76,252 files, 10,948,128,896 bytes, 1,077
project folders under the archive root (the archive's own AGENTS.md quotes
1,077 folders and 76,143 files, so the tree has grown slightly since that
count).

Searches run with ripgrep over text sources in the archive (code, docs,
project notes):

| pattern | hits | conclusion |
| --- | --- | --- |
| ProhibitDynamicCode, AllowThreadOptOut, AllowRemoteDowngrade, ArbitraryCodeGuard, ProcessDynamicCodePolicy | 0 | no ACG-era source in the archive |
| SetProcessMitigationPolicy | 13 (4 projects) | only self-hardening, never dynamic code policy |
| LdrRegisterDllNotification | 10 (2 loaders) | loader-notification tampering is present |
| SetProcessValidCallTargets | several Charm externals | CFG call-target marking, not ACG |
| Hyperion / Byfron in markdown | 55 | mostly notes, one full emulator write-up |
| NtCreateSection / NtMapViewOfSection / SEC_IMAGE | 123+ | section mapping is the common loader route |
| MmCopyVirtualMemory / kernel driver | 10 (2 copies of one project) | one kernel read/write driver |

The archive is a pre-ACG generation of public source. It does not contain a
working answer to Windows dynamic code policy because nobody in it appears to
have fought it. What it does contain is the full toolbox that current client
protection has to be reasoned against. That reasoning is this document's job,
and the ACG verdicts are inference from API semantics plus the measurements in
this repo, not claims from archive tests.

## 1. What the target actually applies

### 1.1 The mitigation structures (local Windows SDK, not the archive)

Read from the installed Windows SDK 10.0.26100.0:

- `C:\Program Files (x86)\Windows Kits\10\Include\10.0.26100.0\um\winnt.h:13109-13120`
  defines `PROCESS_MITIGATION_DYNAMIC_CODE_POLICY` with bits
  `ProhibitDynamicCode`, `AllowThreadOptOut`,
  `AllowRemoteDowngrade`, `AuditProhibitDynamicCode`.
- `winnt.h:13136-13148` defines
  `PROCESS_MITIGATION_BINARY_SIGNATURE_POLICY`
  (`MicrosoftSignedOnly`, `StoreSignedOnly`,
  `MitigationOptIn`) and `winnt.h:13161-13173` defines
  `PROCESS_MITIGATION_IMAGE_LOAD_POLICY`
  (`NoRemoteImages`, `NoLowMandatoryLabelImages`,
  `PreferSystem32Images`).
- `um\WinBase.h:3586-3587` defines
  `PROC_THREAD_ATTRIBUTE_MITIGATION_POLICY` for applying policy at
  process creation; `um\processthreadsapi.h:843` declares
  `SetProcessMitigationPolicy`, which can only tighten a policy;
  `processthreadsapi.h:1044` and `:1068` expose
  `ThreadDynamicCodePolicy` through `SetThreadInformation`.

Practical consequences, in the order they hit a loader:

1. With `ProhibitDynamicCode` set, the process cannot allocate
   executable memory or turn writable memory executable. This is what the repo
   measured: `VirtualProtect` to `PAGE_EXECUTE_READWRITE`
   fails with 1655, the "process prohibits dynamic code generation" error
   (docs/evidence/loader-replacement-2026-11-28.md:53-56).
2. Executable pages backed by a mapped image are not dynamic code, but the
   target also applies its own module checks, and a signature policy (when set)
   rejects images that do not carry the expected signer. The repo measured that
   locally trusted signing is not enough for the loader replacement
   (docs/evidence/loader-replacement-2026-11-28.md:34-45, and
   docs/ATTEMPTS-LOG.md:31-35).
3. Handle rights are stripped after initialisation, and writes performed during
   the suspended window are detected and fatal, so the "external process writes
   memory" family is dead before ACG is even reached
   (docs/evidence/stock-injection-2026-11-28.md:56-107).
4. Thread opt-out and remote downgrade exist only if the corresponding bits are
   set. Nothing in the archive and nothing in this repo has yet dumped the
   client's actual flag word. The proxy loader already queries it
   (tools/proxyloader/proxy.cpp:89-95) but no run result is recorded here.

### 1.2 Two different walls, often confused

- Wall A, Windows ACG: kernel-enforced; cannot be disabled from user mode
  inside the process; no API that relaxes it exists, only the two opt-out bits
  above.
- Wall B, Hyperion module blocking: user-mode (or module-internal) checks in
  the Roblox image and loader DLL: blocked-image name notification, module
  signature/certificate checks, .byfron encrypted code with periodic integrity
  checks, ntdll hook trampolines, loader-lock and process scans.

Archive projects defeat Wall B almost exclusively. Several of them also patched
Hyperion's own "RWX becomes RW" behaviour, which is a user-mode imitation of
ACG. None of them defeat Wall A, because Wall A did not exist in their era.

## 2. Archive techniques, with ACG verdicts

Each entry: evidence, mechanism, ACG verdict, detection profile, effort,
recommendation. "Archive path" means relative to the archive root.

### T1. Hyperion patch table after .byfron remap

Evidence:
- `1633__roblox intergrity inj/Integrity/Integrity/Integrity.cpp:25-46`
  shows the flow: open the game process, find Hyperion in
  `RobloxPlayerBeta.dll`, install an `NtOpenProcess`
  hook in helper processes, suspend, remap `.byfron`, apply the
  patch table, resume, inject.
- `.../Integrity/Memory/Memory.cpp:50-72` (RemapMemory) reads the
  section, calls `NtUnmapViewOfSection`, re-allocates the same
  range with `VirtualAllocEx`/`PAGE_EXECUTE_READWRITE`,
  writes the bytes back and leaves `PAGE_EXECUTE_READ`.
- `.../Integrity/Memory/Memory.cpp:15-22` (PatchAddr) is
  `VirtualProtectEx(..., 0x40, ...)`, write, restore.
- `.../Integrity/Patches.h:13-46` is the site list. The labels
  matter more than the RVAs: `generalIntegrity` (every ~5 s),
  `subIntegrityJNZ`, `staticIntegritycj`,
  `remapCheck` ("necessary so we can even patch"),
  `processScan` (Cheat Engine, x64dbg, Scylla),
  `dllMainInitCallIntercept` ("instant detection of loaded
  module"), `loadLock` ("Block NtCreateSection for SEC_IMAGE"),
  `certificateCheck` ("1 == valid, 201 == WindowsDll"),
  `yaraCaller` ("ruleset-based detection for modules"),
  `whitelist` ("RWX gets set to RW"),
  `controlFlowGuard`, `blockPageEncryption`,
  `trampolineIntegrity` ("Hyperion's ntdll hook trampoline").
- `.../Patches.h:53-68` is the byte-level edit for every label.

Mechanism: neutralise Hyperion's integrity, module detection, certificate,
CFG and RWX-downgrade logic, then inject a module the classic way.
`Patches.h:43` is especially interesting: in that build Hyperion
itself rewrote RWX protections to RW. That is a Hyperion-side imitation of
dynamic-code policy, not the Windows mitigation.

ACG verdict: blocked. Both the remap and every code patch require a protection
change that ACG refuses (1655), and the loader step itself uses
`VirtualAllocEx` RWX plus `CreateRemoteThread`
(`.../Injection/Injection.cpp:24-69`). A loader that runs before
ACG (see T8) could in principle apply a subset of these patches, but only after
the image decrypts and before the policy lands, and only on pages whose
protection changes are still allowed.

Detection: very high. Remapped `.byfron` is an integrity anomaly,
private RWX regions are visible to a scanner, a multi-entry patch table is
signature-visible, and the process suspend is a behavioural flag.

Effort: very high. Every client update invalidates dozens of RVAs (the repo
already hit this: docs/EXECUTION-METHODS-SURVEY.md:66-71).

Recommendation: use as a map of what Hyperion checks, not as a product path.
The useful reusable idea is the `whitelist` and
`loadLock` labels: they show that module loading and RWX
downgrade were both enforced inside Roblox's own module before Windows ACG
existed.

### T2. Loader-notification list unlink plus ntdll hook trampoline patch

Evidence:
- `2696__worst_injector_even_made/loadlib/Main.cpp:98-196`
  resolves `LdrpDllNotificationList` by registering a dummy
  callback through `LdrRegisterDllNotification`, reading the
  cookie list links, and computing the remote list head from the local ntdll
  RVA.
- `.../loadlib/Main.cpp:198-272` verifies the list with a
  bidirectional walk to reject torn reads.
- `.../loadlib/Main.cpp:33-39` and `:330-367` replace
  the first bytes of the function that Hyperion's ntdll hook trampoline jumps
  to with a raw `NtCreateSection` syscall stub, which removes
  Hyperion's `SEC_IMAGE` load lock for the following
  `LoadLibrary` call.
- `.../loadlib/Main.cpp:407-460` allocates the loader context,
  patch caves and starts the load thread.
- `2602__Mist Executor Leak/main.cpp:100-160` and `:229-290`
  are the same two moves in another leak: resolve the notification list via a
  dummy registration, unlink every entry, patch the section hook trampoline.
  `.../main.cpp:321-343` then uses a cave inside
  `winsta.dll` for the `LoadLibraryA` stub.

Mechanism: blind `ClientBlockedImage` by removing the loader
notification consumer before the module loads, and clear the module-load hook
so `SEC_IMAGE` mappings pass.

ACG verdict: blocked for the module load itself. Unlinking notifications does
not create executable memory; an unsigned loader DLL still has to be mapped,
and ACG refuses executable section views. Patching ntdll image code needs
`VirtualProtectEx` RWX, which fails 1655 after init. The repo's own
proxy experiment confirms the limits: patching the notification registration
before loading the original still produced the same blocked-image line
(docs/evidence/loader-replacement-2026-11-28.md:13-15 and :34-38). Two-byte writes to
already-writable data are a different story and remain useful (see T6).

Detection: medium-high. A kernel list with no consumers is suspicious, the
trampoline patch is a naked code modification, and Hyperion's own integrity
scan covers ntdll hooks.

Effort: medium. The archive code is complete and the RVA derivation is
portable, but it solves Wall B, not Wall A.

Recommendation: retain the list-resolution and trampoline-repair idea for a
pre-ACG in-process patcher, but do not present it as an ACG bypass.

### T3. Image section mapping plus thread hijack (manual map family)

Evidence:
- `1670__thread hijacking with iocomp inj/injector.cpp:27-133`
  reserves sections in a cover DLL, writes the module image, creates a section
  with `PAGE_EXECUTE_READWRITE`, maps it into the target with an
  executable view, writes a jump stub and runs it through an IO completion
  port (`execute_via_iocp`, no `CreateRemoteThread`).
- `1726__roblox injector/Injector.cpp` (surveyed in
  docs/EXECUTION-METHODS-SURVEY.md:24-33) is the same family with
  `NtCreateSection`/`NtMapViewOfSection`,
  `ZwSetIoCompletion` and a suspended-thread context hijack.
- `1633__roblox intergrity inj/Integrity/Memory/Memory.cpp:75-208`
  (RemapMemoryHard) does the file-backed variant with
  `NtCreateSection(PAGE_EXECUTE_WRITECOPY)` and an executable
  `NtMapViewOfSection` over the old section.

Mechanism: avoid `LoadLibrary` and remote threads by mapping an
image section and hijacking an existing thread.

ACG verdict: blocked. Executable section views and executable protect changes
are exactly what the mitigation prohibits. This is the cleanest loader family
in the archive and the least useful under ACG.

Detection: medium. No module in the PEB and no remote thread, but the section
and the executable private view are visible to a memory scanner.

Effort: medium to build, high to keep working (cover DLL choice, mapping
synchronisation, unwind data, TLS).

Recommendation: keep as the execution executor only if a pre-ACG allocation
window already exists (T8). It is not a solution by itself.

### T4. Self-image remap (cheat-side self protection)

Evidence:
- `120__orthodox v2 Source/Orthodox-Streamable/otd/protection/protect/selfcode/selfcode.cpp:92-113`
  allocates an image-sized RWX copy, runs the remapper, frees it and then
  probes every protection value.
- `.../selfcode/remap.cpp:20-70` creates a pagefile section with
  `PAGE_EXECUTE_READWRITE` + `SEC_NO_CHANGE`, maps it
  read/write to copy the image, unmaps the original image, then remaps the
  same ranges read/execute, read-only and read/write.
- `2518__Chaos.xyz External - Source/.../selfcode/remap.cpp:20-70`
  is the same code in another leak.

Mechanism: the cheat rewrites its own image through a section so the on-disk
file no longer matches memory and a scanner cannot trust the mapped image. It
does not defeat external checks; it defeats cross-view comparison.

ACG verdict: blocked in the target process (RWX allocation and executable
mapping). In a separately launched cheat process without ACG it still works,
which is presumably why it kept shipping.

Detection: very high inside the game process, low in the cheat's own process.

Effort: medium.

Recommendation: not applicable to the target; relevant only if the module ever
runs in a process we control.

### T5. Kernel driver, read/write plus VAD hiding

Evidence:
- `974__rbx offsetless inj/Roblox-Injector-main/opensrcinj/driver/main.c:2`
  says the driver is a third-party drop and is not used by that injector.
- `.../driver/main.c:186` and `:221` copy memory in and
  out through `MmCopyVirtualMemory`.
- `.../driver/main.c:227-236` does `ZwProtectVirtualMemory`
  through a kernel-opened handle; `:238-249` does
  `ZwAllocateVirtualMemory` the same way.
- `.../driver/main.c:259-300` unlinks a VAD node from the target's
  VadRoot so an allocation disappears from user-mode queries, and restores it
  on process exit (`:302`).
- `2886__offsetless injector/...` contains the same driver source in a second copy.

Mechanism: kernel read/write, kernel protection changes, and VAD unlink so a
mapped payload is not enumerated.

ACG verdict: unknown, leaning to "read/write and hiding yes, execution no".
The driver's ZwAllocate/ZwProtect calls still name the target process and its
mitigation is expected to be consulted in the memory manager; the archive has
no ACG-era test. The capability that would matter for ACG, mapping executable
pages with MDLs or patching the target's mitigation state from kernel context,
is not present in this driver (inference: MmCopyVirtualMemory and
ZwProtectVirtualMemory are ordinary memory paths, not MDL mapping).

Detection: driver load and IOCTL traffic, object callbacks, VAD tree
consistency checks, and kernel signing policy (ELAM/WDAC on the machine).

Effort: very high: driver build, signing or vulnerable-driver load, kernel
crash risk, machine-wide visibility.

Recommendation: do not productise. If a kernel path is ever explored, the
experiment should be a separate alpha branch with an explicit threat model,
and the first question must be whether the target's ACG is enforced on the
kernel call path or only on user-mode callers. Nothing in the archive answers
that.

### T6. Data-only hooks and code reuse (the ACG-compatible pattern)

Evidence:
- `1674__external instannce.new/instance-new-master/CallGate.h:8-14`
  states the constraint directly: Hyperion guards `.text`, so
  inline hooks are excluded; write only to `.data` and keep the
  stub in another DLL or an XRW page. Version `1676__jew dick
  hack/jew-dick-hack-main/src/features/lua/vm/CallGate.h` repeats it.
- `1645__Charm/charm-main/charm/tools/engine_wallcheck_stepworld_probe.py:14-16`
  describes Hyperion's periodic .text integrity scan and says the
  descriptor-slot hook "survives" because it changes a data pointer, not code.
  `:217` and `:235` warn that an inline hook will
  trip the scan and that the hook must be descriptor-slot only.
- `1645__Charm/charm-main/charm/src/features/silentaim/silent.cpp:1196-1203`
  (and the same block in `movement.cpp`, `purchase_notifier.cpp`,
  `engine_wallcheck.cpp`, `desync_hook.hpp`,
  `minimap_viewport_native.hpp`) calls
  `SetProcessValidCallTargets` before calling a non-CFG target.
  That is CFG call-target validation, not ACG and not an ACG bypass; the name
  keeps getting confused with dynamic code policy.

Mechanism: change a function pointer or descriptor slot in writable memory so
the engine calls an existing function or a small thunk in an already
executable, signed image. No new executable memory is created.

ACG verdict: not affected by ACG in the narrow sense: no allocation and no
protection change, so 1655 never occurs. It still requires (a) the write target
to be a writable page, (b) the code eventually executed to live in an
image-backed signed module or to be an existing engine function, and (c) the
write to survive Hyperion's data integrity checks. The archive demonstrates the
pattern in external cheats against an older Hyperion; no archive source proves
it on a current ACG client. Treat the ACG compatibility as inference from the
mechanism.

Detection: medium. Data integrity checks, unexpected descriptor values, and
behavioural anomalies; a .text scan does not catch it by design.

Effort: medium for a few surgical swaps, high for a full environment (a Luau
VM cannot live in a descriptor slot).

Recommendation: this is the only user-mode pattern in the archive whose
mechanism is compatible with ACG. Pair it with the repo's existing surgical
patch work: the blocked-image decision branch at main-module RVA 0x4E52B74 is
code, so under ACG the useful move is to find the writable flag or pointer that
feeds it and steer that, not to rewrite the instruction bytes
(docs/evidence/loader-replacement-2026-11-28.md:60-75).

### T7. Hyperion emulation and the split-host loader family (Madium-type)

Evidence:
- `2800__Cosmic_Volt_Madium Hyperion Emulation/Emulate-Hyperion-main/README.md:10-12`
  summarises the design: a fault-driven on-demand page decryptor running
  Hyperion's own native code, not a bytecode VM.
- `.../README.md:20-35` describes .boot as ChaCha20 encrypted,
  non-executable code, a vectored exception handler catching execute faults,
  decrypting one page, rebasing and resuming.
- `.../README.md:43-47` and `:240-292` state the
  purpose: run authentic Hyperion in an isolated clean host and relay its
  answers over IPC, never patching or faking its checks.
- `.../README.md:445-449` points at a module-stomping injector for
  the host, with the note that for the emulator "that is not what we want
  here" because the host is a process we control, not the game.

Mechanism: separate the anti-cheat's execution environment from the game, so
the game process is not the thing Hyperion is scanning. The README does not
describe an in-client injection route, and it does not mention ACG.

ACG verdict: does not bypass ACG in the game process. The emulator host runs
without ACG and can be module-stomped freely; the game client still needs
in-process code to bridge the IPC, and that bridge is subject to ACG, module
blocking and handle restrictions. The value is telemetry and detection
separation, not executable memory.

Detection: high for the loader chain and IPC, medium for the host itself.
Effort: very high. This is a research project, not a patch.

Recommendation: keep as the reference for why Madium-type loaders can accept an
unsigned module (they replace or emulate the loader chain outside the original
protection context; see also docs/EXECUTION-METHODS-SURVEY.md:42-45), but do not
rebuild it. The repo's architecture already lists "no Hyperion emulator
rebuild" as a non-goal (docs/ARCHITECTURE.md:42-44).

### T8. Signed-loader reuse and the replacement loader proxy

Archive evidence is indirect; the repo evidence is direct and negative:
- `1633__roblox intergrity inj/Integrity/Integrity/Patches.h:41`
  and `:58` show the certificate check and how it was forced to
  `valid` (mov r11b, 1). That is the archive's answer to module
  signing: patch the check, not reuse a signature.
- The repo tried the modern variants on the stock client: local code-signing
  certificate still blocked, FullDllName retarget still blocked, notification
  stub still blocked, and the block line names the replacement DLL
  (docs/evidence/loader-replacement-2026-11-28.md:34-45).
- The only configuration that reaches ~4 s is: proxy in DllMain loads the
  renamed original first, no threads, no CRT containers before
  `LoadLibrary` (docs/evidence/loader-replacement-2026-11-28.md:77-89).

Mechanism: put our code in the process before Hyperion starts, by replacing a
signed component, then patch what remains before or during initialisation.

ACG verdict: partially relevant. The proxy runs before ACG and is the only
known pre-ACG code window, which makes it the right place to pre-allocate
executable memory (T1/T3/T6 all need that window) and to observe when the
policy lands (proxy.cpp already queries it). It is not itself a bypass of
either wall: the loader image is still checked, and the module still has to be
mapped without dynamic code.

Detection: extremely high. Loader replacement is the most invasive thing a
client can see.

Effort: very high, and already proven fragile.

Recommendation: use the proxy only as the pre-ACG bootstrap and instrumentation
vehicle. Do not treat "signed loader reuse" as a solved route; the repo already
proved local signing and list manipulation are insufficient on this client.

### T9. External-only reads (no code in target)

Evidence: the archive is full of external cheats; the most relevant modern
notes are `1645__Charm/charm-main/charm/tools/engine_wallcheck_kernel_vtable_probe.py:1-30`
and the CFG-based call attempts above. Externals read memory and render in
their own process.

Mechanism: OpenProcess, read memory, draw overlay; optionally a kernel driver
for reads (T5).

ACG verdict: unaffected by ACG by construction, because no code runs in the
target. Cannot host a Luau environment, so it is not an executor path, only a
fallback for ESP/aim style features. On this client the repo measured that even
external reads become hard after init: OpenProcess with full access is denied
and VM writes/allocs are stripped (docs/evidence/stock-injection-2026-11-28.md:10-33 and :56-107).

Detection: handle access, overlay window, driver.

Effort: low to medium for reads; high for features that need calls.

Recommendation: not a route to script execution. Keep only as a diagnostic and
fallback feature set.

### T10. Static .byfron decryption

Evidence: `3229__Roblox Decryptor/Roblox-Decryptor-main/README.md:1-10`
explains that the loader DLL's `.byfron` section carries the
cipher routine, band dispatch, frame values and key blob used to decrypt the
EXE's `.text` pages; sections 3 to 8 (lines 30-83) document bands,
dispatch chain, frame slots, keys and the page loop; the tool decrypts on disk
without launching the game.

Mechanism: offline recovery of cleartext to locate checks and compute patch
sites without dynamic tracing.

ACG verdict: no runtime effect; it is an analysis enabler for T1, T2 and the
repo's own block-branch work.

Detection: none at runtime (disk artifact only).

Effort: medium, changes every update.

Recommendation: use for locating the blocked-image logic and integrity checks,
but remember that decrypted bytes are still code the current ACG refuses to let
us modify after init.

## 3. The two walls, ranked by what a modern loader can actually do

| route | Wall B (Hyperion) | Wall A (ACG) | detection | effort | verdict |
| --- | --- | --- | --- | --- | --- |
| T1 Hyperion patch table | defeats it | blocked | very high | very high | analysis reference only |
| T2 notification unlink + hook trampoline patch | defeats parts | blocked for the load itself | high | medium | not sufficient |
| T3 section map + hijack | needs T1/T2 | blocked | medium | medium | executor only with a pre-ACG window |
| T4 self remap | defeats scanners | blocked in target | very high | medium | not applicable |
| T5 kernel driver | unmeasured | unknown, likely partial | high | very high | alpha experiment only |
| T6 data-only hooks | evades .text scans | compatible (inference) | medium | medium | best user-mode candidate |
| T7 emulation / split host | removes the target from the scan | does not address | high | very high | leave as reference |
| T8 loader proxy | in-process before init | only pre-ACG window | very high | very high | bootstrap and instrumentation |
| T9 external reads | no code in target | unaffected | low-medium | low-medium | fallback features only |
| T10 static decryptor | analysis only | analysis only | none | medium | keep as tooling |

The archive's pattern is consistent: every real public bypass either
neutralises Hyperion's user-mode checks (T1, T2) or avoids loading our code
into the protected process at all (T7, T9). None of them answer a kernel-level
dynamic code policy, because none of them had to. A modern loader has to solve
both walls, and the only wall the archive can help with is B.

## 3.1 Direct answers to the questions that started this survey

- How do public executors deal with ACG? They do not. The archive has no ACG-era
  source and no project sets ProcessDynamicCodePolicy. Every in-process loader
  in it would fail at the first executable allocation or protection change under
  the mitigation. The archive's loaders are answers to Hyperion, not to Windows.
- How is the blocked-image check neutralised? Two ways appear in source:
  removing the loader-notification consumer so the name check never fires
  (T2), and patching the check itself plus the certificate check (T1). The repo
  measured that the notification route alone is not sufficient on this client;
  the repo's replacement loader was still named in the block line even after a
  notification stub, a PEB unlink, a FullDllName retarget and a locally trusted
  signature.
- What about patch tables, ELAM and signed loader reuse? Patch tables exist
  (T1, T2) but are per-build and defeated by the code-write restriction. No
  archive file references ELAM, WDAC or a CI policy bypass; the only signature
  answer in the corpus is the certificate-check patch (T1, T8). Signed loader
  reuse is represented by the repo's own proxy experiments, not by archive
  source, and those experiments were negative.
- What about kernel drivers? One archived read/write plus VAD-hiding driver
  exists (T5). It is not an executable mapper, has no ACG test, and its own
  source notes it was not used by the injector it shipped with.
- What should this repo do? Keep the loader proxy as the only pre-ACG code
  window, measure the mitigation flag word there, prefer data-only changes once
  the policy is live, and treat kernel or emulator work as separate research.
  Section 4 expands this.

## 4. Recommendation for executor-rebuild 0.1.0beta

1. Stop retrying the failed external routes. Repo evidence is conclusive:
   CreateRemoteThread plus LoadLibrary, OpenProcess writes, manual map,
   suspended-window writes and notification stubs are all denied or fatal
   (docs/ATTEMPTS-LOG.md:19-43). Do not spend more time there.
2. Keep the loader proxy as the pre-ACG bootstrap. In DllMain, before loading
   the original, allocate the module image with raw Win32 calls only (no
   threads, no CRT containers, no std::vector), then let the original loader
   load and decrypt. This is the only known window where executable memory can be
   reserved (inference: no archive source exercises it), and the repo already
   knows the synchronous mapping crash path
   (docs/evidence/loader-replacement-2026-11-28.md:77-89).
3. Query and record the mitigation flag word from the proxy at every stage
   (proxy.cpp:89-95 already has the call). The bits decide whether thread
   opt-out or remote downgrade are even possible; without that number every
   ACG discussion is guesswork. This is a read-only measurement, not a bypass.
4. Prefer data-only changes after init (T6). A pointer swap in writable data is
   ACG-legal; a code-byte patch is not. If the blocked-image decision can be
   deflected by a flag or a data pointer rather than by editing instructions,
   that is worth more than any RWX gymnastics.
5. Treat any pre-ACG executable allocation as a staging page, not a module
   mapping. The archive's manual mappers all require executable mappings at
   map time; under ACG the mapping must be prepared earlier and executed later,
   which is a different architecture from every loader in the corpus.
6. Do not pursue a kernel driver on beta. It is the only route with a plausible
   chance against ACG, and it is also the highest signing, detection and crash
   risk. If it is ever attempted, do it on alpha with an isolated machine and
   an explicit acceptance test, and answer the kernel-versus-user-mode
   enforcement question first.
7. Keep Madium-type emulation out of the build. It is a different product with
   a different trust model; the repo already lists it as a non-goal
   (docs/ARCHITECTURE.md:42-44).
8. Raise the technical bar for "works": acceptance means the module entry runs,
   the 1212 listener answers, and smoke plus sUNC pass in the same session. A
   silent process survival is not evidence (the repo already learned that with
   manual map: docs/evidence/stock-injection-2026-11-28.md:23-27).

## 5. Open questions and explicit unknowns

- Which ACG bits does the client set? `ProhibitDynamicCode` alone,
  or with `AllowThreadOptOut` or `AllowRemoteDowngrade`?
  Nothing measured yet. The proxy's query is the cheapest answer.
- Does the client also set `PROCESS_MITIGATION_BINARY_SIGNATURE_POLICY`?
  If it does, no signed-loader reuse can work even with a valid local
  certificate, which matches the repo's negative signing result.
- When exactly is the policy applied relative to loader DllMain and to image
  decryption? The repo has a ~4 s timeline for the block line but no
  policy-application timestamp. The proxy can log it.
- Does Hyperion scan private executable regions, or only loaded modules and
  .text integrity? T6 and pre-allocated staging pages depend on this. The
  archive has no ACG-era answer.
- Does ACG enforcement apply to kernel-initiated protection changes on the
  target? No archive source tests it; the archived driver is read/write plus
  VAD hiding, not an executable mapper.
- Does `ClientBlockedImage` decide on name, signature, hash, or
  all three in the current build? The reversal note (T2, and the
  `2794__ClientMemStatus` copy at
  `2794__ClientMemStatus - _blob_main_reversal.md/ClientMemStatus-main/reversal.md:13-30`)
  shows a name-based loader-notification consumer in the analysed build, but
  the repo's signing and retarget tests both failed, so at least one more
  input exists (signature pinning or file hash) in the current client.

## 6. Appendix: archive files read for this document

Directly cited above:

- 1633__roblox intergrity inj/Integrity/Integrity/{Integrity.cpp, Patches.h,
  Injection/Injection.cpp, Memory/Memory.cpp, ExternalChecks/External.cpp}
- 1670__thread hijacking with iocomp inj/injector.cpp
- 1726__roblox injector/Injector.cpp (via docs/EXECUTION-METHODS-SURVEY.md)
- 2602__Mist Executor Leak/main.cpp
- 2696__worst_injector_even_made/loadlib/Main.cpp
- 974__rbx offsetless inj/Roblox-Injector-main/opensrcinj/driver/main.c
- 2886__offsetless injector/Roblox-Injector-main/opensrcinj/driver/main.c
- 113__layuh Source/layuh/layuh/intro.cpp:495-518 (self-hardening)
- 116__euphoria Source/src/security/antidbg.h:775-791 (self-hardening)
- 120__orthodox v2 Source/Orthodox-Streamable/otd/protection/protect/selfcode/{selfcode.cpp, remap.cpp}
- 2518__Chaos.xyz External - Source/chaosexternalsrc(3)/decentsource/protection/protect/selfcode/remap.cpp
- 1674__external instannce.new/instance-new-master/CallGate.h
- 1676__jew dick hack/jew-dick-hack-main/src/features/lua/vm/CallGate.h
- 1645__Charm/charm-main/charm/tools/engine_wallcheck_stepworld_probe.py
- 1645__Charm/charm-main/charm/tools/engine_wallcheck_kernel_vtable_probe.py
- 1645__Charm/charm-main/charm/src/features/silentaim/silent.cpp,
  movement/movement.cpp, purchase_notifier/purchase_notifier.cpp,
  engine_wallcheck/engine_wallcheck.cpp, aimbot/desync_hook.hpp,
  esp/minimap_viewport_native.hpp
- 2800__Cosmic_Volt_Madium Hyperion Emulation/Emulate-Hyperion-main/README.md
- 3229__Roblox Decryptor/Roblox-Decryptor-main/README.md
- 2794__ClientMemStatus - _blob_main_reversal.md/ClientMemStatus-main/reversal.md
- 2789__ClientMemStatus - _blob_main_reversal.md ClientBlockedImag/...ClientBlockedImag.md

Repo sources used only as current-client measurements and context:

- docs/evidence/loader-replacement-2026-11-28.md
- docs/evidence/stock-injection-2026-11-28.md
- docs/ATTEMPTS-LOG.md
- docs/EXECUTION-METHODS-SURVEY.md
- docs/ARCHITECTURE.md
- tools/proxyloader/proxy.cpp

Local Windows SDK references (no archive involvement): winnt.h, WinBase.h and
processthreadsapi.h under C:\Program Files (x86)\Windows Kits\10\Include\10.0.26100.0\um.

Negative results are part of the evidence: no archive file contains
`ProhibitDynamicCode`, `ArbitraryCodeGuard`,
`ProcessDynamicCodePolicy`, `AllowThreadOptOut` or
`AllowRemoteDowngrade`. The public corpus in this archive stops just
before the mitigation that now blocks the rebuild.
