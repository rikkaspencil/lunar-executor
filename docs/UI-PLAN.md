# UI plan: Madium-style shell for the executor module

Status: research and plan only. No renderer code was changed, nothing was built, nothing from
the archive was executed, and no archive file or asset was copied into this repo. This is the
only file written.

Scope: make the injected module's menu look and behave like the Madium frontend, implemented
natively on the ImGui renderer that already exists in `module/Renderer`.

## 0. Bottom line

Madium's UI is a web app: a SvelteKit SPA rendered by WebView2 or Tauri, styled with Tailwind 4
and Monaco. There is no ImGui source to port and no C++ layout code to lift. What is available,
and what this plan uses, is the design system: a complete token set (colours, radii, spacing,
type scale, motion), exact pixel metrics for every shell region, and the component markup for
each control, all recovered from the shipped CSS and a live DOM dump.

Implementation route: keep ImGui, add a small design-system layer plus a hand-built shell
(tokens and fonts first, then shell, then pages), and replace the current "Lunar" window body.
Do not embed a browser. Do not draw the shell with engine primitives.

The largest visual gap today is the font: `graphics.cpp` builds a font atlas without ever adding a
font, so the menu renders in ImGui's default bitmap font at 13 px. Madium renders Inter for UI
and JetBrains Mono for code and console, from 10.5 to 32 px with specific weights. Nothing else
will look right until that is fixed.

## 1. Reference material (paths only, nothing copied)

All paths are relative to the archive root
`<home>/Documents/<harness>/<workspace>/<archive>/games/roblox`.

| Path | What it is | Value |
|---|---|---|
| `2622__newest madium ui no key system/Madium UI/` | Frontend dist for the Tauri build, licence checks neutered. `README.md` says it was decompressed (brotli) back to plain files, standard Vite minification, no obfuscation. | Primary source: tokens, markup, keybinds |
| `.../Madium UI/index.html` | 1.5 KB shell, `#0D0D0D` background, preloads `_app/` | Confirms base canvas colour |
| `.../_app/immutable/assets/0.BVkVNNqm.css` | 143 KB. Tailwind 4 output plus a hand-written token block near char 88000: `--md-ink-*`, `--lin-*`, radii, type scale, shadows, easings | Palette and metric source of truth |
| `.../assets/legacy.BmBonhBe.css` | 148 KB. Monaco core, codicon font, caption-button glyphs | Title bar glyph geometry, scrollbar rules |
| `.../_app/immutable/chunks/CfS2bpar.js` | 4.0 MB shared bundle. Theme registry `kr(name,type,palette)`, 40+ default keybinds, toast store | Editor themes, syntax colours, key map, toast timings |
| `.../nodes/2.F5MeU5Sj.js` | 310 KB main page bundle. Template strings for rail, explorer, tabs, toolbar, console, palette, settings rows | Exact class lists, i.e. exact metrics |
| `2596__Maduim/madium/Program.cs` | 28 KB WinForms + WebView2 rehost of the same dist (a dump harness). Window setup, DWM calls, sizing | Window geometry, borderless behaviour, min size |
| `2596__Maduim/madium/Build_Output/rendered_dom.html` | 198 KB DOM dump after render, with the live theme applied inline on the html element | Best single reference: real element tree, real colours |
| `2596__Maduim/madium/ui_formatted/` | Beautified copies of the same chunks | Readable where minification hides a rule |
| `2596__Maduim/madium/ui/logo.svg`, `favicon.png`, `themes/*.png` | Brand and theme preview art | Shape reference for our own mark; not for copying |
| `2583__madium api/Bin/Madium-Module.dll`, `QuorumAPI.dll`, `Tutorial.txt` | Binary module build and docs | Feature naming only. Not decompiled |
| `2573__internal executor/YuB_X_J2_/` | YuB-X C++ internal with its own menu and font headers (`synapse_fonts.h`, `roboto.h`) | Comparison only: what native executor UIs normally do, not Madium design |
| `2868__Madium's Latest UI/` | Empty in this copy | Nothing extractable |
| `1600__madium inj override/` | PE section dump (`.text`, `.rdata`, ...) | Not UI |

Two builds are present and they differ slightly. The 2596 dump applies a theme whose accent is
pure white on `#0D0D0D`; the 2622 dist ships CSS defaults with the same shell surfaces and an
accent derived from text-primary. The palette in section 4 is the 2596 live set, cross-checked
against the 2622 `--md-ink-*` block; they agree on every surface value.

## 2. What the current renderer is

Files, all first-party:

    module/Renderer/Renderer.hpp        23 lines   shim, Renderer::AddConsoleLog -> log_mgr
    module/Renderer/graphics.h          59 lines   c_graphics: swapchain, device, hooks, dpi
    module/Renderer/graphics.cpp       216 lines   hook install, ImGui init, present, wndproc
    module/Renderer/ui/ui.h             93 lines   ui_instruction_t queue, c_ui class
    module/Renderer/ui/ui.cpp          735 lines   the whole menu: window, tabs, editor, output
    module/Renderer/ui/ui_settings.h    41 lines   accent, toggles, keybind list
    module/Renderer/ui/ui_settings.cpp 262 lines   style + palette + JSON persistence

