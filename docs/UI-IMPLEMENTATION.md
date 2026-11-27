# UI implementation: Madium shell

Status: implemented, compiles and links in Release x64. Runtime verification in an
injected client is still outstanding because the client was already running with the
previous module build loaded and was not restarted or started by this task.

There is no docs/UI-PLAN.md in the tree, so this follows a sane Madium-like layout:
rounded dark translucent window, left icon rail, custom title bar, Lua editor,
Run/Clear toolbar, console panel and a slim status line.

## Files

New:

- module/Renderer/ui/madium_shell.hpp - public entry points and the force_enabled switch.
- module/Renderer/ui/madium_shell.cpp - the whole shell: flag, hotkey poller, layout,
  editor, console, tabs, animation and status logic.

Wiring (minimal, existing behaviour untouched while the flag is off):

- module/Renderer/ui/ui.cpp
  - includes madium_shell.hpp
  - c_ui::initialize() calls madium::initialize()
  - c_ui::draw() returns into madium::draw() when the flag is enabled
  - c_ui::draw_overlay() skips the legacy watermark when the flag is enabled
- module/Module.vcxproj - adds madium_shell.cpp and madium_shell.hpp to the file lists.

No changes to task_scheduler.cpp, scripts, the injector or the graphics hook.

## Feature flag

The shell is off by default. It is enabled per process by either:

1. A file named ui.txt next to Lunar-Module.dll (same folder the existing
   minimode.txt / noexec.txt flags use). Empty file or contents starting with any
   character other than 0, n, N, f, F enable the shell. Contents starting with one of
   those characters keep it disabled.
2. module::core::graphics::ui::madium::force_enabled = true before the first frame
   (for debugger or future config wiring).

The flag is read once, on the first madium::initialize() call, and cached. Drop the
file before injecting; adding it later needs a reinject.

When the flag is off, c_ui::draw() takes the original Lunar path byte for byte and the
new code only costs a file-existence check at startup.

## Hotkeys

- INSERT: handled by the existing graphics.cpp WndProc, which already toggles
  c_graphics::show_ui. With the flag on, that toggle now shows the shell.
- RightCtrl: handled by a 16 ms polling thread inside madium_shell.cpp
  (GetAsyncKeyState). It opens the shell only when the foreground window belongs to the
  Roblox process, and it fades the shell out when it is already visible. No WndProc
  changes were needed, so the write scope stayed inside module/Renderer/ui.

The title bar also has minimise and close buttons; both fade out and clear show_ui when
the animation finishes. Dragging the title bar moves the overlay window; ImGui's normal
border drag resizes it.

## Layout

- Title bar: rounded logo tile with an "M", "Madium", version v1.0.0, window buttons.
- Left rail: Executor, Scripts, Settings, Console, each with a vector-drawn icon (no
  icon font dependency) and an accent marker for the active tab.
- Executor: toolbar with script name, LUA badge, Clear and Execute; a TextEditor with
  the Lua language definition and a matching dark palette; console panel with count,
  Clear, Copy and collapse; status line reads attached / waiting, queue depth, last
  action and FPS.
- Scripts: six bundled snippets with Open (loads the editor) and Run (queues at once).
- Settings: accent colour, animations, auto-scroll, console open/closed, reset window
  position, session details and the flag path.
- Console: full-height log with filter, Clear, Copy all and auto-scroll.

Every custom pixel is scaled by c_graphics::dpi_scale. Colours are drawn with alpha
multiplication so the opening and closing fades apply to the hand-drawn pieces too.

## Execution path

Execute, Run and the snippet buttons push the source into
Shared::ExecutionRequests under Shared::ExecutionRequestsMutex, which is the same queue
task_scheduler.cpp consumes. The shell never calls Lua directly and never blocks on the
engine.

## Build

The project file was built with the installed VS 2022 Build Tools, toolset v143, Release
x64, Windows SDK 10.0.26100.0. Because the default OutDir is module\build, the build is
pointed at module\build125 with OutDir and IntDir overrides.

Reproducible command (also saved as module/build125/build-ui.bat):

    call "...\VC\Auxiliary\Build\vcvars64.bat"
    MSBuild.exe module\Module.vcxproj /nologo /m /p:Configuration=Release /p:Platform=x64 ^
      /p:PlatformToolset=v143 /p:WindowsTargetPlatformVersion=10.0.26100.0 ^
      /p:OutDir=<repo>\module\build125\ /p:IntDir=<repo>\module\build125\obj\ /v:minimal

Result: module/build125/Lunar-Module.dll, plus PDB. Lunar-Module.dll contains the shell
markers ("Madium", "##madium_shell"), and the object files are current.

One caveat from this session: a running RobloxPlayerBeta process (PID 52724, started
outside this task) had module/build125/Lunar-Module.dll loaded, so the final link to that
exact file name failed with LNK1104 while the client held it. The same source was linked
successfully as module/build125/Lunar-Module-next.dll, and the primary link succeeds as
soon as that client exits. Re-running build-ui.bat then replaces Lunar-Module.dll in a
few seconds because the objects are current.

## Headless smoke test

out/ui-harness contains a standalone console harness that links Dear ImGui (null
backend), TextEditor, ui_settings.cpp and madium_shell.cpp and drives the shell without
Roblox, a window or a GPU. It checks that every frame submits geometry, that clicking the
sidebar switches to each tab, and that the close animation ends with show_ui false.

    out\ui-harness\build-harness.bat
    out\ui-harness\ui-harness.exe tabs
    out\ui-harness\ui-harness.exe close

Observed results:

    frame=9  active_tab=scripts  OK
    frame=15 active_tab=settings OK
    frame=21 active_tab=console  OK
    frame=27 active_tab=executor OK
    frame=35 active_tab=console  OK
    tabs:  40/40 frames with geometry, 0 failures
    close: show_ui=0 after the fade

This covers Begin/End balance, child window IDs, tab dispatch, custom draw lists and the
fade logic. It does not cover DX11 upload, Roblox input routing or the real mouse cursor.

## What remains

- Runtime pass in an injected client: pixels, cursor, DPI scaling on non-100% displays,
  fullscreen versus windowed, and game input suppression while typing in the editor.
- Window position, size, active tab and console state are not persisted. ui_settings.cpp
  still only stores the legacy settings.
- The console splitter is fixed at 124 px scaled; it is not draggable.
- Scripts are an in-code list, not a workspace folder scan.
- The RightCtrl poller is a detached thread that lives until process exit; it is not
  joined on unload. Fine for the normal DLL-until-exit model, not for hot reinjection.
- The status line's "attached" state is a null check on Shared::ExploitThread, not a full
  engine handshake, and "queue" is the pending request count.
- The settings "keybind" entry still only changes the legacy ui_keybind. The shell always
  uses INSERT, RightCtrl or its own title bar buttons.
- INSERT toggling off is instant; only the close buttons and RightCtrl fade out.
- The flag is not hot-reloaded, and there is no in-game switch to fall back to the Lunar
  window once the shell is active.
