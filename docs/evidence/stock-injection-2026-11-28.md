# Stock-client injection attempts (2026-11-28)

Environment: stock Roblox 0.748 (Fishstrap version folder with the original signed
RobloxPlayerBeta.dll restored, Madium files moved to
%LOCALAPPDATA%\Fishstrap\madium-backup-20261128). Client joins place 95206881
("Joining game ... at 10.30.5.9").

## Results

1. CreateRemoteThread + LoadLibraryW into the running client: fails, no module appears,
   no module Logs.log. Hyperion blocks the load silently.

2. OpenProcess(PROCESS_ALL_ACCESS) on the running client: fails with error 5
   (access denied), so out-of-process writes into an already running client are not
   available either.

3. Early injection: launch RobloxPlayerBeta.exe with CREATE_SUSPENDED, write the module
   path and call LoadLibraryW in a remote thread before resuming. The remote LoadLibraryW
   returns STATUS_ACCESS_DENIED (0xC0000022): the loader DLL's DllMain has already run
   during process creation, so the protection is active before the primary thread starts.
   Suspended-process injection is not an early enough window on this client.

4. Manual map: create suspended, map the module sections/imports/relocations into the
   process from the CreateProcess handle (sidesteps LoadLibrary), resume, wait for the
   engine, then call the module entry point in a remote thread. The client process stayed
   alive but never joined and never produced a module Logs.log or the 127.0.0.1:1212
   listener, so this is unproven and currently not usable.

## Conclusion

The archive-supported route is the only one that survives current Hyperion: patch the
Hyperion module after remapping its .byfron section (see docs/EXECUTION-METHODS-SURVEY.md,
project 1633__roblox intergrity inj), then inject with the completion-port hijack. That
patch table targets a different client build, so the sites have to be located in 0.748 by
signature scanning before it can run. Nothing in this document is a stock-execution claim.

## Additional attempts (round 131)

5. Patch ntdll!LdrRegisterDllNotification in the suspended Roblox process to return
   STATUS_UNSUCCESSFUL before resume, then LoadLibrary after 15 s. Result: the first try
   wrote to the local ntdll address (system DLL bases are per-process on this machine),
   the client died; the follow-up PEB walk used to resolve the remote ntdll base failed,
   so no further test ran.

6. Fallback environment: restore the Madium emulator loader with Madium.dll present and
   launch through the roblox:// handler. Result: no Roblox and no Madium process survived,
   no join line, so that environment is dead here. Signed loader restored afterwards and
   the stock client joins 95206881 again (verified in Roblox log).

7. Manual map with a 30 s wait before calling the entry point: client alive but never
   joined, no module Logs.log, no 1212 listener. Unproven.

Nothing above is a stock-execution claim. The remaining route is the .byfron remap plus
runtime-located Hyperion patch sites, which needs dynamic tracing of the loader module.

# Stock injection: handle rights and notification findings (2026-11-28, round 132)

Measurements on the stock, joined client (signed loader, place 95206881):

1. System DLL bases are shared across processes on this machine: ntdll.dll is at the
   same base in the shell and in RobloxPlayerBeta (7FFB61C00000 in that session). So
   external patches of ntdll use the correct address.

2. Patch ntdll!LdrRegisterDllNotification to return STATUS_SUCCESS without registering
   (xor eax,eax; ret) before resuming a suspended Roblox: the client dies. Patching the
   same export to return STATUS_UNSUCCESSFUL also kills the client. The loader treats a
   missing or failed notification registration as fatal, or an integrity check detects
   the patched ntdll export.

3. After Hyperion initialises, VirtualAllocEx and WriteProcessMemory on a process we
   created ourselves fail with error 5 (access denied), even though CreateRemoteThread
   still works on it and LoadLibraryW returns STATUS_ACCESS_DENIED. The protection strips
   VM write/allocation rights from the handle after init.

4. Before resume (CREATE_SUSPENDED) VirtualAllocEx, WriteProcessMemory and
   CreateRemoteThread all succeed, but the loader's DllMain has already run, so a
   LoadLibraryW from that window is denied (0xC0000022). Writes done while suspended are
   useful only if the payload is executed later (remote thread), which works.

5. Shellcode exec test: VirtualAllocEx after init failed, so the test could not run.

Consequence: outside the suspended window we can start threads but not write memory;
inside the window we can write memory but module loading is already denied. The next
viable route is to place a payload while suspended (manual map or in-process patcher) and
execute it after the engine loads. The payload still has to neutralise Hyperion's module
load checks, which requires locating its check sites in 0.748.

# Suspended-window writes are also detected (round 133)

Baseline: stock client launched normally joins place 95206881 and stays alive.

Test: CreateProcess(CREATE_SUSPENDED), then only VirtualAllocEx + WriteProcessMemory of a
benign gate stub, then ResumeThread, no remote thread created at all.

Result: after resume the target process is dead within ~20 s, and CreateRemoteThread from
the existing handle at +5 s fails with error 5. So writing into the process during the
suspended window is itself detected and fatal; there is no safe external window for
allocating or writing memory either.

Earlier result for completeness: creating a remote thread before resume also kills the
client (thread exit 0xC0000002, process gone). Creating it after resume is denied (error 5).

Conclusion: every out-of-process avenue (LoadLibrary, OpenProcess, suspended LoadLibrary,
manual map, pre-resume thread, post-resume thread, suspended-window memory writes) is
either denied or detected and fatal on this client build. A stock bypass requires patching
Hyperion from code that runs before or inside it, which means either a loader-level patch
(signature trust bypass) or a kernel component. Nothing user-mode and external survives.