### 2.1 How rendering is hooked

`graphics.cpp:20-96`, `initialize()`:

1. Spins until `Offsets::Scheduler::TaskScheduler` resolves and the JobStart/JobEnd range is
   populated (`:24-32`).
2. Walks the range in `0x10` steps, reads a job name at `job + 0x18`, matches the literal
   `RenderJob` (`:38-52`).
3. RenderJob -> RenderView -> Roblox device -> `IDXGISwapChain*` (`:56-62`).
4. Copies 18 vtable slots into a static shadow table, replaces slot 8 (Present) and slot 13
   (ResizeBuffers), then repoints the swapchain vtable at the shadow (`:74-91`). The real
   vtable is left untouched, which is the safer pattern and worth keeping.
5. Subclasses the game window with `SetWindowLongPtrW(GWLP_WNDPROC)` (`:92-93`).

`hk_present` (`:147-178`): one-time `initialize_imgui()` via `std::call_once`, recreates the RTV
if it was lost, then per frame: `ImGui_ImplDX11_NewFrame`, `ImGui_ImplWin32_NewFrame`,
`ImGui::NewFrame`, `draw_overlay()` always, `draw()` when `show_ui`, `RenderNotifications`,
`ImGui::Render`, bind RTV, `RenderDrawData`, original Present.

`hk_wndproc` (`:186-216`): Insert, End, F2 or the configured key toggles `show_ui`;
`WM_DPICHANGED` updates `dpi_scale`; ImGui receives the message only while the menu is open;
when open, a fixed list of input messages (mouse, keys, char, IME, clipboard) is swallowed so
the game does not also see it.

### 2.2 What exists for drawing

- ImGui core, docking enabled, no ini file, DPI from `GetDeviceCaps(LOGPIXELSX)`.
- `ImFontConfig cfg; cfg.SizePixels = 13 * dpi_scale;` then `io.Fonts->Build()` with no
  `AddFontFromFileTTF` and no `AddFontDefault` call (`graphics.cpp:128-134`). The default
  bitmap font is what the menu uses today.
- Addons present: `imgui_notify.h` (toasts) and `TextEditor.h/.cpp` (code editor, with a
  `PaletteIndex` enum: Default, Keyword, Number, String, CharLiteral, Punctuation,
  Preprocessor, Identifier, KnownIdentifier, PreprocIdentifier, Comment, MultiLineComment,
  Background, Cursor, Selection, ErrorMarker, Breakpoint, LineNumber, CurrentLineFill,
  CurrentLineFillInactive, CurrentLineEdge).
- `IconsFontAwesome6.h` is vendored but no TTF ships anywhere under `module/`, so icon glyphs
  are not usable as-is. There is no image decoder and no PNG or SVG loader in the first-party
  tree, so bitmaps would have to be embedded as raw RGBA.
- `log_mgr` (`module/managers/logging/logging.h`): `LogEntry{content, color, visible}`, capped
  at 5000 with a 1000-entry trim, `for_each` under a mutex. Enough for a console feed, missing
  time, severity, repeat count and source line.

### 2.3 What the current menu looks like

`ui.cpp:568-735`: one window titled "Lunar", 640x430 first use, 340x250 minimum, fade-in on
open, tab bar with Execution / Scripts / Output / Settings. Execution holds a `TextEditor` plus
Execute / Clear / Clipboard. Output is a child window over `log_mgr` with a filter box. Settings
is three cards (Appearance, Behaviour, Session) built from hand-rolled `section_header` and
`begin_card` helpers (`:156-194`). `draw_window_chrome` (`:207-228`) paints two background-drawlist
rings for depth. `draw_watermark` (`:230-256`) draws a centred pill with FPS. `draw_lua_ui`
(`:384-435`) turns the `ui_queue` instruction stream into extra windows for scripts
(`ui.h:19-58`, 17 instruction types).

Style (`ui_settings.cpp:150-261`): rounding 8 / 6 / 5 / 6 / 6, body text #EBEDF2, window bg
#0F1011 at 99 percent, frames #1E1F22, accent only on checkmark, slider, selection and resize
grip. It is a competent generic dark theme with nothing in common with Madium except "dark and
quiet".

## 3. Madium shell: layout

Measured from the DOM dump and the class lists. Values are CSS px at 96 DPI; multiply by
`dpi_scale` when drawing.

    +------------------------------------------------------------------+
    | [logo 20]          instance name 12px muted      [-][o][x] 44px  |  36 titlebar
    +------+-----------------------------------------------------------+
    |  R   | Explorer 17px bold          [+]            | Home  x  [+]|  36 tabs
    |  A   +---------------------------------------------+-------------+
    |  I   | [ search files...        ] 34px             | open save | 44 toolbar
    |  L   |                                             | find clr  |
    | 60   | v Library            30px row                |           |
    |      |    Infinite Yield    30px row               |  editor   |
    | 50px |    Dex Explorer                             |  stage    |
    | rows |    SimpleSpy                                |           |
    |      |    Hydroxide                                |           |
    |      | > Scripts            [refresh]              |           |
    |      | > Workspace          [refresh]              |           |
    |      | > Auto Execute       [refresh]              |           |
    |      |                                             +-----------+
    |      |                                             | CONSOLE   | 36 header
    |  S   |                                             | filter    |
    |  D   |                                             | log lines | 12 / 1.65
    |  Y   |                                             |           |
    +------+---------------------------------------------+-----------+
    | status text                                             22px     |
    +------------------------------------------------------------------+
      60        200 default, resizable 160..360

