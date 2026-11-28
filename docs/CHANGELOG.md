# Changelog

## v0.15.0

### Added
- external desktop launcher (launcher/) with Madium-style shell, editor, script list, console tail and settings
- TCP execution path speaking the workbench framing to 127.0.0.1:1212
- hidden attach/launch through scripts/lab.ps1
- Madium UI specification recovered from the leaked frontend (docs/MADIUM-UI-SPEC.md)

### Changed
- the UI target is the external launcher; the in-game overlay is experimental


## v0.14.1

### Added
- shell window geometry and active tab persistence
- console history navigation with Up/Down and draft restore
- Scripts tab modification times and an Autoexec toggle that queues once per injection
- Console height and Font size sliders in Settings


## v0.14.0

### Added
- Scripts tab lists real .lua files from the workspace scripts folder and loads them into the editor
- Settings tab toggles: Confirm before Run, Auto-clear console, Show FPS in status bar (persisted)
- Confirm before Run modal with origin, size and first-line preview; Escape cancels
- Console filter counter and no-match state

### Changed
- Scripts tab rescans only on tab entry and Refresh, so it stays frame-cheap


## v0.5.0

Added
- Madium-style UI visible in the live client: title bar, activity rail, Monaco-style editor, console panel and status bar
- real overlay renderer: process-wide DXGI swapchain discovery and flip-model back buffer refresh
- UI flag gating through ui.txt next to the module, with Inter and JetBrains Mono font loading
- screenshot evidence committed under docs/evidence

Changed
- UI palette and geometry aligned with the extracted Madium reference tokens

Fixed
- overlay drew into a stale back buffer under flip-model presentation
- stale engine render offsets no longer block the renderer

## v0.4.0

Added
- engine signal bridge: getconnections, getconnection, firesignal, fireclickdetector, fireproximityprompt, firetouchinterest, getcallbackvalue
- WebSocket bridge with real WinHTTP upgrade, Send, Close, OnOpen, OnMessage, OnClose, OnError
- Drawing bridge with Line, Square, Circle, Triangle, Quad, Text and a real ImGui render pass
- GC and debug bridge: getgc, getreg, getupvalues, getupvalue, setupvalue, getconstants, getconstant, setconstant, filtergc
- Madium-style UI shell behind ui.txt, Inter and JetBrains Mono font loading, window geometry from the extracted reference
- progress roadmap, eUNC history log and raw evidence files

Changed
- capability resolver override and thread security hook now live in the engine VM path
- HttpService client gate enabled through the real +0xA8 flag
- UI palette corrected to the extracted Madium tokens

Fixed
- engine string arguments read from the inline TString buffer
- native loadstring no longer shadowed by the C loader
- SetProtoConstant signature mismatch blocking the GC bridge link

## v0.3.0

Added
- engine environment C bridge (identity, http, filesystem, base64, clipboard, closures)
- real eUNC runs recorded in docs/eunc/history.jsonl
- UI plan and asset reference docs

## v0.2.0

Added
- Infinite Yield runs in the engine VM with 464 commands and its GUI badge rendered

## v0.1.0

Added
- sanitized public repository, module and CLI snapshot
