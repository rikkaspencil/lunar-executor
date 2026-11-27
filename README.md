# Lunar Executor

From-scratch Roblox executor research: injected module, vendored Luau compiler, engine bytecode loader, execution in the live client Lua VM, local CLI.

## Status

- injected module + local CLI (TCP 127.0.0.1) work
- scripts execute in the engine VM; real property writes, LocalPlayer and character movement verified live
- engine RE notes live under docs/ (paths are placeholders)

## Layout

- `module/` injected DLL
- `iso/` isolated Luau VM
- `workbench/` CLI
- `scripts/` lab/test helpers

## Build

MSBuild x64 Release for the module, cargo build --release for workbench. No Roblox assets or binaries are included.

## Scope

Research and personal tooling. Not affiliated with Roblox Corporation. Use only on accounts and games you own.
