# Architecture

## Layers

```
executor-workbench.exe  (Rust, std only)
  |- CLI: exec / console / status / mcp
  |- TCP 127.0.0.1:1212  -> script in   (u32 BE length + bytes, 8 MB cap)
  |- TCP 127.0.0.1:1213  <- console out (u32 BE len+1, u8 level, payload)
  v
Lunar-Module.dll (injected into the running RobloxPlayerBeta.exe)
  |- hooks: ScriptContext userthread, Luau VM, __index/__newindex/__namecall
  |- environment: 28 libraries (script 68 KB, signals 95 KB, reflection 44 KB,
  |  drawing 36 KB + immediate 22 KB, raknet 41 KB, debug, crypt, filesystem,
  |  actor, http, rconsole, websocket, input, cache, metatable, closures, oref)
  |- renderer: D3D11 ImGui menu + Drawing overlay
  v
Roblox engine + DataModel (native, untouched)
```

## Injection

`executor-inject.exe` opens the running client, resolves LoadLibraryW, allocates the
DLL path, and creates a remote thread (simple path). Manual map (Mist reference) is the
fallback if the deployed loader blocks the simple path. The client is already patched by
Madium, so the game process is expected to be reachable; a probe DLL confirms this in M1.

## Offsets

`tools/offsetctl` reads the installed `RobloxPlayerBeta.exe`, resolves the RVAs currently
hardcoded in `module/RBX/update.hpp`, and emits `module/generated/offset_header.hpp`
plus `out/offsets-report.json`. The header embeds the client version id and exe SHA-256.
The module refuses to initialize when the running client hash does not match, which turns a
silent crash into a readable error.

## Build

`scripts/build.ps1` enters the MSVC x64 environment, builds `module/Module.vcxproj`
with v143, then `cargo build --release` for the workbench. `scripts/ci.ps1` runs build,
tests, audit and offset verification offline and writes `out/ci-report.json`.

## Non-goals

- No Hyperion emulator rebuild. The deployed loader stays as-is.
- No client file modification. Tests inject into a running client and exit.
- No distribution, no remote, no cloud CI.
