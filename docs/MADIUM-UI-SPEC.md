# Madium UI spec: native Win32 + ImGui build target

Scope: replicate the Madium desktop executor look in a native external app. No web view, no HTML,
no JS. All values are CSS px at 96 DPI; multiply by the window DPI scale before drawing.

Source priority used for this spec:

1. `docs/UI-REFERENCE.md` - recovered from the archived front end (live DOM, component templates,
   Tailwind bundle). Primary. Line cites below point into it.
2. `docs/UI-PLAN.md` - the ImGui mapping derived from the same evidence.
3. `%LOCALAPPDATA%\Madium\Config\settings.json` - installed v2.6.0 defaults, used only for behaviour
   and keybind names.
4. Third-party public pages, used only for reference images and cross-checks. Marketing copy,
   marked unverified.

Nothing from `<archive>` was executed. No asset, font or image was copied into the repo.

## 1. Window and shell

| Property | Value | Source |
|---|---|---|
| Default size | 1180 x 720 | UI-REFERENCE 51-58, UI-PLAN 154 |
| Minimum size | 800 x 500 | same |
| Frame | borderless, custom title bar, 1 px extended frame for DWM shadow, CS_DROPSHADOW | UI-REFERENCE 58-61 |
| Outer radius | 8 px window, 14 px maximum for any in-app card | UI-REFERENCE 250-266 |
| Base fill | `#0D0D0D`, no gradient in the default theme | UI-REFERENCE 998, 1055 |

Vertical stack, top to bottom. Every band is fixed height and `shrink-0`:

| Band | Height | Notes |
|---|---:|---|
| Title bar | 36 | 60 px logo cell, centred 12 px / 500 muted label, three 44 px caption buttons |
| Tab strip | 36 | 12 px labels, 2 px white underline on active, trailing 28 px "+" |
| Toolbar | 44 | 28 px icon buttons, 1 x 16 px dividers, 12 px horizontal padding |
| Work area | flex | rail 60 + sidebar 200 + editor stage |
| Console | flex | 3 px drag handle + 36 px header + body, expandable |
| Status bar | 22 | 11 px muted, 1 px top border, 12 px horizontal padding |

Horizontal columns: activity rail 60 (fixed), explorer 200 default (resizable 160..360, 4 px grab
handle), editor stage flex, optional right panel 300 with a scrim.

## 2. Palette (default theme, "Madium Classic")

There is no accent hue. Accent is white. Any blue in the chrome is a bug (UI-REFERENCE 180-182,
1055).

| Token | Hex | Use |
|---|---|---|
| outer | `#080808` | behind the frame |
| bg-base | `#0D0D0D` | window, rail, sidebar, title bar, tab strip, toolbar, console, status bar |
| bg-elevated | `#141414` | cards, inputs, search field, badges, filter pill, popovers |
| bg-active | `#1C1C1C` | hover and selected rows, active tab fill, repeat badge |
| border / line | `#1C1C1C` | 1 px separators (use inset rings, not solid grey) |
| border-subtle | `#141414` | hairlines inside panels |
| text primary | `#F5F5F7` | body, active labels |
| text secondary | `#B8B8BE` | section headers, idle labels |
| text muted | `#6E6E76` | captions, timestamps, status bar, eyebrows |
| accent | `#FFFFFF` | focus ring, active tab underline, Run fill, text selection |
| accent-fg | `#0D0D0D` | text on the Run button |
| danger | `#F27575` | error rows, soft background `#F2757524` |
| warning | `#F5B85D` | warn rows, soft `#F5B85D24` |
| success | `#6EE7A0` | success rows, soft `#6EE7A024` |
| info | `#8AB4F8` | info rows, soft `#8AB4F824` |
| close hover | `#E5484D` | close caption button only |
| overlays | white 3.5% hover, 6% active, 9% soft accent, 16% accent border, 3-4% hairlines | UI-REFERENCE 218-237 |

Editor (Monaco theme, reproduce in the text widget):

| Role | Hex |
|---|---|
| background | `#121212` (UI-REFERENCE 484, UI-PLAN 5.5) |
| foreground | `#F5F5F7` |
| line highlight | text at 4.5% |
| selection | white at 22% |
| line numbers | `#6E6E76`, active `#B8B8BE` |
| keyword | `#569CD6` |
| string | `#CE9178` |
| number | `#B5CEA8` |
| comment | `#6A9955` |
| function | `#DCDCAA` |
| variable | `#9CDCFE` |

Only five surfaces exist: `#080808`, `#0D0D0D`, `#121212`, `#141414`, `#1C1C1C`.
Only three text values exist. Selection, focus and the active tab underline are white.

## 3. Typography

| Role | Font | Size | Weight |
|---|---|---|---|
| UI body, buttons, list labels | Inter | 12.5-13 | 400-500 |
| Tab labels, toolbar labels, explorer rows, console body | Inter (console: JetBrains Mono) | 12 | 500 |
| Section headers, card titles | Inter | 12.5-14 | 600 |
| Explorer title | Inter | 17 | 700, tracking -0.02em |
| Status bar, timestamps, kbd hints | Inter / mono for timestamps | 11 | 400 |
| Eyebrow labels, CONSOLE title, badges | Inter | 10.5 | 600, uppercase, tracking +0.1em |
| Welcome H1 | Inter | 32 | 600, tracking -0.02em |
| Editor, console rows, paths | JetBrains Mono | 12 | 400, line height 1.65 |

