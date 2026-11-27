# UI implementation: Madium shell

Status: implemented, compiled and linked into module/build125/Lunar-Module.dll with MSBuild
v143 Release x64. Verified headless with a null-backend harness. A visual pass inside an
injected client is still outstanding; the client was restarted with this DLL by another
session at 23:35, but this task did not start it and did not look at its screen.

Reference: docs/UI-PLAN.md (appeared after this work started) and docs/UI-REFERENCE.md.
The shell now follows UI-PLAN sections 3 and 4 for geometry and colour. Section 6 (fonts)
and the explorer, tab strip, welcome page, toasts and command palette are not part of this
first pass; see the delta list at the end.

## Files

New:

- module/Renderer/ui/madium_shell.hpp - public entry points and the force_enabled switch.
- module/Renderer/ui/madium_shell.cpp - the whole shell: flag, hotkey poller, frame,
  rail, editor, console, tabs, animation and status logic.

Wiring (existing behaviour is untouched while the flag is off):

- module/Renderer/ui/ui.cpp
  - includes madium_shell.hpp
  - c_ui::initialize() calls madium::initialize()
  - c_ui::draw() returns into madium::draw() when the flag is enabled
  - c_ui::draw_overlay() skips the legacy watermark when the flag is enabled
- module/Module.vcxproj - adds madium_shell.cpp and madium_shell.hpp to the file lists.

No changes to task_scheduler.cpp, scripts, the injector or the graphics hook.

## Feature flag

The shell is off by default. It is enabled per process by either:

1. A file named ui.txt next to Lunar-Module.dll, the same folder the existing
   minimode.txt / noexec.txt flags use. An empty file, or contents starting with any
   character other than 0, n, N, f, F, enables the shell. Contents starting with one of
   those characters keep it disabled.
2. module::core::graphics::ui::madium::force_enabled = true before the first frame.

The flag is read once, on the first madium::initialize() call, and cached. Drop the file
before injecting; adding it later needs a reinject.

With the flag off, c_ui::draw() takes the original Lunar path and the new code costs one
file-existence check at startup.

## Hotkeys and input

- INSERT: handled by the existing graphics.cpp WndProc, which already toggles
  c_graphics::show_ui. With the flag on, that toggle now shows the shell.
- RightCtrl: handled by a 16 ms polling thread inside madium_shell.cpp
  (GetAsyncKeyState). It opens the shell only when the foreground window belongs to the
  Roblox process, and it fades the shell out when it is already visible. No WndProc
  change was needed, so the write scope stayed inside module/Renderer/ui.
- Caption buttons: minimise hides the overlay, maximise fills the display and restores
  the previous rectangle, close fades out and clears show_ui.
- Dragging the title bar moves the overlay. ImGui's normal border drag resizes it.
- All mouse input goes through ImGui while the shell is open; graphics.cpp keeps its
  existing swallow list, unchanged.

## Layout and tokens

Implemented from UI-PLAN section 3:

- Window: 1180x720 default, 800x500 minimum, clamped to the display, radius 8,
  1 px inset ring at 6 percent white, soft outer shadow rings.
- Title bar: 36 px, 60 px logo cell with a 20 px white mark, centred muted label with the
  version, three 44 px caption buttons, close hover #E5484D.
- Activity rail: 60 px wide, four 50 px items (Executor, Scripts, Settings, Console) with
  vector-drawn 18 px icons and labels, active 2x24 px white bar, idle items at 55 percent.
  Labels are drawn at 0.82 window font scale because the module still ships only the
  built-in 13 px atlas.
- Executor page: 44 px toolbar with a 1 px divider, script name plus LUA badge, Clear and
  a white Run button with a play glyph, TextEditor with the Monaco "Madium" palette
  (background #121212, keyword #569CD6, string #CE9178, number #B5CEA8, comment #6A9955,
  line numbers #7C7C7C), 36 px console header with CONSOLE, count badge, Copy, Clear and
  collapse, then the log body.
- Status bar: 22 px, 1 px top border, connection dot (success or warning), queue depth,
  last action, hotkey hint, version and FPS.
- Scripts page: six bundled snippets with Open and Run. Settings: legacy accent, animations,
  auto scroll, console open, reset layout, session block. Console page: filter, Clear,
  Copy all, full-height log.

Colours follow UI-PLAN 4.1: bg-base #0D0D0D window (at 0.96 alpha so the game shows
through, the task asked for a translucent background), elevated #141414, active #1C1C1C,
border #1C1C1C, text #F5F5F7, secondary #B8B8BE, muted #6E6E76, success #6EE7A0,
warning #F5B85D, danger #F27575. The shell accent is pure white and is used only for the
active rail bar, the Run fill and text selection. The legacy Lunar window keeps the user
accent from ui_settings; the settings picker is labelled "Legacy accent".

