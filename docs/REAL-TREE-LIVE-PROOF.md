# Live real-tree proof (2026-11-27)

Module build113, injected into the patched Fishstrap client (pid 28988), probe ran from the module's
minimal path before any Lua executes. It reads the engine object model directly, no fake tables:

```
[TaskScheduler] realtree: fake=0x20DF0C90CD0 datamodel=0x20DF0C90EC0 class=DataModel
[TaskScheduler] realtree: workspace=0x20DC7BB78D0 class=Workspace name=Workspace children=12
[TaskScheduler] realtree: workspace[0] = 0x20DC6152070 Camera 'Camera'
[TaskScheduler] realtree: workspace[1] = 0x20DB26B54B0 Folder 'spawn'
[TaskScheduler] realtree: workspace[2] = 0x20DB26B5570 Folder 'Folder'
[TaskScheduler] realtree: workspace[3] = 0x20DB26DE600 Part 'Baseplate'
[TaskScheduler] realtree: workspace[4] = 0x20DB0226EE0 Terrain 'Terrain'
[TaskScheduler] realtree: workspace[5] = 0x20DADF631F0 Model '<player>'
[TaskScheduler] realtree: workspace[6] = 0x20DADF63570 Model '<player>'
[TaskScheduler] realtree: workspace[7] = 0x20DADF62770 Model '<player>'
[TaskScheduler] realtree: workspace[8] = 0x20DADF623F0 Model '<player>'
[TaskScheduler] realtree: workspace[9] = 0x20DADF61CF0 Model '<player>'
[TaskScheduler] realtree: services count=378
[TaskScheduler] realtree: service[1] = 0x20DC50999F0 RunService 'Run Service'
[TaskScheduler] realtree: service[2] = 0x20DC860E0D0 GuiService 'GuiService'
[TaskScheduler] realtree: service[9] = 0x20DCC1E7DE0 LogService 'LogService'
[TaskScheduler] realtree: service[11] = 0x20DCC1E82E0 ContentProvider 'ContentProvider'
```

This is the real Baseplate place, the real players in it, and the real service list.

## Offsets that made it work (live-verified, from docs/REAL-OBJECT-BINDING.md)

- Instance+0x18 -> ClassDescriptor, descriptor+0x8 -> class name char*
- Instance+0x68 -> std::string* Name (size at +0x10, capacity at +0x18, SSO inline)
- Instance+0x60 -> Parent
- Instance+0x70 -> pointer to {begin,end} of 16-byte shared_ptr<Instance> children
- DataModel+0x168 -> Workspace
- DataModel+0x98/+0xA0 -> service vector (mixed entries observed; real services appear at several slots)
- engine FindFirstChild RVA 0x1C3C180 (Instance*, StringRef*) -> Instance*

## What this proves and what it does not

Proves: the executor module can walk the real live DataModel and read real instance identity.
Does not prove: script execution in the engine VM, property get/set, mutation. Those are the next
steps (engine exec path report pending; property member-record probe pending).

## Next

1. Use the engine FindFirstChild (0x1C3C180) to resolve Players/Workspace by name instead of slot
   scanning, and read LocalPlayer through the property layer once the member-record probe lands.
2. Execute Luau in the engine VM (engine exec path agent).
3. Bind these real instances into the VM as userdata (our own metatable; engine Push is unusable
   because the engine lua_State layout differs).