Both fonts are SIL OFL: embed static TTFs in the binary. Never let ImGui's default bitmap font
reach the screen (UI-PLAN 254-259, UI-REFERENCE 1047).

## 4. The four pages

Rail order, top to bottom: Editor, Hub, Versions, Accounts; Settings, Discord, YouTube pinned to
the bottom. Items are 50 px tall, 19 px icons (18 for utilities), 60 px column, no text labels.
Active: 100% opacity, 2 x 24 px white bar on the left edge. Idle: 55%, hover 100% with a 2 x 16 px
bar at 40% (UI-REFERENCE 541-580).

1. **Editor** (default). Sidebar Explorer: 32 px header ("Explorer" 17 px bold + 24 px new-script
   button), 34 px search field radius 10, sections Library / Scripts / Workspace / Auto Execute at
   30 px rows, 30 px file rows with 8 px radius and 16 px indent, empty state "No scripts yet".
   Right of the sidebar: tab strip, 44 px toolbar (open, save, divider, find, clear, spacer,
   console toggle, clients, status chip, Launch, Run), then the editor stage. With no file open,
   the welcome layer covers it: max 900 px wide, 48 px logo, "Welcome to Madium" 32 px, subtitle
   14 px muted, key card radius 10, three cards radius 14 ("New script", "Script Hub", "Launch
   Roblox"), quick actions with mono kbd hints, footer "If you paid for this software, you have
   been scammed." (UI-REFERENCE 635-672).
2. **Hub**. Grid of script cards: elevated fill, radius 14, 1 px inset ring, badge top-left,
   hover lifts the card 2 px, patched cards at 75% opacity and grayscale. Badges are 20 px tall,
   radius 6, 10 px / 600 text: Featured, Key, Verified, Patched with the colours in
   UI-REFERENCE 829-842.
3. **Versions**. Header segmented control (Versions / Launchers) at 28 px with radius 6, actions
   Refresh and Kill Roblox, rows with label, source badges, Install/Installed state and a trash
   affordance. Uninstall opens a 380 px confirm sheet, 14 px title, 13 px body, 32 px buttons
   (UI-REFERENCE 674-681).
4. **Accounts**. Rail page added in the newest build; no markup detail recovered. Model it as a
   list of account rows in the same 30 px row style with an Add Account button in the header.
   Marked inferred (UI-REFERENCE 558-559, 1081).

Settings is an overlay, not a fifth rail page. Installed v2.6.0 exposes tabs General, Client,
Decompiler, Editor, Appearance, Custom CSS, MCP, Keybinds, System, Help (9 in the older build,
12 in the newest, per UI-REFERENCE 1078-1080). Visible options include auto execute, always on
top, console auto open and max lines, FPS unlock and cap (default 240), startup action, panel
alignment, RakNet toggle, client redirect output, internal UI, anti AFK, purchase prompts, editor
font family and size, minimap, ligatures, confirm close, luau LSP, motion preset and speed, and
per-action keybinds (settings.json, read-only).

## 5. Behaviour

- **Execute**: the Run button in the toolbar (28 px tall, white fill, dark label, 10 px radius,
  the only filled control in the chrome) and F5. The button disables at 40% without a connected
  client and carries a client status chip to its left ("No client", "1 client", "1 connected").
  A loading indicator existed and was removed in 2.9.8, so do not add a spinner over Run.
- **Hotkeys** (defaults): F5 execute, Ctrl+S save, Ctrl+O open, Ctrl+P quick open, Ctrl+W close
  tab, Ctrl+Tab next tab, Ctrl+B toggle rail, Ctrl+Shift+E toggle explorer, Ctrl+backtick toggle
  console, Ctrl+L clear console, Ctrl+, settings, Ctrl+Shift+P command palette, Ctrl+Shift+1/2/3
  pages, Ctrl+Shift+R launch, Enter to insert, F5 to run. Full list in UI-PLAN 438-460 and the
  installed settings keybind block.
- **Tabs**: 36 px, 12 px labels, close button hidden until hover or active and never on Home,
  2 px white underline on the active tab, no rounded top corners and no background block.
- **Script list**: sections collapse with an animated height (grid-rows 0fr to 1fr, 180 ms), not
  display none. Library section seeds Infinite Yield, Dex Explorer, SimpleSpy, Hydroxide.
- **Console**: 3 px drag handle, 36 px header (CONSOLE eyebrow, search pill, filter chips All /
  Log / Info / Warnings / Errors, copy, save, clear, timestamps, auto-scroll), mono 12 px body at
  1.65 line height, rows are timestamp + optional level chip + message + repeat count + copy on
  hover. Identical consecutive lines collapse into one row with a count badge. Empty state: "No
  console output yet". Layout options left, center, right, justify; content max width
  min(760 px, 72%).
- **Feedback**: toasts bottom-right, 16 px inset, 8 px gap, 10 px radius, 180-400 px wide, 13 px
  title, 11 px message clamped to 2 lines, 2 px progress bar, max 3 visible, timers pause on
  hover (UI-REFERENCE 730-768).
- **Motion**: 180 ms base, 126 ms fast, 252 ms slow, easing cubic-bezier(0.16, 1, 0.3, 1). Overlay
  enter is opacity 0 to 1 plus 8 px lift; overlay exit uses scale 0.97 and 12 px down.

## 6. Five rules an ImGui implementation must follow

1. **Replace ImGui's look, do not theme it.** Push a token struct and call
   `ImGui::PushStyleVar` for every rounding, padding, border and spacing value, or build widgets
   from `InvisibleButton` + draw list. Default FrameRounding, WindowBorderSize and the
   Windows-blue accents are all wrong. Nothing may render in the default font.
2. **Snap to the fixed band heights.** 36 / 36 / 44 / 22 with 12 px horizontal padding in every
   bar, 8 px grid for spacing, rail 60, rail item 50, sidebar 200, sidebar row 30. At the 800x500
   minimum nothing may overlap. Scale the whole stack by DPI, not per-widget.
3. **Draw flat fills with inset rings, not bordered boxes.** Panels are solid `#0D0D0D` or
   `#141414`; separators are 1 px `#1C1C1C` or white 4% hairlines; the window frame is one
   1 px inset ring at 6% white plus one outer shadow. Never stack multiple shadows per panel.
4. **Keep the accent white and rare.** White only for focus ring, active tab underline, Run fill
   and text selection; close hover is `#E5484D`; status colours only inside the console and
   badges. If a control needs an accent hue to read, the hierarchy is wrong.
5. **Controls are 28 px and transitions are short.** Every chrome control is 28-32 px tall (icon
   buttons 28 square, caption buttons 44 x 36, radius 4 for icon buttons, 6 for small buttons and
   segmented controls, 8 rows, 10 search and cards). Hover and colour changes run 120-140 ms,
   section collapse and page transitions 180 ms. Cache formatted console rows and fonts; allocate
   nothing per frame beyond the draw list.

## 7. Evidence index

| Claim | Source |
|---|---|
| Window geometry, borderless DWM setup | UI-REFERENCE 49-97 (from Program.cs 1180x720, 800x500, DWM 19/20/33, margins 1) |
| Shell band heights 36/36/44/22, rail 60, console 3+36 | UI-REFERENCE 69-97, 604-686 |
| Default theme hex values, white accent | UI-REFERENCE 125-182 (runtime theme object, resolved CSS vars) |
| Status colours and overlay alphas | UI-REFERENCE 200-237 (design-system block at CSS offset 89314) |
| Radius and spacing scales | UI-REFERENCE 244-294 |
| Type scale and weights | UI-REFERENCE 296-361 (class census + named tokens) |
| Rail item order and states | UI-REFERENCE 541-580 (array `me` in nodes/2.F5MeU5Sj.js) |
| Explorer, tabs, toolbar, welcome, versions, status bar | UI-REFERENCE 582-686 |
| Console anatomy and levels | UI-REFERENCE 769-814 |
| Toasts, dialogs, badges, scrollbars | UI-REFERENCE 716-854 |
| Behaviour, keybind list, ImGui acceptance list | UI-PLAN 438-503 |
| Installed settings names and keybinds | `%LOCALAPPDATA%\Madium\Config\settings.json` (read-only, v2.6.0) |
| Run loading indicator removed, version 2.9.8 changelog | scriptblox.com/executor/madium (third-party, unverified) |

Inferred, not extracted: the Accounts page layout (no markup recovered), the exact hover tint of
caption buttons beyond white 8%, and the settings tab count for the current build.

## 8. Reference images (public URLs, not downloaded)

Third-party, unverified as current-build screenshots. Do not copy them into the repo; use them
only to sanity check proportions.

1. https://scriptblox.com/executor/madium - status page for Madium with version, sUNC score and
   changelog entries that mention UI changes.
2. https://voxlis.net/roblox/windows/madium/performance - status and feature summary.
3. https://entredosmons.es/wp-content/pgs/madium_4.html - review claiming the theme list
   (Midnight, Crimson, Ocean, Forest, Violet, Rose); marketing copy, treat as unverified.
4. https://www.ongdeuskadi.org/wp-content/pgs/articles.php?safest-roblox-executor-pc.html -
   review describing the editor, script hub, auto attach and themes.
5. https://www.snapchat.com/@rbxrebel/spotlight/W7_EDlXWTBiXAEEniNoMPwAAYcmhyYmVleWZsAZ5_xE8pAZ5_xCBRAAAAAQ
   - short video that shows the Madium editor window on screen.

Local, read-only, not copied: theme preview art and brand marks live under
`<archive>/games/roblox/2622__newest madium ui no key system/Madium UI/themes/` and
`.../logo.svg`. The 1080x1080 `ui/image.png` in the 2596 build is a promo card, not an app
screenshot. There is no genuine running screenshot of the desktop app in the archive.