Window: 1180x720 default, minimum 800x500, borderless, dark-mode DWM attribute, rounded corners
(DWMWCP_ROUND), 1 px extended frame, drop shadow. `Program.cs` sets exactly this:
`Width=1180; Height=720; MinimumSize=800x500; FormBorderStyle=None; BackColor=#0D0D0D`,
`DwmSetWindowAttribute(hwnd, 20 and 19, dark)`, `33 = DWMWCP_ROUND`,
`DwmExtendFrameIntoClientArea(1,1,1,1)`, `CS_DROPSHADOW`.

Left column is a 60 px activity rail: Editor, Hub, Versions at the top; Settings, Discord,
YouTube pinned to the bottom. Each item is 50 px tall, icon only. The active item gets a 2 px
left bar 24 px tall (rounded on the right) plus full-opacity text; idle items sit at 55 percent
opacity and go to 100 on hover. Hover also previews a 2 px bar at 40 percent, 16 px tall.

Second column is the explorer: 200 px live, 210 px in the token set, drag handle 4 px at its
right edge, header row 32 px with a 17 px bold title and a 24 px square "new script" button,
then a 34 px search field (radius 10, `#141414`). Sections are a 30 px row with a 12.5 px
semibold label, collapsing with a grid-rows 0fr to 1fr transition at 180 ms. Entries are 30 px
rows, 12 px medium, 8 px radius, 16 px indent, hover `#1C1C1C` at 40 percent, selected
`#1C1C1C` at 70 percent.

Editor column: 36 px tab strip with a 2 px active underline across the full tab width, 12 px
label, 8 px gap, close button 16 px on hover, trailing "+" button 28 px. Then a 44 px toolbar of
28 px icon buttons, 1 px by 16 px separators, a "No client" pill (6 px dot at 50 percent plus a
12 px label), a Launch button (28 px, 6 px radius, 1 px inset ring), and the primary Run button
(28 px, 6 px radius, background text-primary, label in bg-base, 12 px medium, 14 px icon, 8 and
10 px padding, disabled at 50 percent).

Console: 3 px drag handle on top; 36 px header with the word CONSOLE in 10.5 px semibold
uppercase, 0.1em tracking, muted; a 24 px filter pill; icon buttons for copy, save, clear,
timestamps and auto-scroll; body is mono 12 px at 1.65 line height with 8 and 12 px padding. Each
row is a timestamp (muted at 60 percent, tabular) plus an optional repeat badge (10.5 px, pill,
`#1C1C1C`) plus a message with inline line-number references plus a copy button that appears
on row hover.

Status bar: 22 px, 11 px text, muted, 1 px top border.

## 4. Tokens

### 4.1 Surfaces and text (shell)

From the live html style in the DOM dump, matching `--md-ink-*` in the 2622 CSS.

| Token | Hex | Use |
|---|---|---|
| outer | `#080808` | outside the frame, behind everything |
| bg-base | `#0D0D0D` | window, rail, sidebar, titlebar, tab strip, toolbar, console, status bar |
| bg-elevated | `#141414` | cards, inputs, search field, popovers, badges, filter pill |
| bg-active | `#1C1C1C` | hover and selected rows, active tab fill, repeat badge |
| bg-frame | `#111111` | titlebar variant used when the shell has a background image |
| border | `#1C1C1C` | 1 px dividers: tab strip, toolbars, console header, rail, sidebar |
| border-subtle | `#141414` | inner section dividers |
| border-strong | `#2A2A2F` | focused inputs, popover edges only |
| text-primary | `#F5F5F7` | headings, active labels, primary button fill |
| text-secondary | `#B8B8BE` | most labels, tab labels, console message text |
| text-muted | `#6E6E76` | hints, timestamps, empty states, inactive rail icons |
| accent | `#FFFFFF` | focus ring, active underline, primary fill, selection |
| accent-fg | `#0D0D0D` | text on accent |
| success | `#6EE7A0` | connected state, success toast |
| warning | `#F5B85D` | attach warnings |
| danger | `#F27575` | errors; close button hover is `#E5484D` |
| info | `#8AB4F8` | informational toast |

Alpha overlays, straight from the CSS: hover `#FFFFFF09`, active `#FFFFFF0F`, menu
`#FFFFFF0D`, hairline `#FFFFFF08`, subtle border `#FFFFFF0B`, ring line `#FFFFFF12`, ring
strong `#FFFFFF1F`, accent-soft `#FFFFFF17` (live build uses `rgba(255,255,255,0.12)`),
accent-border `#FFFFFF29` (live: `rgba(255,255,255,0.18)`).

