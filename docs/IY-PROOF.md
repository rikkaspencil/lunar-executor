# Infinite Yield running in the engine VM (2026-11-27)

## Result

Infinite Yield (open-source, 504,844 bytes) was delivered over the local CLI, compiled by our module
(647,921 bytes bytecode in 29 ms), loaded by the engine loader, and executed inside the live client's
Lua VM on an engine scheduled job (task.defer). It completed with no error and created its GUI.

## Evidence (engine console, screenshot attached in Discord)

```
22:27:55 -- MINI_BOOT_OK
22:28:10 -- IY_EXEC true nil
22:29:05 -- IY_STATE table 464 userdata nil
```

- `IY_EXEC true nil`: the whole IY chunk ran under pcall inside a deferred job; no error
- `IY_STATE table 464 userdata nil`: IY's command registry exists (464 commands) and COREGUI is a real
  CoreGui Instance userdata
- the in-game screenshot shows the `Infinite Yield FE v6.4.2` badge rendered in the client

## Why earlier attempts looked silent

IY prints nothing on a successful start, and our engine path runs the chunk through a raw luaD_call
whose return value is void, so both success and a thrown error looked identical in the module log.
The fix was to wrap the chunk in `task.defer(function() local ok, err = pcall(function() <IY> end)
print('IY_EXEC', ok, tostring(err)) end)`: yieldable thread, real error text with line numbers.

## Caveat

CoreGui property access still requires the Plugin capability (resolver chain in the engine), so the
IY window is created but deeper CoreGui->RobloxGui parenting paths can throw when touched. The menu
badge is visible, which is the startup proof; full GUI interaction is the next milestone.

## Reproduce

```
powershell scripts\lab.ps1 -Action probe -Build module\build125 -Flags minimode,thread
executor-workbench exec out\iy-defer.lua
executor-workbench exec out\iy-state2.lua
```