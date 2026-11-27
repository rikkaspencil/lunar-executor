# Engine bridge: WebSocket and Drawing

Status: built and compiling. Live behaviour in the client is documented as verification
steps, not as a claim, because this task was not allowed to start or kill Roblox.

## 1. What is in this delivery

| File | Role |
| --- | --- |
| `module/RBX/EngineBridge/BridgeSurface.hpp` | Public entry points: `RegisterWSBridge`, `RegisterDrawingBridge`, and the `EngineBridge` render/teardown helpers. |
| `module/RBX/EngineBridge/BridgeSupport.hpp` | Stack and value helpers on top of `rbxbridge` (push nil/number/bool/string, `GetFieldAny` for userdata, protected calls). |
| `module/RBX/EngineBridge/BridgeSupport.cpp` | Implementation of those helpers. |
| `module/RBX/EngineBridge/WebSocketBridge.cpp` | WinHTTP WebSocket implementation, socket registry, event queue, pump, Lua surface. |
| `module/RBX/EngineBridge/DrawingBridge.cpp` | `Drawing.new` object tables, metatable, property store, registry, removal. |
| `module/RBX/EngineBridge/DrawingStore.hpp` | Snapshot struct shared with the renderer. |
| `module/RBX/EngineBridge/DrawingRender.cpp` | Real ImGui drawing for the objects. Only runs when a host calls it. |
| `module/RBX/EngineBridge/EngineBridge.vcxproj` | Static library project for the files above plus `BridgeCore.cpp`. |
| `module/RBX/EngineBridge/build.ps1` | MSBuild wrapper with its own OutDir/IntDir (`module/build_agentC`). |
| `module/RBX/EngineBridge/bridge_smoke.lua` | Live smoke script: property surface plus a real echo WebSocket round trip. |

The primitive layer already present in the same directory (`EngineBridge.hpp`,
`BridgeCore.cpp`, `Register.cpp`, `SignalBridge.cpp`, `FireBridge.cpp`) is used as-is.
`BridgeCore.cpp` provides the offset-based stack, table and call primitives; the WebSocket
and Drawing bridges add no second copy of the RVA table.

`task_scheduler.cpp` was not touched. No archived module source was modified.

## 2. Registration contract

```c++
extern "C" void RegisterWSBridge(lua_State* L);
extern "C" void RegisterDrawingBridge(lua_State* L);
```

Both functions:

- tear down state that belonged to the previous registration (sockets, drawing objects),
- register their private table through the engine `luaL_register` at RVA `0x255FF60`,
- return with the Lua stack exactly as they found it,
- are safe to call on every fresh `lua_State`.

Everything that touches the engine stack uses the documented layout: `lua_State` base at
`0x78`, top at `0x80`; `TValue` value at `0x00`, extra at `0x08`, tag at `0x0C`; `TString`
length at `0x14`, bytes at `0x18`. Argument reads and pushes go through the engine entries
`luaO_pushvfstring` (`0x2584460`), `lua_pushinteger` (`0x254CBA0`), `luaV_gettable`
(`0x256CF00`) and `luaD_call` (`0x254D090`), all reached through `rbxbridge::GetRuntime()`.
Callbacks are never invoked with a bare `luaD_call`: every dispatch goes through the engine
global `pcall`, so a user callback that errors is caught by the VM instead of unwinding
through this module.

## 3. WebSocket bridge

### 3.1 How a connection is made

1. `WebSocket.connect(url)` validates `ws://` / `wss://` and parses host, port and path.
2. A socket record is added to the static registry and a worker thread starts the WinHTTP
   handshake: `WinHttpOpen`, `WinHttpConnect`, `WinHttpOpenRequest`,
   `WinHttpSetOption(WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET)`, `WinHttpSendRequest`,
   `WinHttpReceiveResponse`, `WinHttpWebSocketCompleteUpgrade`.
3. On success the socket state becomes `open`, an open event is queued, messages queued
   while connecting are flushed, and a reader thread starts `WinHttpWebSocketReceive`.
4. On failure the state becomes `failed` and an error event carries the failing step and
   the WinHTTP status code, for example `the websocket handshake failed at step 5 (12002)`.
5. Fragmented frames are reassembled before an event is queued. Text is sent as UTF-8,
   anything else as a binary frame, decided by validating the payload.

### 3.2 Lua surface

```lua
local ws = WebSocket.connect("wss://ws.postman-echo.com/raw")
ws.OnOpen:Connect(function() ws:Send("hello") end)
ws.OnMessage:Connect(function(message) print(message) end)
ws.OnClose:Connect(function() print("closed") end)
ws.OnError:Connect(function(reason) print("error", reason) end)
```

