# Static audit: module/ (first-party sources)

Scope: `module/` excluding `Dependencies/`. 90 first-party `.cpp/.hpp/.h` files.
Audit date: 2026-11-26. Toolchain: MSVC 14.44.35207 (v143), Windows SDK 10.0.26100.0.

## Network destinations

| Where | What | Action |
|---|---|---|
| `Utilitys/Communication/Communication.cpp` | TCP listener on `127.0.0.1:1212` (accepts a u32 BE length + script, hands it to the task scheduler) and console client to `127.0.0.1:1213` | Kept. Loopback only, this is the documented module/workbench protocol. |
| `RBX/environment/libs/miscellaneous/miscellaneous.hpp/.cpp` | `LuaExpert` posted script bytecode to `https://api.lua.expert/decompile` as a fallback decompiler | Stripped: `LuaExpert::Request` is a no-op returning `"remote decompiler disabled in this build"`. The local `127.0.0.1:3000` Tovek decompiler beside the DLL is kept. |
| `RBX/environment/libs/http/http.cpp` | Every script HttpGet/HttpPost/request attached `Exploit-Guid`, `Lunar-Fingerprint`, `Lunar-User-Identifier` (all the machine HWID) and spoofed LUARMOR client headers | Automatic fingerprint injection removed: headers supplied by the calling script pass through untouched, nothing is added by the module. The WinHTTP executor API itself is kept because it only fires when a script calls it. |
| `Renderer/ui/ui.cpp` | 8 "featured script" loadstring URLs (InfiniteYield, UNC check, Vulnerability-Check, Unnamed-ESP, Myriad, SUNC, Cobalt, Dex) | Kept as plain string literals in the UI list. Nothing executes until the user clicks a row and the row only hands the string to the editor/executor. Noted, not phone-home at load. |
| `RBX/environment/libs/http/http.hpp` | `blocked_domains` deny list: Roblox account/2FA/economy hosts plus public IP/geolocation services | Kept. It blocks those URLs, it does not call them. |

The executor `HttpGet/HttpPost/WebSocket` family (`http.cpp`, `websocket.cpp`) is the advertised Luau API and is script-controlled, not telemetry: no request happens unless a script asks for it.

## Anti-debug

None. `entry.cpp` carries a stale comment ("Anti-debug: immediate check + watchdog thread") over an empty body. There is no `IsDebuggerPresent`, `CheckRemoteDebuggerPresent`, `NtQueryInformationProcess`, `NtSetInformationThread`, PEB/wow64 read, `OpenProcess`, `WriteProcessMemory`, `CreateRemoteThread` or timing check anywhere in the first-party sources. Only `OutputDebugStringA` logging exists (normal debug output, not anti-debug).

## VMProtect

`Utilitys/VMP.hpp` is opt-in. `LUNAR_VMPROTECT` is not defined by the project, so `LUNAR_VMP_MUTATION`, `LUNAR_VMP_VIRTUALIZE`, `LUNAR_VMP_ULTRA` and `LUNAR_VMP_END` all expand to `((void)0)`. No SDK header, no VMProtect.exe post-build step. Nothing to strip; build stays in the unprotected configuration.

## License / key checks

None. No license server, no HWID validation round trip, no serial/key parsing. `c_http::get_hwid()` is a local fingerprint (volume serial based) exposed as `gethwid()/get_hwid()/GetHWID` and shown read-only in the UI; it was being attached to every outgoing HTTP request (see above) and that automatic use is gone.

## Hardcoded absolute paths

No `C:\Users\...` literals. Crash logs go to `%LOCALAPPDATA%\Lunar\Crashlogs\Crashlog_<pid>.txt` via `ExpandEnvironmentStringsW`. Workspace and autoexec directories are resolved next to the module DLL from `GetModuleFileNameA`. Both are local-only and were left as-is.

## Other notes

- `CrashHandler.hpp`: unhandled-exception filter + first-chance VEH + terminate/abort handlers. Writes a local text log (registers, stack, module offsets) and shows a MessageBoxW on a fatal crash. No upload, no telemetry. Kept.
- `RBX/Leaked by.txt` and `RBX/execution/Leaked by.txt`: 26-byte provenance notes ("Leaked in discord.gg/skids"), no code. Left untouched.
- `RBX/fflags.hpp`: 1.2 MB Roblox FFlag name to address table, data only.
- `Dependencies/`: cpp-httplib, nlohmann/json, imgui, ixwebsocket, mbedtls, zstd, cpr, curl, Luau. `ixwebsocket/cpr/curl` are not referenced from the first-party sources anymore; left in the project as shipped.
- No process injection code lives in the module; the separate `injector/` project (not in this scope) does that.