Rule observed everywhere: accent is pure white and is used for exactly four things - focus ring,
active tab underline, primary Run fill, text selection. Everything else is neutral grey. Do not
tint surfaces with the accent.

### 4.2 Editor palette (Monaco theme "Madium")

The editor is the one region with its own palette, registered at bundle level (the `Ofe` object
in the theme table, applied through `kr("Madium","dark",...)`):

| Token | Hex |
|---|---|
| background and view | `#121212` |
| surface | `#121212` |
| elevated | `#1A1A1A` |
| active | `#232323` |
| foreground | `#F2F2F2` |
| secondary | `#BDBDBD` |
| muted (line numbers) | `#7C7C7C` |
| keyword | `#569CD6` |
| string | `#CE9178` |
| number | `#B5CEA8` |
| comment | `#6A9955` |
| function | `#DCDCAA` |
| variable | `#9CDCFE` |

Derived rules from `kr()`: line highlight = text at 4.5 percent, selection = accent at 22
percent, cursor = accent, indent guide = text at 8 percent (active 16), scrollbar slider = text
at 6 percent (hover 10, active 14), minimap background = view, minimap slider = text at 6
percent, overview ruler background and border fully transparent, error decoration = accent at 50
percent, warning = number colour at 40 percent.

Mismatch to preserve while porting: the shell accent is white, the editor theme accent is
`#E6E6E6`, and the applied editor background is `#121212`, not `#0D0D0D`. The editor reads as a
slightly lighter slab inside the darker shell, and that is a visible part of the look.

### 4.3 Typography

`--font-sans: "Inter"`, `--font-mono: "JetBrains Mono"`, both pulled by an
`@import url(https://fonts.googleapis.com/css2?family=Inter...&family=JetBrains+Mono...)` inside
the CSS. Nothing is self-hosted in the dist, so an offline copy falls back to system fonts. For
our module this must become embedded static TTFs (both are SIL OFL).

Sizes in use: 10.5 caption and micro uppercase labels, 11 status bar and timestamps, 11.5 filter
inputs, 12 tab labels, list rows, toolbar buttons, console body, 12.5 search and descriptions, 13
body and menu rows, 13.5 settings rows, 14 card titles, 15 section titles, 17 explorer title, 21
page title, 32 welcome heading. Weights: 400 regular, 500 medium (most labels), 600 semibold
(titles), 700 bold (explorer title only). Tracking: -0.02em on large titles, -0.01em body, 0 on
small text, +0.08 to +0.1em on uppercase labels.

### 4.4 Geometry and motion

| Token | Value |
|---|---|
| radius | 4 filter pill, 5 tooltip, 6 small button and menu row, 8 row and palette and toast, 10 search and key badge, 14 card, 18 panel, 22 large panel, full for dots, thumbs, badges |
| spacing | 4, 8, 12, 16, 20, 24, 32, 40 |
| shell heights | titlebar 36, tab strip 36, toolbar 44, console header 36, console handle 3, status bar 22, rail 60 wide, rail item 50, sidebar row 30, sidebar section 30, search 34 |
| shadow-low | `0 1px 2px rgba(0,0,0,0.30)` |
| shadow-medium | `0 6px 22px rgba(0,0,0,0.45), 0 1px 2px rgba(0,0,0,0.35)` |
| shadow-high | `0 18px 48px rgba(0,0,0,0.55), 0 2px 4px rgba(0,0,0,0.40)` |
| palette shadow | `0 16px 48px rgba(0,0,0,0.45)` |
| motion | dur 180 ms, fast 126 ms, slow 252 ms |
| easing | `cubic-bezier(0.16, 1, 0.3, 1)` out, `cubic-bezier(0.2, 0.8, 0.2, 1)` standard |
| view enter | opacity 0 to 1, translateY 8 px to 0, 180 ms |
| scrollbar | 6 px track transparent, thumb text-primary at 10 percent (hover 20), full radius; tab scrollbar 5 px at 15 percent |
| frame ring | `inset 0 0 0 1px` text-primary at 6 percent |
| tooltip | bg text-primary, fg bg-base, 11 px, weight 500, padding 4 and 8, radius 5, max width min(280, vw-16), shadow `0 4px 14px rgba(0,0,0,0.40)`, 120 ms fade |

## 5. Component inventory

Source column: E means the number or rule is extracted from the leaked CSS or markup, D means I
chose it to fit ImGui. Measured in logical px at 96 DPI.

