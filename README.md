# Lunar Executor

From-scratch Roblox executor research: injected module, vendored Luau compiler, engine bytecode loader, execution in the live client Lua VM, local CLI over TCP 127.0.0.1.

## Status

- injected module + local CLI work
- scripts execute in the engine VM; real property writes, LocalPlayer and character movement verified live
- engine RE notes under docs/ (paths sanitized to placeholders)

## Branches

- 0.1.0alpha: development only
- 0.1.0beta: in-house testing builds
- 0.1.0stable: public product releases

The in-game overlay is experimental and slated for removal from the product; the product UI is the external launcher. Branch and release rules: docs/BRANCHES.md and docs/RELEASE-POLICY.md.

## Layout

- module/ injected DLL
- iso/ isolated Luau VM
- workbench/ Rust CLI
- launcher/ external product UI
- scripts/ helpers

## Scope

Research and personal tooling. No Roblox assets or binaries included. Not affiliated with Roblox Corporation. Use only on accounts and games you own.