## Retarget summary

- `Module.vcxproj`: `PlatformToolset` `v145` -> `v143` in all four configurations (Release|x64 is the one used).
- Link: added `mbedtls.lib`, `mbedcrypto.lib`, `mbedx509.lib` and `Bcrypt.lib` (mbedTLS 3.x entropy/PSA needs it on Windows). Removed the dead `$(ProjectDir)Dependencies\cryptopp\lib` search path (that directory does not exist). `zstd_static.lib` and its lib directory were already valid.
- `Module.sln`: no toolset pin exists in the solution; `VisualStudioVersion 17.14` is the VS 2022 value, so no change was needed.
- `TargetName Lunar-Module` and `OutDir .\build\` were already correct -> `module\build\Lunar-Module.dll`.
- Added `IntDir = $(ProjectDir)build\obj\` for Release|x64 so object files and the LTCG `.iobj` land under `module/build/` (already gitignored) instead of a stray `module/Module/` tree.
- Kept `stdcpp20` (C++20) and `ExceptionHandling Async` (/EHa).

## Build

Command (from the repo root, cmd):

    "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul && ^
    "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\MSBuild.exe" ^
      module\Module.vcxproj /p:Configuration=Release /p:Platform=x64 /m /nologo ^
      /v:normal /flp:LogFile="module\build\last-build.log;Verbosity=normal"

Result of the full `/t:Rebuild` (clean, all code recompiled): 0 errors, 104 warnings in about 28 s. All warnings come from `Dependencies` (Luau C4005 macro redefinition in `ludata.h`, C4018 signedness, C4305/C4309 truncation) and pre-existed the port; no first-party file produces a warning.
Artifact: `module\build\Lunar-Module.dll`, 3,194,368 bytes (3.05 MiB), PE32+ x64 DLL, subsystem Windows GUI. Build log: `module\build\last-build.log`.

## Offset header

`module/generated/offset_header.hpp` did not exist when this port was built, so `RBX/update.hpp` was left untouched as instructed. The offsetctl owner writes that header; once it lands, wiring it is a one-line include at the top of `RBX/update.hpp` (or of `globals.h`) inside an `#if __has_include(...)` guard.


## 2026-11-27 deep pass status

Verified working:
- loader wrapper accepts unsigned bytecode with a plain {data,size} argument and bytecode v9; returns
  status 0 and pushes a real Lua closure (type 7), verified on the main thread and on a selected
  engine thread
- lua_State, global_State, Closure, Proto, TString and TValue offsets validated from live memory
- engine thread discovery via global+0x50 list with validation
- protected-run harness, single-step tracing, VEH crash capture, crash file logging
- deep-link auto-launch loop, CLI (workbench) and Discord notifier

Blocking issue:
- our compiled bytecode carries opcode numbers from the ported Luau tree; this build's interpreter
  dispatches different numbers and its default case is int 29h (fail-fast). Real engine chunks are
  dispatch-valid (3/4 sampled words), ours are 1/4.
- engine-side source compilation is reachable but refuses our thread (status 3) because identity
  offsets inherited from the ported tree are invalid for this build (IdentityPtr points at .rdata,
  GetTlsPointer is a constant).

Next step: map the compiler opcode enum to this build's numbering (empirically from real chunk
bytes), then the existing load path and frame should execute a print.

## 2026-11-27 SUCCESS: Lua print working

Approach: isolated Luau VM DLL (iso/Luau pristine tree + iso/iso.cpp bridge) loaded by the module;
print bridged to engine Print, so output shows in the Roblox dev console.

Evidence:
- module build109, client pid 25252
- CLI: executor-workbench exec -> sent 28 bytes to 127.0.0.1:1212
- module log: print: MINI_BOOT_OK, isovm: exec request (28 bytes), print: CLI_PRINT_OK	3
- client log: Error [FLog::CreatorError] Error: CLI_PRINT_OK	3
- F9 Developer Console screenshot: out/f9-console-20261127-115817.png
  (shows 11:57:40 MINI_BOOT_OK and 11:57:54 CLI_PRINT_OK 3)
- Discord upload message id <discord-message-id>

Status: the executor rebuild now has a working end-to-end print path through its own module and CLI.