| # | Component | Spec | Source |
|---|---|---|---|
| 1 | Window frame | 1 px inset ring at 6 percent white, radius 8, shadow-high, 1 px outer border at 4 percent | E |
| 2 | Titlebar | 36 px, bg-base, 1 px bottom border; logo cell 60 px with a 20 px mark; centre label 12 px medium muted, pointer-transparent; caption buttons 44 px wide, full height, 140 ms colour transition, hover `rgba(255,255,255,0.08)`, close hover `#E5484D` with a white glyph | E |
| 3 | Caption glyphs | hand-drawn, 10x10 box, 1 px strokes: minimize is one horizontal line at 50 percent, maximize is a 1 px rectangle, restore is two 8x8 rectangles offset, close is two 12x1 diagonals at plus and minus 45 degrees | E |
| 4 | Activity rail | 60 px wide, 1 px right border, items 50 px tall, icon 18 px, active 2x24 px left bar, idle 55 percent opacity | E |
| 5 | Explorer header | 32 px row, 17 px bold title at -0.02em, 24 px square icon button at right | E |
| 6 | Search field | 34 px, radius 10, bg-elevated, 12.5 px text, 12 px left padding, 8 px icon gap, focus-within lifts fill to bg-active at 70 percent | E |
| 7 | Section header | 30 px row, radius 8, 12.5 px semibold secondary, caret 14 px, hover lifts label to primary, trailing 22 px refresh button revealed on section hover | E |
| 8 | File row | 30 px, radius 8, 12 px medium, 16 px indent, hover bg-active at 40 percent, selected bg-active at 70 percent with primary text | E |
| 9 | Editor tab | 36 px, 12 px label, 8 px gap, 12 px horizontal padding, active has primary text plus a 2 px bottom bar, inactive muted, close 16 px on hover | E |
| 10 | Toolbar button | 28 px box, 7 px radius, muted icon, hover primary, disabled 40 percent | E |
| 11 | Status pill | 28 px tall, 6 px dot at 50 percent, 12 px medium secondary | E |
| 12 | Primary button (Run) | 28 px tall, 6 px radius, bg text-primary, fg bg-base, 12 px medium, 14 px icon, 8 and 10 px padding, hover brightness 95 percent, active 90 percent, disabled 50 percent | E |
| 13 | Secondary button (Launch) | 28 px tall, 6 px radius, transparent, 1 px inset ring at border colour, 12 px medium secondary | E |
| 14 | Toggle switch | 36x20 px track, full radius, off `#232323` with a 1 px border, on text-primary fill; 16 px knob, 2 px inset, 126 ms slide, 2 px focus ring at 60 percent accent | D |
| 15 | Slider | 4 px track `#232323`, filled portion text-primary at 90 percent, 12 px grab, full radius, value right-aligned in mono 11 px muted | D |
| 16 | Text input | 32 px, radius 6, bg-elevated, 1 px inset ring at border, 2 px focus ring accent, 12.5 px text, muted placeholder | E |
| 17 | Dropdown and select | input tokens, 28 px tall, 14 px chevron, menu uses card tokens and shadow-medium | E |
| 18 | Card | radius 14, bg-elevated, 1 px inset ring at line 60 percent, 16 px padding, hover ring accent at 25 percent plus bg-active at 40 percent, decorative glyph 140 px at 4 percent alpha in the bottom-right corner | E |
| 19 | Badge and pill | 10.5 px medium, 6 and 2 px padding, radius 4 or full, bg-elevated, 1 px inset ring | E |
| 20 | Toast | stack bottom-right, max 3, 320 px wide, radius 8, bg-elevated, 1 px inset ring, shadow-medium, 12.5 px title plus 11.5 px message, 3 px progress bar along the bottom that scales X over the duration and pauses on hover; success 4000 ms, info 4500, warning 6000, error 8000, loading no timeout | E for timings, D for box |
| 21 | Tooltip | see 4.4, appears after 400 ms hover, 120 ms fade | E |
| 22 | Context menu | row 28 px, 12 px text, 6 px radius, 10 px icon gap, danger rows in `#F27575`, 1 px separators, 8 px outer padding, shadow-medium, closes on outside click or wheel | E |
| 23 | Command palette | 560 px wide, centred, 40 px from top, radius 8, bg-elevated, shadow `0 16px 48px rgba(0,0,0,0.45)`, 32 px header row, 13 px query input, rows 28 px | E |
| 24 | Console row | 12 px mono at 1.65, timestamp muted at 60 percent and tabular, repeat badge, message secondary with inline 12 px line refs, copy button 15 px on hover | E |
| 25 | Editor | `TextEditor` painted with the 4.2 palette, muted line numbers, current line at 4.5 percent, selection at 22 percent accent, no minimap, no overview ruler, no glyph margin, no indent guides on first pass | E colours, D feature subset |
| 26 | Welcome page | max width 900, padding 48 and 56, 48 px mark, 32 px semibold heading, 14 px muted subtitle, three action cards in one column, two-column section grid at 768 px and up, section heading 11 px uppercase at 0.1em, quick-action rows 13 px with a right-aligned 11 px mono shortcut | E |
| 27 | Empty state | centred, 12 px muted line plus 11 px muted at 60 percent subline | E |
| 28 | Loading veil | full window, radial gradient `#111214` centre to `#070708` at 70 percent, white mark scaled clamp(96, 22vmin, 160), 520 ms fade out | E |
| 29 | Drop indicators | 2 px accent line, radius 1, 12 px inset | D |

## 6. Implementation route