All custom pixels scale by c_graphics::dpi_scale. Hand-drawn colours multiply by the fade
value so the open and close animations apply to every piece, including draw-list text.

## Execution path

Run and the snippet rows push the source into Shared::ExecutionRequests under
Shared::ExecutionRequestsMutex, which is the queue task_scheduler.cpp consumes. The shell
never calls Lua directly and never blocks on the engine.

## Build

Toolset v143, Release x64, Windows SDK 10.0.26100.0, OutDir and IntDir pointed at
module/build125. Reproducible command, also saved as module/build125/build-ui.bat:

    call "...\VC\Auxiliary\Build\vcvars64.bat"
    MSBuild.exe module\Module.vcxproj /nologo /m /p:Configuration=Release /p:Platform=x64 ^
      /p:PlatformToolset=v143 /p:WindowsTargetPlatformVersion=10.0.26100.0 ^
      /p:OutDir=<repo>\module\build125\ /p:IntDir=<repo>\module\build125\obj\ /v:minimal

Result: module/build125/Lunar-Module.dll plus PDB, linked at 23:35 with the shell symbols
(Madium, ##madium_shell, ui.txt, the settings text) present in the image.

A RobloxPlayerBeta process started by another session held the DLL during one link attempt
(LNK1104). The source was linked as Lunar-Module-next.dll to prove it, and the primary link
succeeded after that client was closed. Both build-ui.bat and the module project are green;
the final DLL is the plan-aligned build.

## Headless smoke test

out/ui-harness contains a console harness that links Dear ImGui (null backend), TextEditor,
ui_settings.cpp and madium_shell.cpp and drives the shell without Roblox, a window or a GPU.

    out\ui-harness\build-harness.bat
    out\ui-harness\ui-harness.exe tabs
    out\ui-harness\ui-harness.exe close

Observed:

    frame=9  active_tab=scripts  OK
    frame=15 active_tab=settings OK
    frame=21 active_tab=console  OK
    frame=27 active_tab=executor OK
    frame=35 active_tab=console  OK
    tabs:  40/40 frames with geometry, 0 failures
    close: show_ui=0 after the fade

This covers Begin/End balance, child window IDs, rail hit testing, page dispatch, custom
draw lists, the text editor render and the fade logic. It does not cover DX11 upload,
Roblox input routing or the real cursor.

## Deltas from docs/UI-PLAN.md

- Fonts (S2) are not done. The plan's Inter and JetBrains Mono atlases need TTFs that are
  not in this tree; the shell uses the built-in 13 px bitmap font, so the 10.5 to 15 px type
  scale is approximated with window font scale and fixed metrics. No archive font was copied.
- No explorer column, tab strip, welcome page, hub, versions or clients pages. The four
  labelled rail tabs from the task take the rail's place; the explorer column (200 px,
  sections, file rows) is not implemented.
- No toast layer, command palette, context menus, tooltips beyond caption buttons, or
  settings persistence for shell state.
- Console rows use log_mgr colours only: no timestamps, severity, repeat badges or per-row
  copy. The filter and auto-scroll exist.
- The plan's window is fully solid; this build keeps 0.96 alpha so the game shows through,
  as the task asked for a translucent shell.
- ui_instruction_t windows and the Lua UI path are unchanged.

## What remains

- Visual pass in an injected client: pixels, cursor, DPI at 125 and 150 percent, fullscreen
  and windowed, and typing while the game is running.
- Window position, size, active tab and console height are not persisted.
- The console splitter is fixed at 148 px scaled and is not draggable.
- Scripts are an in-code list, not a workspace folder scan.
- The RightCtrl poller is a detached thread that lives until process exit and is not joined
  on unload. Fine for the DLL-until-exit model, not for hot reinjection.
- "connected" is a null check on Shared::ExploitThread, not a full engine handshake.
- INSERT toggling off is instant; only the caption close and RightCtrl fade out.
- The flag is not hot-reloaded and there is no in-game switch back to the Lunar window.
