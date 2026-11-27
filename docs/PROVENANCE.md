# Provenance and handling

This repository is local-only research material. It is never pushed, published, sold or redistributed.

## Sources

- `module/`: copied read-only from `<archive>/games/roblox/2955__Roblox Module 97_98 sunc/LunarModule/ok/module`. Leaked community executor source. Not licensed for redistribution.
- `tests/sunc/sunc.lua`: copied from `<archive>/games/roblox/3214__sUNC script source`.
- `injector/reference/`: copied from `<archive>/games/roblox/2602__Mist Executor Leak` as an injector reference only.
- `tools/reference/unified_dumper.py`: copied from `<archive>/games/roblox/2959__Unified Engine Offsets Dumper (python)` as a pattern reference only.

## Rules

1. Nothing under `<archive>` is ever executed, loaded, registered or debugged. Only sources are read and copied.
2. Copied code is audited before the first live run. No phone-home, no webhooks, no key systems, no anti-debug against our own tooling.
3. The repo stays on this machine. No remote is configured.
4. Vendor prebuilt libraries are used only to unblock the first build; replace with locally built copies where possible and record SHA-256 in `docs/PROVENANCE.md`.

## Client state

The installed Roblox client is already modified by Madium (its `RobloxPlayerBeta.dll` is an unsigned hyperion-emulator build). This project does not repatch or redistribute it; live tests only inject a module into a running client.