| Option | Verdict |
|---|---|
| A. ImGui plus a design-system layer (custom-drawn widgets on `ImDrawList`, tokens in code) | Chosen. Same hook, same render path, no new dependencies, full pixel control, ships inside the existing DLL. |
| B. Engine-drawn 2D overlay on top of ImGui | Rejected. Loses input handling, text edit, scrolling and theme switching, and fights ImGui for z-order and clipping. |
| C. Embed WebView2 and reuse the leaked HTML | Rejected. Adds a browser runtime to an injected module, breaks the no-binaries-from-the-archive rule for assets, and adds an IPC surface plus a second input path. |
| D. Separate Tauri sidecar process | Rejected. External process, separate window, new attack surface, wrong product shape for an in-game menu. |
| E. Port the Svelte markup to a C++ layout engine | Rejected on cost. |

Consequences of route A, all absorbed by this plan:

- No backdrop blur. Madium applies `backdrop-filter: blur(16px) saturate(1.08)` to floating
  panels only when a background image or ambient mode is on. The default shell has no blur, so
  we substitute solid `#141414` plus a 1 px ring.
- No DOM layout. Every panel is explicit ImGui cursor math plus a row helper
  `(id, height, label, right_widget)`.
- No image pipeline. The mark is drawn as vector paths on the draw list, or shipped as an
  embedded RGBA blob we generate ourselves. Do not embed the leaked `logo.svg`.
- Fonts must be ours. Ship static TTFs from the official Inter and JetBrains Mono releases (SIL
  OFL), built into an atlas at three UI sizes (11, 12.5, 14) plus mono at 12 and 13, all times
  `dpi_scale`.
- Widgets must be custom. Leaving one `ImGuiCol_*` default in place is enough to break the look;
  the acceptance list checks for exactly that.

## 7. Files

All new work stays under `module/Renderer/ui` except the four touch points named at the end.

| File | Purpose |
|---|---|
| `module/Renderer/ui/ui_theme.h/.cpp` | Token struct and palette tables (shell, editor, semantic, overlays), radii, spacing, type sizes, easings. `ui_theme::apply(ImGuiStyle&, float dpi)` replaces the body of `ui_settings::apply_style`. Helpers `col()`, `with_alpha()`, `mix()`. |
| `module/Renderer/ui/ui_fonts.h/.cpp` | Atlas build: UI 11, 12.5, 14; mono 12, 13; DPI aware; per-size `ImFontConfig` (oversample H and V at 2, pixel snap on for small only). Falls back to `AddFontDefault` with one log line if a TTF is missing. Exposes `ui_fonts::ui(size)` and `ui_fonts::mono(size)`. |
| `module/Renderer/ui/ui_widgets.h/.cpp` | Stateless primitives: `text`, `text_clipped`, `icon`, `icon_button`, `button_primary`, `button_secondary`, `button_ghost`, `switch_toggle`, `slider`, `text_input`, `dropdown`, `badge`, `card_begin` and `card_end`, `section_row`, `list_row`, `separator_h`, `pill`, `tooltip`, `scrollbar_custom`. Each takes an `ImVec2` rect and never touches global style vars. |
| `module/Renderer/ui/ui_shell.h/.cpp` | The frame: window setup, resize grip, titlebar and caption buttons, activity rail, explorer sidebar with drag-resize, tab strip, editor toolbar, status bar. Owns `shell_state` (page, active tab, sidebar width, console open and height). |
| `module/Renderer/ui/ui_pages.h/.cpp` | Page bodies: `page_editor` (welcome plus tabs plus stage), `page_hub`, `page_versions` (client and offset status), `page_settings` (rows, not cards), `page_clients`. |
| `module/Renderer/ui/ui_console.h/.cpp` | Console panel: handle drag, header, filter, timestamps, severity colour, repeat grouping, copy and save and clear and auto-scroll, line-reference parsing. Reads `log_mgr`. |
| `module/Renderer/ui/ui_editor.h/.cpp` | Wraps `TextEditor`: multi-tab store (replaces `editor_tabs` in `c_ui`), the 4.2 palette, dirty flag, open and save dialogs, find bar. |
| `module/Renderer/ui/ui_toast.h/.cpp` | Queue (max 3), durations, progress bar, hover pause, helpers for success, info, warning, error, loading. Replaces `ImGui::InsertNotification` and `RenderNotifications`. |
| `module/Renderer/ui/ui_icons.h/.cpp` | Icon set as 16 vector paths on the draw list: editor, hub, versions, settings, discord, youtube, search, plus, refresh, close, chevron, check, copy, trash, folder, play. Avoids shipping an icon font. |
| `module/Renderer/ui/ui.cpp` | Shrinks to a composition root: `initialize()`, `draw()` of about 40 lines (shell begin, page dispatch, console, toasts), `draw_overlay()` kept for the script watermark. The `ui_instruction_t` path and callback helpers stay untouched. |
| `module/Renderer/ui/ui_settings.h/.cpp` | Extended `ui_settings_t`: `theme`, `density`, `sidebar_width`, `console_height`, `console_timestamps`, `ui_scale`. JSON keys keep their old names so an existing `LunarUISettings.json` still loads. |

Touch points outside the folder, each one small:

