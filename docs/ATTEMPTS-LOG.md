# Attempts log

Rule: every attempt is recorded here with its outcome. Do not repeat a failed attempt
unless a new fact changes its odds. Do not sink hours into low-probability paths.

## Successes

- Stock client restored (signed RobloxPlayerBeta.dll 17,910,768 bytes) and joins place
  95206881: real log line "! Joining game ... at 10.30.5.9".
- External UI runs: Vue 3 + Monaco frontend, local Node backend on 127.0.0.1:7878,
  browser-hosted mode screenshot committed (docs/evidence/edge-webui2-2026-11-28.png).
- Tauri 2 project builds (webui/src-tauri/target/release/madium.exe, 6.7 MB) but cannot
  start on this machine (see failures).
- Branch model live: 0.1.0alpha / 0.1.0beta / 0.1.0stable, policy docs committed.
- Archive execution survey written (docs/EXECUTION-METHODS-SURVEY.md).

## Failures: do not repeat without a new fact

1. CreateRemoteThread + LoadLibraryW into a running client: no module, no log.
2. OpenProcess(PROCESS_ALL_ACCESS) on a running client: error 5.
3. CREATE_SUSPENDED + LoadLibraryW: STATUS_ACCESS_DENIED (0xC0000022).
4. Remote thread created before resume: client dies (thread exit 0xC0000002).
5. Remote thread created after resume: error 5.
6. VirtualAllocEx/WriteProcessMemory into a suspended process: client dies after resume.
   (Confound noted: direct CreateProcess children die regardless; tests must launch through
   the shell/protocol path.)
7. External manual map + entry call: no module, no listener.
8. External ntdll!LdrRegisterDllNotification patch: client dies.
9. Signing the module with a locally trusted code-signing cert: LoadLibrary still denied
   (pinned signer or file-hash whitelist).
10. DebugActiveProcess on a running client: error 5.
11. Loader replacement proxy: game starts, but Hyperion blocks the loader image at ~4 s
    ("ClientBlockedImage Blocked DLL ...robloxplayerbeta.dll"). Counters that did NOT work:
    notification stub, PEB unlink, FullDllName retarget, local signing, NtTerminateProcess
    hook.
12. Patching game code before decryption: encrypted image bytes, decryption output corrupted,
    client dies.
13. Starting threads inside DllMain before LoadLibrary(original loader): loader lock blocks
    the threads, game never starts.
14. Mapping the module with std::vector inside DllMain: crash inside MapImage before trace.
15. Electron 45.5.0 on this machine: exit 0xC0000005 even with --no-sandbox/--disable-gpu.
16. Tauri 2 WebView2: WebView2 error 0x8000FFFF; Windows event log shows msedgewebview2.exe
    crashing in msedge.dll with 0x80000003.

## Open approaches (new facts make them worth trying)

- Poll main-module RVA 0x4E52B74 until the decrypted signature 84 C0 appears, then patch to
  31 C0 (xor eax,eax so the following jz is taken) before the ~4 s check.
- Allocate and copy the module image with raw Win32 calls (no CRT containers) before the
  original loader initialises, then resolve imports and call the entry after LoadLibrary
  returns.
- ACG (process dynamic code policy) bypass research: find what public executors do about
  SetProcessMitigationPolicy / dynamic code prohibition.