- `Send(message)` returns `true`, or `false` plus a reason. It never raises.
- `Close()` sends a close frame and makes sure a close event is delivered even when the
  peer ignores the frame (forced handle close after 1.5 s).
- `OnOpen`, `OnMessage`, `OnClose` and `OnError` each expose `Connect(callback)`, which
  returns the subscription index. `Disconnect` is not implemented yet.
- `ReadyState` is refreshed on every dispatched event: `connecting`, `open`, `closing`,
  `closed`, `failed`.
- Private helpers: `__ebws_pump(maxEvents)`, `__ebws.state(id)`, `__ebws.info()`,
  `__ebws.open/send/close` for hosts that want the raw layer.

### 3.3 What is real

- The TCP/TLS upgrade and the WebSocket framing are WinHTTP, not a mock.
- Sending, receiving, fragmentation, close frames and partial writes are handled.
- Events are dispatched on the Lua thread, from a pump, never from a reader thread.
- A static registry keeps sockets alive and lets `info()` report live counts.

### 3.4 What is partial or missing

- The pump has to run. `RegisterWSBridge` schedules a Lua driver with
  `task_scheduler::RequestExecution` (the same service the existing environment uses),
  and the driver spawns a `task` loop that calls `__ebws_pump(64)` every 50 ms. If the
  scheduler is not available, define `EB_WS_NO_SCHEDULER` and drive `__ebws_pump` from
  your own loop. Without either, events queue up and never fire.
- Close codes and reasons are not surfaced; `OnClose` receives no arguments.
- No ping/pong API (WinHTTP has no public ping send). Control frames are handled by WinHTTP.
- No custom headers parameter on `connect` yet.
- Events are stored in a loop table, so `pairs(ws)` shows `_id`, `Url`, `ReadyState` and the
  event tables, not a hidden userdata.
- Callbacks must not yield across the C boundary. Use `task.spawn` inside the callback.
- A quiet server keeps a receive thread parked (receive timeout is effectively infinite).
  This is the same trade the existing `libs/websocket` implementation makes; it is the
  reason `Close()` force-closes handles after a grace period.

## 4. Drawing bridge

### 4.1 Object model

`Drawing.new(type)` returns a real Lua table with a metatable. The state lives in C, keyed
by an `_id` field that stays a raw field on the table. `Type` is a raw read-only field.
Supported types: `Line`, `Square`, `Circle`, `Triangle`, `Quad`, `Text`.

Property reads and writes go through `__index` and `__newindex` closures registered from the
private table `__ebdraw`, so the cheap properties are real state rather than a table of
copies. `Color` and `Position` / `Size` round trip through the engine `Color3.new` and
`Vector2.new` when those globals exist, and fall back to plain `{R,G,B}` / `{X,Y}` tables.

### 4.2 Backed properties

| Property | Type | Notes |
| --- | --- | --- |
| `Visible` | boolean | Default `false`, matching the module drawing library. |
| `Transparency` | number 0..1 | Clamped. `1` is opaque. |
| `Color` | Color3 | `R`, `G`, `B` are clamped to 0..1. |
| `Position` | Vector2 | `From` is an alias. Line start, square top left, circle center, text origin. |
| `Size` | Vector2 | `To` is an alias. Square width/height, circle radius in `X`, text size in `Y`. |
| `Text` | string | Text objects only; ignored by other types. |
| `Font` | integer | Overlay font index, clamped by the renderer. |
| `Thickness` | number | Outline width for line, square, circle, triangle, quad. |
| `Filled` | boolean | Square, circle, triangle and quad. |
| `ZIndex` | integer | Sort key for the renderer. |
| `PointB`, `PointC`, `PointD` | Vector2 | Triangle and quad vertices. |
| `Remove()` / `Destroy()` | function | Drops the object and clears its registry entry. |

### 4.3 Honest gaps

- `Drawing.new("Image")` returns `nil` and a message instead of pretending to support a
  texture pipeline.
- Any other property name is accepted and stored raw on the object so reads are honest
  about what was stored, but it is not rendered. `Outline`, `OutlineColor`, `Center`,
  `Rounding`, `Rotation` and `ImageData` fall into this bucket.
- `Drawing.getobjects()` returns the live tables. There is no `isrenderobj`, no
  `promote`, no `Clear`-on-new-game wiring beyond the bridge registration.
- `Drawing.clear()` drops every object and recreates the registry.

### 4.4 Rendering status

`DrawingRender.cpp` contains real `ImDrawList` drawing for every backed type, including
filled variants and font selection. It does nothing on its own: a host has to call

```c++
EngineBridge::RenderDrawing(ImGui::GetBackgroundDrawList());
```

inside the overlay present hook, after `ImGui::NewFrame()` and before `ImGui::Render()`.
The obvious place in this repository is `module/Renderer/graphics.cpp`, in
`c_graphics::hk_present`. That file was not modified here (the archive is read-only for
this task), so the render path is wired but unverified: objects are created and hold real
state, and pixels appear only after that call is added.