| File | Change |
|---|---|
| `module/Renderer/graphics.cpp:128-140` | Replace the empty font config block with `ui_fonts::build(io.Fonts, dpi_scale)` before `io.Fonts->Build()`; call `ui_theme::apply(style, dpi_scale)`; drop the blanket `ScaleAllSizes`. |
| `module/Renderer/graphics.cpp:166-171` | `draw_overlay()` unchanged; `draw()` now represents the whole shell; `ImGui::RenderNotifications()` becomes `ui::toast::draw()`. |
| `module/Renderer/graphics.cpp:186-216` | Route Ctrl+backtick, Ctrl+B and Ctrl+Shift+1..3; keep the existing swallow list; no other behaviour change. |
| `module/managers/logging/logging.h` | Add `uint64_t seq`, `double time`, `uint8_t level` to `LogEntry` (defaults keep existing call sites compiling). |
| `module/Module.vcxproj` and `.filters` | Add the 11 new .cpp files, filters folder `Renderer\ui`, and copy the six TTFs to the build output. |

Assets to add (ours, not from the archive): `module/Resources/fonts/` with Inter-Regular,
Inter-Medium, Inter-SemiBold, Inter-Bold, JetBrainsMono-Regular, JetBrainsMono-Medium. About 1.2
MB as-is, or about 300 KB subset to Latin-1. Load from
`Shared::module_folder / "Resources/fonts"` with a fallback to `AddFontDefault` and one
`log_mgr` warning.

## 8. Steps

Each step ships on its own and is testable with the menu open over an empty Baseplate. Order
matters: tokens and fonts first, because every later acceptance is visual.

S1. Theme layer. Add `ui_theme.h/.cpp`, move the palette out of `ui_settings`, add
`ui_theme::apply`, keep `apply_style` as a thin forwarder. Accept: menu looks identical to today
except the new window ring and radius.

S2. Fonts. Add `ui_fonts.h/.cpp`, the six TTFs, the atlas build, the `graphics.cpp` call, then
scale once with `ScaleAllSizes(dpi)` and remove per-widget scaling. Accept: 12.5 px body text
renders as Inter, no bitmap font anywhere, no atlas overflow at 125 and 150 percent DPI.

S3. Widgets. Add `ui_widgets` and `ui_icons` with the 29 inventory items, plus a hidden
`UI_GALLERY` page that draws every control in every state. Screenshot it, compare to the metric
table. Accept: every control passes review at 100 percent DPI and no ImGui default frame appears.

S4. Shell frame. Window 1180x720 with 800x500 minimum, titlebar with caption buttons, rail 60 px,
status bar 22 px, empty content area. Caption buttons: minimize hides the menu, maximize fills the
display, close hides the menu and never unloads. Accept: geometry matches at 100, 125 and 150
percent DPI, titlebar drag moves the window, rail indicator slides.

S5. Explorer. Header, search, section rows, file rows, drag-resize 160..360, hover and selection
states, section collapse at 180 ms. Accept: resize persists, hit testing correct at all edges.

S6. Tabs and toolbar. Tab strip with the 2 px underline, close on hover, plus button, middle-click
close, scroll on overflow; toolbar with four icon groups, the No-client pill, Launch and Run. Wire
Run to `globals.execution_queue` exactly as `execute_script` does today. Accept: F5 runs, Run is
disabled with no active tab, overflow scrolls at 5 px.

S7. Editor. `ui_editor` around `TextEditor`, the 4.2 palette, per-tab scroll and undo, dirty dot
on the tab, welcome page when there are no tabs. Accept: syntax colours match the palette,
switching tabs preserves scroll and undo, welcome page matches the 900 px column.

S8. Console. Replace the Output tab with the docked panel: 3 px handle, header, filter, timestamps,
repeat grouping, severity colours, copy and save and clear, the existing "was at bottom" auto-scroll
rule, Ctrl+backtick toggle, height persistence. Accept: a 5000-line log scrolls at 60 fps, the
filter is live, timestamps toggle without relayout.

S9. Toasts and settings. Replace `imgui_notify` with `ui_toast`; rebuild Settings as
label, description and control rows with switches, an accent picker, a keybind list and a session
block (copy HWID, open logs folder, unload with confirm). Accept: max 3 visible, hover pauses the
timer, an error toast survives menu close.

S10. Pages. Hub (the eight featured scripts from `ui.cpp:32-45`, as rows not a combo), Versions
(client version, offset guard status, module version), Clients (attached pids), Settings. Accept:
page switch animates 8 px over 180 ms, rail state matches the page.

S11. Polish. Window ring, focus rings, card hover lift, tooltips, context menus on file rows,
command palette at Ctrl+Shift+P, the keyboard map from section 9, loading veil on first open (300
ms maximum, skipped on a slow frame). Accept: the checklist in section 10.

S12. Cleanup. Delete `section_header`, `begin_card`, the old watermark pill (keep a minimal
overlay watermark for scripts) and the "Lunar" title strings. Update the renderer line in
`docs/ARCHITECTURE.md`.

## 9. Keyboard map (defaults observed in the bundle)