## 5. Build

Own OutDir/IntDir under `module/build_agentC`:

```
powershell -NoProfile -ExecutionPolicy Bypass -File module\RBX\EngineBridge\build.ps1 -Configuration Release
```

Equivalent direct command:

```
msbuild module\RBX\EngineBridge\EngineBridge.vcxproj /p:Configuration=Release /p:Platform=x64 ^
  "/p:OutDir=<repo>\module\build_agentC\" "/p:IntDir=<repo>\module\build_agentC\obj\" /m
```

Result: `module/build_agentC/EngineBridge.lib`. The project compiles `BridgeCore.cpp` plus
the five bridge files. Other files that appeared in the same folder from parallel work
(for example `GCBridgeRuntime.cpp`) are deliberately not part of this project.

`task_scheduler::RequestExecution(std::string)` stays unresolved at library level on
purpose; the module provides it at final link. Build with `/DEB_WS_NO_SCHEDULER` to remove
that external entirely.

## 6. Live verification

Preconditions: the module is injected into a running client and the host has called
`RegisterWSBridge(L)` and `RegisterDrawingBridge(L)` on the state it wants to expose, next
to the existing `RegisterSignalsBridge(L)` call.

1. Confirm the surface from the F9 console:

   ```lua
   print(type(WebSocket), type(WebSocket and WebSocket.connect))
   print(type(Drawing), type(Drawing and Drawing.new))
   print(type(__ebws_pump), __ebws and __ebws.info())
   ```

   Expected: `table function`, `table function`, `function` and a line like
   `websocket bridge: sockets=0 opened=0 fired=0 errors=0 pumps=N`. A rising `pumps`
   counter is the proof that the driver is running.

2. Run the smoke script through the CLI:

   ```
   executor-workbench exec module/RBX/EngineBridge/bridge_smoke.lua
   ```

   Expected console lines: `[bridge] square: Drawing.Square true 1`, the colour triple,
   object counts `1` then `0`, `[bridge] open`, `[bridge] send: true`,
   `[bridge] message: hello from the engine bridge`, `[bridge] closed`, and a final
   `info` line with `opened=1 fired=4` or higher.

3. If the environment already installed its own `WebSocket` or `Drawing`, the bridge
   installs under `EngineBridgeWebSocket` / `EngineBridgeDrawing` and the smoke script
   prefers those. Check `EngineBridge::WebSocketBridgeInstalled()` in the host log to
   know which table the bridge owns.

4. Rendering: add the `RenderDrawing` call in `graphics.cpp`, rebuild, restart the client,
   then create a filled square with `Visible = true`. It must appear on screen. Without
   that call, nothing is expected to draw and this document says so.

### Failure modes

| Symptom | Meaning |
| --- | --- |
| `WebSocket.connect` returns `nil` and "registry is missing" | `RegisterWSBridge` was not called on this state. |
| `OnOpen` never fires and `info()` shows `sockets=1` | The pump driver is not running; check `pumps`. |
| `OnError` says "handshake failed at step 3" | The request could not be upgraded; check TLS/proxy. |
| `OnError` says "handshake failed at step 5 (12002)" | The host accepted TCP and never answered the upgrade. |
| `Drawing.new` returns `nil` | `RegisterDrawingBridge` was not called, or the type is `Image`. |
| Properties read back as `nil` | The object was removed; `Remove()` drops the C record. |

## 7. Integration checklist

0. The bridge is a static library, not part of `Module.vcxproj` yet: the archive was
   read-only for this task. Add the five sources (or `EngineBridge.lib`) to the module
   project and link `winhttp.lib` when wiring it in.
1. Call `RegisterWSBridge(L)` and `RegisterDrawingBridge(L)` once per state, next to
   `RegisterSignalsBridge(L)`. They resolve their entries from the client image, so they
   only work inside the injected client process, never in an offline host.
2. Optionally add `EngineBridge::RenderDrawing(ImGui::GetBackgroundDrawList());` to the
   overlay present hook to make drawing objects visible.
3. Keep the pump driver enabled, or call `__ebws_pump()` from an existing task loop.
4. Do not register the same state twice in a row without wanting the teardown: both
   functions drop the previous sockets and drawing objects first.

## 8. Known remaining work

- `Disconnect` for event subscriptions and a `Wait` variant.
- Close code and reason plumbed into `OnClose`.
- Custom request headers and a ping helper.
- `Drawing` property enumeration (`pairs`) currently exposes raw fields only.
- An offline harness test: the bridge needs a live engine state because `rbxbridge` resolves
  its entries from the client image, so unit tests cannot run without the client.