| Action | Chord |
|---|---|
| Toggle activity bar | Ctrl+B |
| Toggle explorer | Ctrl+Shift+E |
| Toggle console | Ctrl+backtick |
| Clear console | Ctrl+L |
| Copy console | Ctrl+Shift+Alt+C |
| Console auto scroll | Ctrl+Shift+A |
| Execute script | F5 |
| Open editor, hub, versions | Ctrl+Shift+1, 2, 3 |
| Open welcome | Ctrl+Shift+0 |
| Open settings | Ctrl+, |
| Command palette | Ctrl+Shift+P |
| Word wrap | Alt+Z |
| Minimap | Ctrl+Alt+M |
| Launch Roblox | Ctrl+Shift+R |
| Clients | Ctrl+Shift+C |
| Discord, YouTube | Ctrl+Alt+D, Ctrl+Alt+Y |

Our module keeps Insert as the menu toggle and adds Ctrl+backtick, F5, Ctrl+, and
Ctrl+Shift+1..3. The rest is optional.

## 10. Acceptance checklist: "looks like Madium"

Geometry at 100 percent DPI with the menu at 1180x720:

- [ ] Titlebar exactly 36 px, logo cell 60 px, centre label 12 px medium muted, three caption
      buttons at 44 px each.
- [ ] Rail exactly 60 px, items exactly 50 px, active indicator 2x24 px at the left edge.
- [ ] Explorer 200 px default, handle grabs within 4 px, clamps to 160..360.
- [ ] Tab strip 36 px, underline exactly 2 px, tab label 12 px.
- [ ] Toolbar 44 px, icon buttons 28 px.
- [ ] Status bar 22 px, text 11 px.
- [ ] Console header 36 px, handle 3 px, body mono 12 px at 1.65 line height.
- [ ] Minimum window 800x500, shell survives it with the console closed and nothing overlaps.

Colour:

- [ ] Window, rail, sidebar, titlebar, tab strip and toolbar all sample `#0D0D0D`.
- [ ] Cards, inputs, badges and filter pill all sample `#141414`.
- [ ] Hover rows sample `#1C1C1C`, border lines sample `#1C1C1C`.
- [ ] Body text `#F5F5F7`, secondary `#B8B8BE`, muted `#6E6E76`.
- [ ] Accent used only for focus ring, active tab underline, Run fill and text selection.
- [ ] Close button hover is `#E5484D`, not the accent.
- [ ] Editor background `#121212`, visibly lighter than the shell.

Type:

- [ ] Inter renders UI text; JetBrains Mono renders editor, console, timestamps and HWID.
- [ ] Sizes present: 10.5, 11, 11.5, 12, 12.5, 13, 13.5, 14, 15, 17, 21, 32.
- [ ] Uppercase labels carry 0.08 to 0.1em tracking; large titles carry -0.02em.
- [ ] No ImGui default bitmap glyph anywhere.

Behaviour:

- [ ] Open fade is 180 ms and does not re-run every frame.
- [ ] Section collapse animates height, not alpha.
- [ ] Tooltip appears after 400 ms, white background, near-black text, 11 px.
- [ ] Toasts: max 3, bottom-right, 3 px progress bar, timer pauses on hover.
- [ ] Console has filter, timestamps, repeat badge, copy row, clear and auto-scroll.
- [ ] Sidebar width, console height, page and theme persist across sessions.
- [ ] The shell allocates nothing per frame beyond the draw list and no string per row; formatted
      rows are cached and rebuilt only on change.

Hygiene:

- [ ] No file, image, font or string was copied out of the archive. The mark is ours; fonts come
      from official Inter and JetBrains Mono releases.
- [ ] No new dependency under `Dependencies/`, no browser, no HTML, no JS.
- [ ] Hook path unchanged: shadow vtable, RTV recreate, and the input swallow list still exact.

## 11. Risks

- Font licensing and size. Inter and JetBrains Mono are SIL OFL, embedding is allowed, but the
  licence text must travel with the binary. Ship `Resources/fonts/OFL.txt`.
- Atlas cost. Six fonts times DPI can reach 2048x2048 at 150 percent. Subset to Latin-1 plus the
  box-drawing glyphs the console needs, or load mono lazily on first console open.
- Per-frame cost inside `hk_present`. Madium's shell is DOM-composited by a browser; we redraw every
  frame. Cache row formatting, avoid `CalcTextSize` on long lines, draw only visible console rows,
  and never hold the `log_mgr` mutex on the present thread beyond a snapshot copy.
- Input capture. The shell is drawn over a live game. The current swallow list is conservative and
  must stay that way. Ctrl+backtick must not reach the game while the menu is open, and must not be
  eaten while it is closed.
- No blur and no DOM. Some Madium states (theme backgrounds, ambient art, panel texture) cannot be
  reproduced one to one. They are opt-in features of the web build and are out of scope; the
  default theme does not use them.
- Visual drift between the two leaked builds (white accent in 2596, `#E6E6E6` editor accent in the
  theme table). Pick the 2596 live values, keep them in one struct, and never scatter constants.
- Scope creep into the leaked app's other features (accounts, launcher patching, hub providers).
  This plan covers the shell only.
