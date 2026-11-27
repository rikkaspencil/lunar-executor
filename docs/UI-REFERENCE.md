# Madium UI Reference

Extracted visual reference for the Madium executor front end. Every value here was read
out of the archived build. Nothing was executed. Binaries were not copied into the repo.

Source of truth, in priority order:

1. `rendered_dom.html` - a serialized live DOM of the running app. Highest value file
   in the archive for layout numbers, because it is post-render HTML, not a template.
2. The Svelte component templates inside the JS chunks (class strings are verbatim).
3. The compiled Tailwind CSS bundle (scale, tokens, keyframes, component CSS).
4. `index.html` (hardcoded fallback tokens).

Where a number is given in Tailwind units, 1 unit = 0.25rem = 4px. `h-9` = 36px,
`size-7` = 28px, `text-[12.5px]` is literal.

---

## 1. Source folders

Archive root: `<home>\Documents\<harness>\<workspace>\<archive>\games\roblox`

| Path (relative to archive root) | What it is | UI value |
| --- | --- | --- |
| `2622__newest madium ui no key system\Madium UI` | SvelteKit front end for the Tauri build, brotli-decompressed. `_app/`, `themes/`, `launchers/`, `providers/`, `logo.svg`, `serve.py`, README. License gate removed. | Primary. Newest. |
| `2596__Maduim\madium` | Full app: `Program.cs` (WinForms host + WebView2), `Build_Output\Madium.exe`, `Build_Output\rendered_dom.html`, `ui\`, `ui_formatted\` | Primary. Only place with a real rendered DOM and window geometry. |
| `2596__Maduim\madium\ui` | Same front end as 2622, older build, branded `constraintt.ez` | Assets only (`discord.svg`, `youtube.svg`, `favicon.png`, `logo-icon-source.png`) |
| `2596__Maduim\madium\ui_formatted` | Pretty-printed copies of the same files (`discord.svg` 1316 vs 1313 bytes, `rscripts.svg` 28998 vs 28994) | No unique content |
| `2583__madium api` | `QuorumAPI.dll`, `Bin\Madium-Module.dll`, `Bin\Loader.exe`, `Tutorial.txt` | None. Backend injection API, no UI. |
| `2573__internal executor` | `YuB_X_J2_`: internal C++ executor, RakNet, Sol2, ImGui-era assets | None. Unrelated product, no Madium UI. |

Key files, referenced throughout:

```
2622/Madium UI/index.html                                  shell, <title>Madium</title>
2622/Madium UI/_app/immutable/chunks/CfS2bpar.js           4.0 MB, theme registry + palettes + settings schema
2622/Madium UI/_app/immutable/nodes/2.F5MeU5Sj.js          310 KB, every screen template
2622/Madium UI/_app/immutable/nodes/0.Bk-OWBzu.js          43 KB, toasts, music, ambient art
2622/Madium UI/_app/immutable/assets/0.BVkVNNqm.css        143 KB, Tailwind output + component CSS
2622/Madium UI/_app/immutable/assets/2.C6KfMsQq.css        4.4 KB, console + card CSS
2622/Madium UI/_app/immutable/assets/legacy.BmBonhBe.css   148 KB, Monaco CSS + caption buttons
2596/madium/Build_Output/rendered_dom.html                 198 KB, live DOM
2596/madium/ui/index.html                                  6448 B, fallback tokens + Tauri mock
2596/madium/Program.cs                                     window geometry
```

---

## 2. Window and shell geometry

`2596/madium/Program.cs`:

```csharp
this.Width = 1180;
this.Height = 720;
this.MinimumSize = new Size(800, 500);
this.StartPosition = FormStartPosition.CenterScreen;
this.FormBorderStyle = FormBorderStyle.None;
MARGINS margins = new MARGINS { cxLeftWidth = 1, cxRightWidth = 1, cyTopHeight = 1, cyBottomHeight = 1 };
```

- Default 1180 x 720, minimum 800 x 500.
- Borderless. Custom title bar. DWM shadow via 1px margins.
- Shell is `100vw x 100vh`, `overflow: hidden`, `background-color: #0D0D0D`
  (2622 `index.html` lines 7-9, 24; 2596 `ui/index.html` lines 40-48).

Vertical stack, top to bottom:

| Band | Height | Source |
| --- | --- | --- |
| Title bar | 36px (`h-9`) | DOM: `<header class="app-titlebar ... h-9 ... border-b border-line">` |
| Tab strip | 36px (`h-9`) | `class="relative flex h-9 shrink-0 items-stretch border-b border-line bg-bg-base"` |
| Toolbar | 44px (`h-11`) | `class="flex h-11 shrink-0 items-center gap-0.5 border-b border-line bg-bg-base px-3"` |
| Editor | flex | `editor-stage` |
| Console (when open) | resizable, drag handle 3px | `h-[3px] w-full cursor-ns-resize` |
| Status bar | 22px (`h-[22px]`) | `<footer class="flex h-[22px] ... border-t border-line px-3 text-[11px]">` |

Window frame treatment (2622 `0.BVkVNNqm.css`, `.app-window-frame`):

```css
.app-window-frame{isolation:isolate;contain:paint;background:var(--theme-bg-base);
  box-shadow:inset 0 0 0 1px color-mix(in srgb,var(--theme-text-primary) 6%,transparent);...}
```

So: 1px inner hairline at 6% of the primary text color, not a gray border.

Optional logo texture: `.app-texture` tiles `logo.svg` at `220px` on a `0.02` opacity
layer, gated by `html.has-panel-texture` (setting "Logo texture", default off).

Optional panel depth (`html.has-panel-depth`, on by default):

```css
box-shadow: 0 1px 2px #00000040, 0 6px 20px #0000002e, inset 0 .5px 0 <text-primary at 6%>;
```

---

## 3. Design tokens

### 3.1 Fallback tokens (hardcoded, pre-theme)

`2596/madium/ui/index.html` lines 9-39 and 2622 `index.html` (same block). This is what the
DOM contains before JS applies a theme. It is a blue-accent palette and is NOT what the app
looks like after boot:

```css
:root {
  --theme-bg-base: #0D0D0D;      --theme-bg-surface: #101010;
  --theme-bg-elevated: #151515;  --theme-bg-active: #1C1C1C;
  --theme-text-primary: #EDEDED; --theme-text-secondary: #A0A0A0;
  --theme-text-muted: #666666;
  --theme-line: #1F1F1F;         --theme-border: #1F1F1F;   --theme-border-subtle: #191919;
  --theme-accent: #3B82F6;       --theme-accent-fg: #FFFFFF;
  --theme-accent-soft: rgba(59, 130, 246, 0.15);
  --theme-accent-hover: #2563EB;
  --theme-success: #22C55E;      --theme-warning: #F59E0B;  --theme-danger: #EF4444;
  --theme-titlebar-bg: #0D0D0D;  --theme-activity-bg: #0D0D0D; --theme-activity-fg: #A0A0A0;
  --theme-tab-active-bg: #151515; --theme-tab-inactive-bg: #0D0D0D;
  --theme-tab-active-border: #3B82F6; --theme-tab-inactive-border: #1F1F1F;
  --theme-input-bg: #141414;     --theme-input-border: #1F1F1F; --theme-input-focus: #3B82F6;
  --theme-card-bg: #141414;      --theme-card-border: #1F1F1F;
}
```

### 3.2 Runtime default theme ("Madium Classic")

`CfS2bpar.js`, object `Tfe`, selected by default (`sM = kr("Madium","dark",Ofe)` is the
built-in entry; `classic` is the user-selectable id). The live DOM confirms these are the
values actually applied on the root element:

```js
Tfe={bg:"#0D0D0D",surface:"#0D0D0D",elevated:"#141414",active:"#1C1C1C",view:"#0D0D0D",
text:"#F5F5F7",textSecondary:"#B8B8BE",textMuted:"#6E6E76",
border:"#1C1C1C",borderSubtle:"#141414",accent:"#FFFFFF",
synKeyword:"#569CD6",synString:"#CE9178",synNumber:"#B5CEA8",synComment:"#6A9955",
synFunction:"#DCDCAA",synVariable:"#9CDCFE"}
```

Resolved CSS variables (from the DOM `style` attribute):

```
--theme-bg-base #0D0D0D          --theme-outer #0D0D0D
--theme-canvas-solid #0D0D0D     --theme-bg-surface #0D0D0D
--theme-titlebar-bg #0D0D0D      --theme-activity-bg #0D0D0D
--theme-tab-inactive-bg #0D0D0D  --theme-glass-surface #0D0D0D
--theme-bg-elevated #141414      --theme-input-bg #141414
--theme-card-bg #141414          --theme-badge-bg #141414
--theme-glass-elevated #141414   --theme-border-subtle #141414
--theme-tab-inactive-border #141414 --theme-line #141414
--theme-bg-active #1C1C1C        --theme-active-overlay #1C1C1C
--theme-tab-active-bg #1C1C1C    --theme-card-hover #1C1C1C
--theme-border #1C1C1C           --theme-input-border #1C1C1C
--theme-card-border #1C1C1C      --theme-badge-border #1C1C1C
--theme-text-primary #F5F5F7     --theme-text-secondary #B8B8BE
--theme-text-muted #6E6E76       --theme-activity-fg #6E6E76
--theme-badge-text #6E6E76       --theme-faint #6E6E76
--theme-accent #FFFFFF           --theme-accent-fg #0D0D0D
--theme-tab-active-border #FFFFFF --theme-input-focus #FFFFFF
--theme-accent-hover #fefefe     --theme-accent-soft rgba(255,255,255,0.12)
--theme-accent-border rgba(255,255,255,0.18)
```

Mapping rule (`CfS2bpar.js`, function `Gfe`, one token drives several variables):

| Token | Drives |
| --- | --- |
| `bg` | `--theme-bg-base`, `--theme-outer`, `--theme-canvas-solid`, `--theme-accent-fg` |
| `surface` | `--theme-bg-surface`, titlebar-bg, activity-bg, tab-inactive-bg, glass-surface |
| `elevated` | `--theme-bg-elevated`, input-bg, card-bg, badge-bg, glass-elevated |
| `active` | `--theme-bg-active`, active-overlay, tab-active-bg, card-hover |
| `view` | `--theme-view`, `--theme-glass-view` |
| `text` | `--theme-text-primary` |
| `textSecondary` | `--theme-text-secondary` |
| `textMuted` | `--theme-text-muted`, activity-fg, badge-text, faint |
| `border` | `--theme-border`, input-border, card-border, badge-border |
| `borderSubtle` | `--theme-border-subtle`, tab-inactive-border, `--theme-line` |
| `accent` | `--theme-accent`, tab-active-border, input-focus |
| derived | accent-hover = mix(accent, text, 15%), accent-soft = accent at 12%, accent-border = accent at 18% |

Note: there is no separate accent hue in the default theme. Accent is pure white, so
selection, focus and the active tab underline are white, not colored. Color arrives only
through the alternative themes.

### 3.3 Status colors (Tailwind layer, `0.BVkVNNqm.css`)

```css
--color-success:var(--theme-success);   --color-success-soft:var(--theme-success-soft);
--color-danger:var(--theme-danger);     --color-danger-soft:var(--theme-danger-soft);
--color-danger-surface:var(--theme-danger-surface);
--color-warning:var(--theme-warning);   --color-warning-soft:var(--theme-warning-soft);
--color-info:var(--theme-info);         --color-info-soft:var(--theme-info-soft);
```

The soft variants and `info` are not in either `index.html`. They resolve through the
design-system block: a single `:root` at offset 89314 in `0.BVkVNNqm.css` that defines the
raw `--md-*` palette, the `--lin-*` semantic aliases, the spacing, radius, type, shadow,
ring, easing and duration scales. This block is the real design system. Everything else is
Tailwind output generated against it.

```css
/* raw ink ramp and status colours (the only place these hexes exist) */
--md-black:#000;      --md-ink-950:#080808;  --md-ink-900:#0d0d0d;
--md-ink-850:#111;    --md-ink-800:#141414;  --md-ink-750:#181818;
--md-ink-700:#1e1e1e; --md-ink-600:#2a2a2f;  --md-ink-500:#3a3a40;
--md-ink-400:#5b5b62; --md-ink-300:#7a7a82;  --md-ink-200:#a3a3aa;
--md-ink-100:#d0d0d5; --md-white:#f5f5f7;
--md-success:#6ee7a0; --md-success-soft:#6ee7a024;
--md-warning:#f5b85d; --md-warning-soft:#f5b85d24;
--md-danger:#f27575;  --md-danger-soft:#f2757524;
--md-info:#8ab4f8;    --md-info-soft:#8ab4f824;

/* semantic aliases */
--lin-bg-outer:var(--md-ink-950);   --lin-bg-primary:var(--md-ink-900);
--lin-bg-titlebar:var(--md-ink-850);--lin-bg-view:var(--md-ink-900);
--lin-bg-panel:var(--md-ink-800);   --lin-bg-level2:var(--md-ink-800);
--lin-bg-level3:var(--md-ink-750);  --lin-bg-secondary:var(--md-ink-850);
--lin-bg-tertiary:var(--md-ink-750);--lin-bg-quaternary:var(--md-ink-700);
--lin-overlay-active:#ffffff0f;     --lin-overlay-hover:#ffffff09;
--lin-overlay-menu:#ffffff0d;
--lin-text-primary:var(--md-white); --lin-text-secondary:var(--md-ink-100);
--lin-text-tertiary:var(--md-ink-300); --lin-text-quaternary:var(--md-ink-400);
--lin-border:var(--md-ink-700);     --lin-border-subtle:#ffffff0b;
--lin-border-solid:var(--md-ink-600); --lin-border-thin:#ffffff08;
--lin-line:#ffffff0b;
--lin-accent:var(--md-white);       --lin-accent-hover:#fff;
--lin-accent-soft:#ffffff17;        --lin-accent-border:#ffffff29;
--lin-danger-surface:#f2757514;
--lin-sidebar-width:210px;          --lin-frame-padding:8px;
```

Status colors, exact: success #6ee7a0, warning #f5b85d, danger #f27575, info #8ab4f8,
each soft variant the same hue at alpha 0x24 (14%). Danger surface is #f2757514 (8%).

Overlay tints used for hover, active and menus are alpha over whatever is behind:
active 6% white (#ffffff0f), hover 3.5% (#ffffff09), menu 5% (#ffffff0d),
hairline borders 3 to 4% (#ffffff08, #ffffff0b), soft accent 9% (#ffffff17),
accent border 16% (#ffffff29).

Note the collision: `--theme-*` (runtime, theme-driven) and `--lin-*` (static design
system) both exist. The themed app uses `--theme-*`; `--lin-*` is the fallback layer that
`--theme-*` aliases into. When they disagree, `--theme-*` wins, because it is written onto
the root element at runtime.

### 3.4 Radius scale

Radii, from the design-system block at offset 89314 of `0.BVkVNNqm.css` (also re-emitted into
`@layer theme` for Tailwind):

```css
--radius-xs:6px; --radius-sm:8px; --radius-md:10px; --radius-lg:14px;
--radius-10:10px; --radius-xl:18px; --radius-2xl:22px; --radius-full:9999px;
.rounded{border-radius:.25rem}   /* 4px, not overridden */
```

Observed usage, from a census of the DOM and both big node chunks:

| Radius | Class | Used for |
| --- | --- | --- |
| 4px | `rounded` (306 hits) | icon buttons, small chips, filter input, tab close, toast dismiss |
| 6px | `rounded-[6px]`, `rounded-xs` | section refresh button, segmented toggles |
| 8px | `rounded-[8px]`, `rounded-sm` | explorer rows, secondary buttons, Browse |
| 10px | `rounded-[10px]`, `rounded-md` | toast card, explorer search, key card, Launch button |
| 14px | `rounded-[14px]`, `rounded-lg` | welcome action cards, theme cards |
| 18px / 22px | `rounded-xl`, `rounded-2xl` | defined but rare |

Hard rule from the DOM: nothing in the chrome goes past 14px. No fully round pills except
the 2px indicator stripe (`rounded-r-full`) and dot markers.

### 3.5 Spacing

`--spacing: .25rem` (4px grid, unmodified). Recurring values:

```
1    4px    gap inside icon groups, px-1 for chips
1.5  6px    gap in rows, gap-1.5 in section headers
2    8px    gap-2 between stacked controls, p-4 toast container
2.5 10px    gap-2.5 inside toast card
3   12px    px-3 on toolbars, tab strips, status bar, console header
3.5 14px    pl-3.5 on toast, gap-3.5 between step marker and body
4   16px    pl-4 explorer gutter
```

Named scale from the design-system block, for anything not covered by a Tailwind step:

```css
--space-1:4px;  --space-2:8px;  --space-3:12px; --space-4:16px;
--space-5:20px; --space-6:24px; --space-8:32px; --space-10:40px;
--space-12:48px; --space-16:64px;
--lin-frame-padding:8px;   --lin-sidebar-width:210px;
```

The sidebar token says 210px but the live DOM carries an inline `width: 200px` on the
explorer aside. Use 200px as the default and treat 210px as the token's intent; the panel is
user-resizable either way.

### 3.6 Typography

```css
--font-sans:"Inter";        --font-mono:"JetBrains Mono";
--default-font-family:var(--font-sans);
--default-mono-font-family:var(--font-mono);
```

Fonts are not bundled. The CSS bundle opens with a Google Fonts import
(`0.BVkVNNqm.css`, first statement):

```css
@import "https://fonts.googleapis.com/css2?family=Inter:ital,opsz,wght@0,14..32,100..900;1,14..32,100..900&family=JetBrains+Mono:ital,wght@0,100..800;1,100..800&display=swap";
```

Editor font family default is the string "JetBrains Mono" and is user-editable
(`editor.font_family`, default "JetBrains Mono").

Type scale in use (census of class strings):

| Size | Hits | Where |
| --- | --- | --- |
| 13px | 93 | toast title, primary body text, list labels, button text |
| 12px | 92 | tab labels, explorer file rows, toolbar buttons, console body |
| 12.5px | 68 | explorer search, card body, settings rows, secondary buttons |
| 11px | 56 | status bar, keybind hints, toast message, uppercase headers |
| 10.5px | 50 | section eyebrow labels, console title, level chips, badge text |
| 11.5px | 37 | monospace paths |
| 10px | 19 | step numbers, dense badges |
| 13.5px | 12 | overlay step headings |
| 14px | 12 | welcome card titles |
| 17px | 2 | explorer panel title |
| 21px | 1 | overlay title |
| 32px | 2 | welcome H1 |

Weights: 400 body, 500 medium (buttons, toast title), 600 semibold (section headers, card
titles, eyebrows), 700 bold (explorer title only).

Letter spacing: `tracking-[-0.02em]` on the 17px/21px/32px display sizes,
`tracking-[0.08em]` on 10.5px eyebrows, `tracking-[0.1em]` on 11px section headers,
`tracking-tight` (-0.025em) on card titles. `tabular-nums` on every counter, clock
and line number.

Named type scale, same design-system block (rem computed at a 16px root):

| Token | Value | px | Typical use |
| --- | --- | --- | --- |
| `--text-caption`, `--text-micro` | .6875rem | 11 | captions, hints, status bar |
| `--text-mini` | .75rem | 12 | tabs, dense rows, console body |
| `--text-small` | .8125rem | 13 | standard body text |
| `--text-small-ui`, `--text-body` | .875rem | 14 | body, card titles |
| `--text-regular` | .9375rem | 15 | section headings |
| `--text-title` | 1rem | 16 | panel titles |
| `--text-title-lg` | 1.125rem | 18 | dialog titles |
| `--text-large` | 1.375rem | 22 | page headings |
| `--text-display` | 1.75rem | 28 | hero |
| `--text-display-lg` | 2.125rem | 34 | hero, large |

Line heights: `--leading-tight:1.15`, `--leading:1.5`, `--leading-loose:1.65`
(the console body uses 1.65). Tracking tokens: `-.02em`, `-.01em`, `0`,
`.08em`. Weight tokens: 400, 500, 600, 700.

The shipping app does not use this scale everywhere; it mixes literal pixel values
(`text-[12.5px]`, `text-[10.5px]`) with the tokens. Both tables describe the same
product, so a rebuild can snap to the token scale and land within 0.5px of every observed
size.

### 3.7 Motion

Presets, `CfS2bpar.js` object `E3` (default = `smooth`):

| id | Label | baseDur | ease | distance |
| --- | --- | --- | --- | --- |
| `none` | None | 0 | `linear` | 0 |
| `subtle` | Subtle | 120ms | `cubic-bezier(0.25, 0.46, 0.45, 0.94)` | 4px |
| `smooth` | Smooth | 180ms | `cubic-bezier(0.16, 1, 0.3, 1)` | 8px |
| `playful` | Playful | 240ms | `cubic-bezier(0.34, 1.48, 0.64, 1)` | 14px |

Emitted variables (`smooth`, from the DOM `<html>`):

```
--motion-dur: 180ms;  --motion-dur-fast: 126ms;  --motion-dur-slow: 252ms;
--motion-ease: cubic-bezier(0.16, 1, 0.3, 1);  --motion-distance: 8px;
```

fast = 0.7 x base, slow = 1.4 x base. Setting `motion.speed` scales all three
(slider 50-150 step 10, unit %, default 100).

Fixed timings that do not follow the preset:

| Effect | Timing | Source |
| --- | --- | --- |
| Activity rail hover/active color | 140ms ease-out | `transition-[color,opacity] duration-[140ms] ease-out` |
| Activity rail indicator | 180ms ease-out | `transition-[transform,opacity] duration-[180ms] ease-out` |
| Toolbar icon buttons | 120ms | `transition-colors duration-[120ms]` |
| Caption buttons | 140ms ease | `.caption-btn` |
| Overlay enter/leave | 380ms cubic-bezier(.16,1,.3,1); leave is scale 0.97 plus translateY 12px | `ui/index.html` lines 50-57 |
| App enter | 400ms cubic-bezier(0.16,1,0.3,1) | `ui/index.html` lines 58-62 |
| Section expand/collapse | grid-template-rows 0fr to 1fr over `--motion-dur` with `--motion-ease` | section wrapper class |
| View swap | view-enter: opacity 0 plus translateY(var(--motion-distance)) to 1/0, duration `--motion-dur` | `0.BVkVNNqm.css` |
| Welcome/theme card entrance | 220ms cubic-bezier(.4,0,.2,1) from opacity 0, translateY(6px) | `.card` |
| Loading screen mark | mark-in 520ms cubic-bezier(.16,.8,.24,1) (opacity 0, scale .96, blur 6px, to rest), then glimmer 760ms cubic-bezier(.5,0,.3,1) with 360ms delay | `.loading-screen` |
| Loading screen fade out | 520ms cubic-bezier(.4,0,.2,1) | `.loading-screen` |
| Ambient glow drift | 26s / 32s alternate | `.setup-glow` |

Semantic easing and duration tokens (design-system block), which is what a native port should
mirror rather than the raw CSS values:

```css
--ease-standard:cubic-bezier(.2, .8, .2, 1);
--ease-out:cubic-bezier(.16, 1, .3, 1);
--ease-in:cubic-bezier(.7, 0, .84, 0);
--ease-linear:linear;
--dur-instant:80ms; --dur-fast:.14s; --dur-medium:.22s; --dur-slow:.36s; --dur:.14s
```

Elevation and ring tokens (use these instead of ad-hoc shadows):

```css
--shadow-low:0 1px 2px #0000004d;
--shadow-medium:0 6px 22px #00000073, 0 1px 2px #00000059;
--shadow-high:0 18px 48px #0000008c, 0 2px 4px #0006;
--shadow-view:0 8px 28px #00000047;
--ring-subtle:inset 0 0 0 1px #ffffff0a;
--ring-line:inset 0 0 0 1px #ffffff12;
--ring-strong:inset 0 0 0 1px #ffffff1f;
```

The toast shadow `0 8px 28px rgba(0,0,0,0.45)` is `--shadow-view` rounded to a hex alpha.
Rings are inset 1px whites at 4%, 7% and 12%: hairline, standard, strong.

---

## 4. Theme catalogue

`CfS2bpar.js`, registry `SH`, categories `bKe`:

```js
bKe=[{id:"normal",label:"Normal"},{id:"creator",label:"Content Creator"},
     {id:"misc",label:"Misc"},{id:"custom",label:"Custom"}]
SH=[ {id:"olemad",category:"creator", theme:{...kr("Olemad","dark",Ffe),ambient:"olemad"}},
     {id:"lxzp",category:"misc",       theme:{...kr("Lxzp","dark",Wfe),ambient:"lxzp"}},
     {id:"zerodetections",category:"creator", theme:{...kr("Zerodetections","dark",Bfe),ambient:"zerodetections"}},
     {id:"vaehz",category:"creator",   theme:{...kr("Vaehz","dark",Hfe),ambient:"vaehz"}},
     {id:"sirmeme",category:"creator", theme:{...kr("Sir Meme","dark",Vfe),ambient:"sirmeme"}},
     {id:"classic",category:"normal",  theme:kr("Madium Classic","dark",Tfe)},
     {id:"graphite",category:"normal", theme:kr("Graphite","dark",Rfe)},
     {id:"midnight",category:"normal", theme:kr("Midnight","dark",Mfe)},
     {id:"nord",category:"normal",     theme:kr("Nord","dark",Afe)},
     {id:"rose",category:"normal",     theme:kr("Rose","dark",Pfe)},
     {id:"light",category:"normal",    theme:kr("Light","light",$fe)},
     {id:"claude",category:"misc",     theme:{...kr("Claude Code","dark",zfe),ambient:"claude"}},
     {id:"chatgpt",category:"misc",    theme:{...kr("ChatGPT","dark",Ufe),ambient:"chatgpt"}} ]
```

13 themes plus the built-in `dark` entry. Normal (6): Classic, Graphite, Midnight, Nord,
Rose, Light. Content Creator (4): Olemad, Zerodetections, Vaehz, Sir Meme. Misc (3): Lxzp,
Claude Code, ChatGPT. Custom is user-generated from the token editor.

### 4.1 Palettes

Every theme uses the same slots: `bg, surface, elevated, active, view, text,
textSecondary, textMuted, border, borderSubtle, accent` plus `synKeyword, synString,
synNumber, synComment, synFunction, synVariable`.

Normal:

| Slot | Classic | Graphite | Midnight | Nord | Rose | Light |
| --- | --- | --- | --- | --- | --- | --- |
| bg | #0D0D0D | #1B1B1B | #0d1117 | #2e3440 | #191724 | #ffffff |
| surface | #0D0D0D | #1B1B1B | #0d1117 | #2e3440 | #191724 | #f6f6f7 |
| elevated | #141414 | #1D1D1D | #161b22 | #3b4252 | #1f1d2e | #ffffff |
| active | #1C1C1C | #222222 | #1f2733 | #434c5e | #26233a | #ececed |
| view | #0D0D0D | #1B1B1B | #0d1117 | #2e3440 | #191724 | #ffffff |
| text | #F5F5F7 | #E8E8E8 | #e6edf3 | #eceff4 | #e0def4 | #1a1a1a |
| textSecondary | #B8B8BE | #C6C6C6 | #adbac7 | #d8dee9 | #c9c7e0 | #4a4a4a |
| textMuted | #6E6E76 | #8E8E8E | #768390 | #7b88a1 | #908caa | #8a8a8a |
| border | #1C1C1C | #2C2C2C | #2d333b | #434c5e | #2a2837 | #e2e2e3 |
| borderSubtle | #141414 | #252525 | #21262d | #3b4252 | #21202e | #eeeeee |
| accent | #FFFFFF | #FFFFFF | #4493f8 | #88c0d0 | #ebbcba | #2563eb |

Normal themes share one syntax set: keyword #569CD6, string #CE9178, number #B5CEA8,
comment #6A9955, function #DCDCAA, variable #9CDCFE. Light overrides them:
#0000FF, #A31515, #098658, #008000, #795E26, #001080.

Content Creator:

| Slot | Olemad | Zerodetections | Vaehz | Sir Meme |
| --- | --- | --- | --- | --- |
| bg / surface | #12131D | #0B1020 | #0B0620 | #0C0516 |
| elevated | #1B1D2B | #131A30 | #140B33 | #160A26 |
| active | #252838 | #1C2542 | #1E1147 | #211036 |
| text | #F1E8DE | #EEF1F8 | #F6EEFF | #FBF0FF |
| textSecondary | #C9BFB4 | #B5BFDA | #CDBDF0 | #D5BEE0 |
| textMuted | #8A85A0 | #7380A4 | #8B7DB8 | #927BA6 |
| border | #2A2D40 | #232D4C | #2A1A5C | #2E1840 |
| borderSubtle | #1F2131 | #18203A | #1C1042 | #1F0F2E |
| accent | #8E9CF0 | #E23B4B | #FF3DF5 | #FC33D7 |
| keyword | #8E9CF0 | #E8505D | #FF5CF7 | #FC4FDC |
| string | #E9BA9B | #B4AED6 | #C7A6FF | #8CF85A |
| number | #E0787A | #F29AA1 | #FF8AD8 | #6FC3FF |
| comment | #6E7491 | #5D6890 | #6E62A3 | #7A5F8F |
| function | #F0D9A8 | #86A6F0 | #8F8BFF | #FF8BE8 |
| variable | #C9D1FF | #D6DEF2 | #E9DEFF | #F2E4FF |

Misc:

| Slot | Lxzp | Claude Code | ChatGPT |
| --- | --- | --- | --- |
| bg | #14181B | #1F1E1C | #212121 |
| surface | #14181B | #1F1E1C | #171717 |
| elevated | #1D2226 | #262523 | #2A2A2A |
| active | #272E33 | #302F2B | #323232 |
| text | #ECEFF1 | #F0EEE6 | #ECECEC |
| textSecondary | #BAC4CA | #C3C0B6 | #B4B4B4 |
| textMuted | #7F8C95 | #8A877E | #8F8F8F |
| border | #2C3439 | #3A3833 | #3A3A3A |
| borderSubtle | #20262A | #2C2B27 | #2A2A2A |
| accent | #EA596E | #D97757 | #10A37F |
| keyword | #F27A8C | #D97757 | #2E95D3 |
| string | #E6AAAA | #A5B88A | #00A67D |
| number | #F2B880 | #E3A869 | #DF3079 |
| comment | #74838D | #77736A | #7D7D7D |
| function | #9CC9DB | #E8C9A0 | #E9950C |
| variable | #D3DDE3 | #EDEAE0 | #ECECEC |

### 4.2 Theme art (ambient backgrounds)

Each creator/misc theme ships a large art layer behind the workbench, gated by
`data-ambient` on the root element and `.has-ambient-bg`.

| Theme | Art file | Presentation |
| --- | --- | --- |
| Olemad | `themes/olemad.png` | Inline SVG wrapper, height clamp(200px, 54vh, 560px), aspect-ratio 484 / 776, opacity .94 when loaded. Pointer-tracked: body rotates calc(var(--gaze-x) * 2.4deg) and translates 3px, eye iris and lid are clipped polygons. Bobs 5px over 3.4s alternate, soft elliptical ground shadow. Iris #8491C6 on #26305F, lid #B83F41 with #7E2A2D crease. |
| Zerodetections | `zerodetections.png` + `-disc.png` + `-band.png` | Static 512x512 illustrated figure. Disc and band are mix-blend-mode: screen layers. Float, spin (360deg), ping (scale .04 to 1), shine sweep (-70% to 70%), pulse (opacity .35 to .8). |
| Vaehz | `vaehz-wordmark.png` | Wordmark used as a mask over a 105deg gradient (#f5ecff, #8f8bff, #fff, #ff6cf6), 300% width shine travelling right to left every 6.5s after a 1.5s delay. Floats -8px, pulses .75 to 1. |
| Sir Meme | `sirmeme-outline.png`, `-pink.png`, `-pink-core.png`, `-green.png`, `-green-core.png`, `sirmeme-bricks.webp` | Layered luminance masks, all 1052x760. Sign width clamp(240px, 40vw, 520px). Outline fill #1c052ce6. Pink rim #b0108f, pink core linear-gradient(#ff6ae4, #fc33d7 45%, #e81cc4). Green rim #3fa51c, green core linear-gradient(#b8ff86, #7af840 45%, #5fd82c). Unlit fallbacks #3d0a33, #5a1149, #1d3a14, #2a5a1c. Glow copy blurred 12px at .7 / .75 opacity. Flicker keyframe 4.8s linear infinite stuttering to .15 opacity twice per cycle, with 1.2s and 3.6s phase offsets. Brick texture tiles at 340px, multiply blend. |
| Lxzp | `lxzp.png` (SVG eyes and ears) | Breathing scale 2.6s alternate, eye tracks pointer (rotate .9s cubic-bezier(.25,.8,.25,1)), lid blink scaleY(.1) at 60ms. |
| Claude Code | `claude-code.gif` / `-still.png` | Mascot with scanlines (repeating-linear-gradient 1px on 3px) at .5 opacity, twinkling stars #d97757 and #f0eee6 at .15, radial glow rgba(217,119,87,.16) at 560x460. |
| ChatGPT | orb, no bitmap | Mint orb with a token/dot stage, rise, shimmer and dot keyframes. |

---

## 5. Screen map and navigation

### 5.1 Activity rail (left, 60px)

`class="flex w-[60px] shrink-0 flex-col items-stretch border-r border-line bg-bg-base"`

Items come from the array `me` in `nodes/2.F5MeU5Sj.js`:

```js
me=[{page:"editor",    icon:"file-code", label:"Editor"},
    {page:"script_hub",icon:"compass",   label:"Hub"},
    {page:"versions",  icon:"download",  label:"Versions"},
    {page:"accounts",  icon:"user",      label:"Accounts"}];
```

Order, top to bottom: Editor, Hub, Versions, Accounts. Then `mt-auto` pins the utility
group: Settings (`settings`, 18px), Open Discord (CSS mask of `/discord.svg`, 18px),
Open YouTube (inline SVG).

The 2596 build's rendered DOM shows only Editor, Hub, Versions plus those three utilities.
Accounts is new in 2622. Implement all four if matching the newest build.

Item geometry and state:

```html
<button class="group relative grid h-[50px] w-full place-items-center
  transition-[color,opacity] duration-[140ms] ease-out text-text-primary opacity-100">
  <span class="pointer-events-none absolute left-0 top-1/2 -translate-y-1/2 w-[2px]
    rounded-r-full bg-text-primary transition-[transform,opacity]
    duration-[180ms] ease-out h-6 opacity-100 scale-y-100"></span>
  <svg 19px/>
</button>
```

| State | Text color | Opacity | Indicator |
| --- | --- | --- | --- |
| active | text-primary | 100 | 2px x 24px (h-6), full opacity, scale-y-100 |
| idle | text-secondary | 55 | 2px x 16px (h-4), opacity 0 |
| idle hover | text-secondary | 100 | opacity 40, scale-y-75 |

Icon size 19px for pages, 18px for Settings and the socials. Everything is centered in a
60px column at 50px row pitch. No text labels anywhere in the rail.

### 5.2 Explorer sidebar (200px, resizable)

`<aside style="width: 200px" class="relative flex shrink-0 flex-col bg-bg-base border-r border-line">`
plus a `w-1` resize handle pinned `right-0`, `hover:bg-text-primary/10`,
`active:bg-text-primary/20`.

```
header  h-8, pl-4 pr-2 pt-2.5 pb-2, gap-2
  title 17px bold, tracking -0.02em, text-primary        "Explorer"
  actions: 24px square icon buttons (New script)
search  h-[34px], rounded-[10px], bg-bg-elevated, px-3, mr-1
  icon 12px muted, input 12.5px, placeholder "Search files..."
sections 30px rows, rounded-[8px], mx-1.5, pl-2 pr-1.5
  chevron 14px muted, label 12.5px semibold text-secondary
  refresh 22px square rounded-[6px], hidden until hover
file rows  h-[30px], rounded-[8px], pl-4 pr-2, text 12px medium
empty      px-2 py-4 text-center text-xs text-muted      "No scripts yet"
```

Section order and content: Library (Infinite Yield, Dex Explorer, SimpleSpy, Hydroxide),
Scripts, Workspace, Auto Execute. Section toggles animate grid-template-rows 0fr to 1fr.

### 5.3 Tab strip

`class="relative flex h-9 shrink-0 items-stretch border-b border-line bg-bg-base"`

- Tab: `group relative flex h-9 shrink-0 items-center gap-2 px-3 text-[12px]`.
- Active: `text-text-primary` plus a 2px underline
  (`absolute inset-x-0 bottom-0 h-[2px] bg-text-primary z-10`). The underline is
  text-primary, not accent.
- Inactive: muted, no underline.
- Close: `grid size-4 rounded`, opacity 0 until hover or active; never shown on Home.
- New tab: `mx-2 grid size-7 rounded` with a plus glyph.
- Overflow is a horizontal scroll region with a hidden scrollbar, plus a custom
  `.tab-scrollbar` rail that grows over 0.15s when the tabs overflow.

### 5.4 Toolbar

`class="flex h-11 shrink-0 items-center gap-0.5 border-b border-line bg-bg-base px-3"`

Left to right: Open file, Save, divider, Find, Clear editor, flex-1, Console toggle,
Clients, divider, client status chip, Launch, divider, Run.

| Control | Spec |
| --- | --- |
| icon button | grid size-7 place-items-center rounded text-text-muted transition-colors duration-[120ms] hover:text-text-primary; disabled adds opacity-40 |
| divider | mx-1.5 h-4 w-px bg-line |
| client chip | flex h-7 items-center gap-1.5 rounded px-2 text-[12px] font-medium; dot size-1.5 rounded-full bg-text-muted/50; labels "No client", "1 client", "1 connected" |
| Launch | flex h-7 items-center gap-1.5 rounded-md px-2 text-[12px] font-medium text-text-secondary ring-1 ring-inset ring-line |
| Run | flex h-7 items-center gap-1.5 rounded-md bg-text-primary pl-2 pr-2.5 text-[12px] font-medium text-bg-base hover:brightness-95 |

Run is the only filled control in the chrome: white fill, dark text, 28px tall.

### 5.5 Editor and welcome screen

Editor is Monaco, theme object injected per active theme (`kr()` in `CfS2bpar.js`):

```js
"editor.background": view,                        "editor.foreground": text,
"editor.lineHighlightBackground": text @ .045,    "editor.lineHighlightBorder": "#00000000",
"editor.selectionBackground": accent @ .22,       "editorCursor.foreground": accent,
"editorLineNumber.foreground": textMuted,         "editorLineNumber.activeForeground": textSecondary,
"editorIndentGuide.background1": text @ .08,      "editorIndentGuide.activeBackground1": text @ .16,
"scrollbarSlider.background": text @ .06,         "scrollbarSlider.hoverBackground": text @ .10,
"editorWidget.background": elevated,              "editorWidget.border": border,
"editorSuggestWidget.background": elevated,       "editorSuggestWidget.selectedBackground": active,
"minimap.background": view,                       "focusBorder": accent,
"list.hoverBackground": active,                   "tab.activeBorder": accent
```

Welcome layer (`editor-welcome-layer`, z-10, covers the editor when no file is open):

```
container   mx-auto max-w-[900px] px-12 py-14
header      mb-12 flex items-center gap-5; logo 48px
h1          text-[32px] font-semibold leading-none tracking-[-0.02em]   "Welcome to Madium"
subtitle    mt-2 text-[14px] text-text-muted   "Roblox execution, refined" + dot + version count
key card    rounded-[10px] bg-bg-elevated px-3.5 py-2.5 ring-1 ring-inset ring-line/60
            label 10.5px semibold uppercase tracking-[0.08em] text-muted ("Key")
            value 13px semibold text-primary ("Lifetime")
cards       rounded-[14px] bg-bg-elevated ring-1 ring-inset ring-line/60
            h2 14px semibold tracking-tight, p 12.5px text-muted
            ghost glyph bottom-right at text-primary/4, /6 on hover
            180ms ease-out on background and shadow
            "New script" / "Start with a blank file."
            "Script Hub" / "Browse community scripts."
            "Launch Roblox" / "No versions installed"
section hdrs 11px semibold uppercase tracking-[0.1em] text-muted
quick actions 13px, kbd hints font-mono 11px
footer note 12px leading-relaxed  "If you paid for this software, you have been scammed."
```

### 5.6 Versions screen

Header has a segmented control: Versions / Launchers,
`flex h-7 flex-1 items-center justify-center gap-1.5 rounded-[6px] text-[12px] font-medium`,
active `bg-bg-active text-text-primary`, idle `text-text-muted`. Plus Actions,
Refresh, Kill Roblox. Rows carry label, source badges, Install or Installed state and an
Uninstall affordance (trash icon 13px) with a confirm sheet (`w-[380px] max-w-[88%] p-5`:
title 14px semibold, body 13px muted, Cancel and Uninstall at `h-8 rounded-md px-3 text-[13px]`).

### 5.7 Status bar

`<footer class="flex h-[22px] shrink-0 items-center gap-3 border-t border-line bg-bg-base px-3 text-[11px] text-text-muted">`
with [button] [flex-1] [Luau] [dot] [UTF-8] [dot] [line count].

### 5.8 Right side panel

`absolute right-0 inset-y-0 z-[25] flex w-[300px] flex-col overflow-hidden border-l border-line bg-bg-surface`
with a scrim `absolute inset-0 z-[24] backdrop-blur-sm bg-black/10`.

---

## 6. Components

### 6.1 Buttons

All controls are 28px (h-7) to 32px (h-8) tall. Nothing taller exists in the chrome.

```css
.btn-primary.svelte-zz133y{display:flex;height:2.25rem;align-items:center;gap:.375rem;
  border-radius:.5rem;padding:0 .875rem;font-size:12.5px;font-weight:500;
  transition:filter .12s ease-out,background-color .12s ease-out}
.btn-primary{background:var(--theme-text-primary);color:var(--theme-bg-base)}
.btn-primary:hover{filter:brightness(.93)}
.btn-secondary{background:color-mix(in srgb,var(--theme-text-primary) 7%,transparent);
  color:var(--theme-text-primary)}
.btn-secondary:hover{background:color-mix(in srgb,var(--theme-text-primary) 11%,transparent)}
:disabled{pointer-events:none;opacity:.4}
```

Secondary buttons are a tinted fill of the text color at 7%, not a bordered ghost, and not
an accent color. Hover raises the tint to 11%.

### 6.2 Inputs and selects

```
search / text   h-[34px] rounded-[10px] bg-bg-elevated px-3 text-[12.5px]
                focus-within:bg-bg-active/70
console filter  h-6 rounded bg-bg-elevated px-2 ring-1 ring-inset ring-line/60
                focus-within:ring-text-primary/25, input w-28 text-[11px]
select          h-8 rounded-md bg-input-bg pl-3 pr-2 text-[13px] ring-1 ring-inset ring-line
inline rename   rounded bg-bg-base px-1.5 text-[12px] ring-1 ring-inset ring-text-primary/25
```

Focus is never a colored ring on the default theme: it is white at 25% inset, or a
background shift.

### 6.3 Toast / notification

Markup from `nodes/0.Bk-OWBzu.js`:

```html
<div class="group relative flex min-h-10 min-w-[180px] max-w-[400px] items-center gap-2.5
     overflow-hidden rounded-[10px] bg-bg-elevated py-2 pl-3.5 pr-3
     shadow-[0_8px_28px_rgba(0,0,0,0.45)] ring-1 ring-inset ring-line/60">
  <span class="grid size-4 shrink-0 place-items-center text-text-primary [animate-spin]"> icon 14px </span>
  <div class="min-w-0 flex-1">
    <div class="truncate text-[13px] font-medium leading-none text-text-primary"> title </div>
    <div class="mt-0.5 line-clamp-2 break-words text-[11px] leading-[15px] text-text-muted"> message </div>
  </div>
  <button class="grid size-5 shrink-0 place-items-center rounded text-text-muted
      transition-colors hover:text-text-primary"><svg 12px name="x"/></button>
  <div class="absolute inset-x-0 bottom-0 h-[2px] bg-line/60">
    <div class="toast-bar h-full bg-text-primary"></div>
  </div>
</div>
```

- Container: `fixed inset-0 z-[2000] flex flex-col items-end justify-end gap-2 p-4`,
  `pointer-events-none` with `pointer-events-auto` on each card. Bottom-right
  stack, 16px from the edges, 8px gap.
- Card: 10px radius, elevated fill, 1px inset hairline at 60% of `--theme-line`,
  0 8px 28px rgba(0,0,0,0.45), min 40px tall, 180 to 400px wide, 14px left padding,
  12px right padding.
- Icon: 16px box, 14px glyph, always text-primary (type is not color-coded), spinning when
  the type is loading. Glyphs: alert-circle (error, warning), check (success), refresh
  (loading), info (default).
- Title 13px / 500 / white, single line with ellipsis. Message 11px with 15px line height,
  muted, clamped to 2 lines.
- Dismiss: 20px hit box, 12px x glyph, muted to white on hover. Optional per toast.
- Progress: 2px full-width bar on bg-line/60, white fill, transform-origin left,
  scaleX(1) to scaleX(0) over the toast duration, linear, fill-mode forwards, paused while
  the card is hovered (`.group:hover .toast-bar`).
- Enter and exit: 28px horizontal slide.
- Roles: alert for error, status otherwise. aria-atomic true.

### 6.4 Console panel

```html
<div class="flex shrink-0 flex-col overflow-hidden border-t border-line bg-bg-base">
  <div class="h-[3px] w-full shrink-0 cursor-ns-resize hover:bg-text-primary/8
       active:bg-text-primary/16 transition-colors" role="separator"></div>
  <div class="flex h-9 shrink-0 items-center gap-3 border-b border-line px-3">
    <span class="text-[10.5px] font-semibold uppercase tracking-[0.1em] text-text-muted">Console</span>
    <div class="flex-1"></div>
    <div class="flex h-6 items-center gap-1.5 rounded bg-bg-elevated px-2
         ring-1 ring-inset ring-line/60 focus-within:ring-text-primary/25">
      <svg 11px/> <input class="w-28 min-w-0 bg-transparent text-[11px] ..."/>
    </div>
    <div class="flex items-center gap-0.5" role="group"> filter chips, icon buttons </div>
  </div>
  <div class="min-h-0 flex-1 select-text overflow-y-auto px-3 py-2 font-mono text-[12px] leading-[1.65]">
    rows
  </div>
</div>
```

Row anatomy: leading timestamp in text-muted/60 tabular-nums, optional level chip
`rounded-full bg-bg-active px-1.5 text-[10.5px] tabular-nums text-text-secondary`,
message in text-primary, repeat-count chip, copy button `size-[15px]` on row hover.
Search hits use `.console-match`: 2px radius, accent at 30% background.
Stack references use `.console-line-ref`: dotted underline, 2px underline offset,
solid underline plus text-primary on hover.

Levels and tones:

```js
{ info:  { text:"text-info",    row:"",                icon:"info" },
  warn:  { text:"text-warning", row:"bg-warning-soft", icon:"alert-triangle" },
  error: { text:"text-danger",  row:"bg-danger-soft",  icon:"x-circle" } }
```

Filter chips: All, Log, Info, Warnings, Errors (the last three carry text-info,
text-warning, text-danger). Repeated identical consecutive lines collapse into one row with
a count badge; the last timestamp wins.

Layout options ("Customize Layout"): panel alignment left, center, right or justify.
Content max width is min(760px, 72%) unless justify, which uses 100%; center adds left and
right borders in var(--theme-line), right adds a left border, left adds a right border.

Empty states: primary 12px muted "No console output yet", secondary 11px at text-muted/60
"Redirected print, warn and runtime errors will appear here."

### 6.5 Dialogs and overlays

`.app-overlay-surface`: full-bleed absolute inset-0 at z-60, bg-bg-base, centered
content, 380ms in and out with scale(0.97) plus translateY(12px) on leave.

Getting started overlay: max-w 620px, logo 26px, h1 21px semibold with -0.02em tracking,
subtitle 13px muted, version pill `rounded bg-bg-elevated px-1.5 py-0.5 text-[10.5px]
tabular-nums ring-1 ring-line/60`. Steps: 20px circle markers (size-5, `ring-[1.5px]`
when active, 10px numerals), 1px vertical connector in bg-line, step title 13.5px semibold,
body 12.5px leading-relaxed, path readout in font-mono 11.5px inside a 32px tall
`rounded-md bg-bg-elevated ring-1 ring-line/60` field. Footer buttons 32px tall, right
aligned, separated by a top border.

### 6.6 Badges

```css
.badge{display:inline-flex;align-items:center;gap:4px;height:20px;padding:0 7px;
  border-radius:6px;font-size:10px;font-weight:600;letter-spacing:.01em;
  backdrop-filter:blur(16px);box-shadow:0 1px 4px #00000073}
.badge-featured{color:#f3f3f5; background:#0a0a0ee0; inset ring #ffffff29}
.badge-key     {color:#f5c15c; background:#120e08e6; inset ring #f5c15c59}
.badge-verified{color:#93c5fd; background:#08101ae6; inset ring #93c5fd59}
.badge-patched {color:#fca5a5; background:#1a0a0ce6; inset ring #f8717159}
```

Card hover: translateY(-2px). Patched cards sit at .75 opacity with a grayscale(.85)
thumbnail. Focus ring: 2px solid var(--theme-text-primary), 2px offset, 12px radius.

### 6.7 Scrollbars

```css
::-webkit-scrollbar{width:6px;height:6px}
::-webkit-scrollbar-track{background:transparent}
::-webkit-scrollbar-thumb{background: text-primary at 10%; border-radius:9999px}
::-webkit-scrollbar-thumb:hover{background: text-primary at 20%}
.scrollbar-none{scrollbar-width:none}
```

6px, no track, rounded thumb, 10% white to 20% on hover. Never a visible gutter color.

---

## 7. Icons and logo

### 7.1 Logo

The mark is a cartoon mummy Roblox character (the "Olemad" mascot art):

- Blocky rounded head, fully wrapped in off-white and cream bandages crossing diagonally.
- One enormous eye on the character's left (viewer's right): white sclera ring, blue-violet
  iris, darker pupil, small white highlight. Reddish skin shows between the wraps.
- Mouth open in a grimace with a row of pale teeth and a dark red interior.
- Torso in a desaturated periwinkle blue blocky shirt. Arms and feet in red and cream
  bandages, blocky stub feet.
- Composition is centered, roughly square, on transparency.

Files:

| File | Notes |
| --- | --- |
| `logo.svg` (85437 B) | Traced monochrome SVG, viewBox 177 172 675 675, filled with currentColor where used as a mask. Title bar renders it at 20x20, welcome header 48x48, overlay header 26x26, loading screen clamp(96px, 22vmin, 160px). |
| `logo-icon-source.png` (531863 B, 1024x1024) | Full-colour raster source of the artwork. |
| `favicon.png` (3292 B) | Window icon raster. |
| `image.png` (474319 B, 1080x1080) | Full-colour mascot art with wider margins. |

Usage rules found in CSS:

```css
.logo-mark{display:inline-block;background-color:currentColor;
  -webkit-mask:url(logo.svg) center / contain no-repeat;mask-mode:luminance}
.loading-screen .logo-mark{background-image:linear-gradient(160deg,#fff,#eef1f5 30%,
  #c8cfd9 55%,#eef2f6 75%,#d3d9e1);filter:drop-shadow(0 0 18px rgba(255,255,255,.14))}
```

So the mark is always a single-colour mask: currentColor everywhere, except on the loading
screen where it is a metal-ish 160deg white to light-gray gradient with a soft white drop
shadow. Never render the full-colour raster inside the app chrome.

Loading screen backdrop: radial-gradient(ellipse at center, #111214, #070708 70%).

### 7.2 Icon set

Lucide-style line icons, rendered by an inline SVG component taking name, size and optional
class. Stroke follows currentColor. Sizes actually used: 9, 9.5, 10, 11, 12, 13, 14, 15, 18,
19, 20, 22.

| Context | Names |
| --- | --- |
| Activity rail | file-code, compass, download, user, settings |
| Toolbar | folder-open, save, search, eraser, terminal, users, play, rocket |
| Explorer | chevron-down, plus, search, x, rotate, lua, folder |
| Console | info, alert-triangle, x-circle, copy, trash, arrow-down-to-line |
| Toasts | alert-circle, check, refresh, info, x |
| Layout menu | layout-customize, layout-navbar, layout-sidebar, layout-panel |

Caption button glyphs are drawn in CSS, not icons (`legacy.BmBonhBe.css`):

```css
.caption-btn{width:44px;display:flex;align-items:center;justify-content:center;
  color:var(--theme-text-secondary);cursor:pointer;
  transition:background-color .14s ease,color .14s ease}
.caption-btn:hover{background:color-mix(in srgb,var(--theme-text-primary) 8%,transparent);
  color:var(--theme-text-primary)}
.caption-close:hover{background:#e5484d;color:#fff}
.caption-minimize:before{...1px rule at 50%...}   /* 10x10 box */
.caption-maximize:before{...1px border...}
.caption-restore:before,:after{...8x8 bordered squares...}
```

Social icons: Discord is a CSS mask of /discord.svg at 18px (bg-current); YouTube is inline
SVG, also used at 14px in the welcome quick actions.

### 7.3 Provider and launcher marks

Supplied as press-style raster and SVG at consistent card scale:
`launchers/bloxstrap.png`, `fishstrap.png`, `voidstrap.png`,
`froststrap.png`, `exploitstrap.png`, `roblox.png`;
`providers/robloxscripts.png`, `haxhell.ico`, `rscripts.svg`,
`scriptblox.svg`. Rendered with object-fit contain; the launcher set is drawn as a
horizontal row of equal-height marks.

---

## 8. Asset manifest

Copied byte-for-byte into `out/ui-assets/`. No re-encoding, no resizing. Full SHA-256
hashes and exact absolute source paths are in `out/ui-assets/MANIFEST.md` and
`out/ui-assets/_raw-manifest.json`.

| File in out/ui-assets | Source (relative to archive roblox root) | Bytes |
| --- | --- | --- |
| `themes/claude-code-still.png` | `2622/Madium UI/themes/claude-code-still.png` | 430 |
| `themes/claude-code.gif` | `2622/Madium UI/themes/claude-code.gif` | 74443 |
| `themes/lxzp.png` | `2622/Madium UI/themes/lxzp.png` | 4808 |
| `themes/olemad.png` | `2622/Madium UI/themes/olemad.png` | 304822 |
| `themes/sirmeme-bricks.webp` | `2622/Madium UI/themes/sirmeme-bricks.webp` | 35864 |
| `themes/sirmeme-green-core.png` | `2622/Madium UI/themes/sirmeme-green-core.png` | 21987 |
| `themes/sirmeme-green.png` | `2622/Madium UI/themes/sirmeme-green.png` | 12362 |
| `themes/sirmeme-outline.png` | `2622/Madium UI/themes/sirmeme-outline.png` | 47671 |
| `themes/sirmeme-pink-core.png` | `2622/Madium UI/themes/sirmeme-pink-core.png` | 43381 |
| `themes/sirmeme-pink.png` | `2622/Madium UI/themes/sirmeme-pink.png` | 22641 |
| `themes/vaehz-wordmark.png` | `2622/Madium UI/themes/vaehz-wordmark.png` | 22367 |
| `themes/zerodetections-band.png` | `2622/Madium UI/themes/zerodetections-band.png` | 3396 |
| `themes/zerodetections-disc.png` | `2622/Madium UI/themes/zerodetections-disc.png` | 7801 |
| `themes/zerodetections.png` | `2622/Madium UI/themes/zerodetections.png` | 173728 |
| `launchers/bloxstrap.png` | `2622/Madium UI/launchers/bloxstrap.png` | 100521 |
| `launchers/exploitstrap.png` | `2622/Madium UI/launchers/exploitstrap.png` | 200534 |
| `launchers/fishstrap.png` | `2622/Madium UI/launchers/fishstrap.png` | 100888 |
| `launchers/froststrap.png` | `2622/Madium UI/launchers/froststrap.png` | 31923 |
| `launchers/roblox.png` | `2622/Madium UI/launchers/roblox.png` | 55996 |
| `launchers/voidstrap.png` | `2622/Madium UI/launchers/voidstrap.png` | 42591 |
| `providers/haxhell.ico` | `2622/Madium UI/providers/haxhell.ico` | 15406 |
| `providers/robloxscripts.png` | `2622/Madium UI/providers/robloxscripts.png` | 63128 |
| `providers/rscripts.svg` | `2622/Madium UI/providers/rscripts.svg` | 28998 |
| `providers/scriptblox.svg` | `2622/Madium UI/providers/scriptblox.svg` | 4465 |
| `logo.svg` | `2622/Madium UI/logo.svg` | 85437 |
| `logo-icon-source.png` | `2596/madium/ui/logo-icon-source.png` | 531863 |
| `favicon.png` | `2596/madium/ui/favicon.png` | 3292 |
| `image.png` | `2596/madium/ui/image.png` | 474319 |
| `discord.svg` | `2596/madium/ui/discord.svg` | 1313 |
| `youtube.svg` | `2596/madium/ui/youtube.svg` | 974 |

Notes:

- `themes/sirmeme-green.png` is PNG-extension but WebP-encoded in the original. Keep the
  bytes as-is; a WebP-capable decoder is required.
- The `sirmeme-*.png` set are luminance masks (white shapes on transparency). Opening them
  in a viewer on a white background looks like an empty image. They only make sense tinted
  through mask-image.
- `providers/haxhell.ico` is a multi-size ICO; render at 16 or 32px.
- No screenshot of the running app exists anywhere in the archive. `rendered_dom.html` is
  the closest artifact and it is HTML, not an image, so it was not copied.

---

## 9. Implementation checklist

Verify against the build, in this order. Every row is checkable by eye or by a pixel probe.

Shell
- [ ] Window opens at 1180x720 and refuses to shrink below 800x500.
- [ ] Borderless, custom title bar 36px tall, 1px inner hairline at 6% white.
- [ ] Background is exactly #0D0D0D with no gradient in the default theme.
- [ ] Caption buttons are 44px wide, hover fill is white at 8%, close hover is #e5484d with a white glyph.
- [ ] Title text is 12px / 500 / #6E6E76, centered, truncating.
- [ ] Logo in the title bar is 20x20, single colour (currentColor mask), never the colour raster.

Activity rail
- [ ] Rail is 60px wide with a 1px #141414 right border.
- [ ] Items are 50px tall, icons 19px, four pages in order Editor, Hub, Versions, Accounts.
- [ ] Active item text is #F5F5F7 at full opacity with a 2px x 24px white stripe on the left edge.
- [ ] Idle items sit at 55% opacity; hover returns 100% and shows the stripe at 40% scaled to 75%.
- [ ] Settings, Discord and YouTube are pinned to the bottom in that order.

Explorer
- [ ] Sidebar is 200px, resizable, 1px hit area, #0D0D0D fill.
- [ ] Title "Explorer" is 17px / 700 / -0.02em tracking.
- [ ] Search field is 34px tall, 10px radius, #141414, 12.5px text.
- [ ] Section rows are 30px tall, 8px radius, label 12.5px / 600 at #B8B8BE.
- [ ] Section order is Library, Scripts, Workspace, Auto Execute.
- [ ] Expanding a section animates height via grid-template-rows, not display none.

Tabs and toolbar
- [ ] Tab strip is 36px, tabs have 12px padding, 12px text, 8px gap.
- [ ] Active tab underline is 2px full-width white; no rounded top corners, no background block.
- [ ] Toolbar is 44px with 28px icon buttons and 1x16 dividers.
- [ ] "Run" is the only filled control: white fill, dark text, 28px tall, 10px radius.
- [ ] Client status chip shows a 6px dot and a 12px label at 28px tall.

Console
- [ ] Opens with a 3px drag handle on top; hover tint 8%, active 16%.
- [ ] Header is 36px; the word CONSOLE is 10.5px / 600 uppercase with 0.1em tracking at #6E6E76.
- [ ] Body is JetBrains Mono 12px with 1.65 line height and 12px horizontal padding.
- [ ] Filter chips read All, Log, Info, Warnings, Errors; warning uses the warning colour, error the danger colour.
- [ ] Search highlight is accent at 30% with a 2px radius.
- [ ] Identical consecutive lines collapse with a count chip, not repeated rows.

Status bar
- [ ] Exactly 22px tall, 11px text, 12px horizontal padding, 1px top border.
- [ ] Right side reads Luau, dot, UTF-8, dot, line count, all at #6E6E76.

Toasts
- [ ] Stack is bottom-right, 16px inset, 8px gap, above everything (z 2000).
- [ ] Card is 10px radius, #141414 fill, 1px inset white hairline at 60% of --theme-line.
- [ ] Shadow is 0 8px 28px rgba(0,0,0,0.45), nothing softer or larger.
- [ ] Width clamps between 180px and 400px, min height 40px.
- [ ] Title 13px, message 11px with 15px line height clamped to 2 lines.
- [ ] Progress bar is 2px, white on 60% line, drains left to right, pauses on hover.
- [ ] Icon is always white; only loading differs, by spinning.

Type and motion
- [ ] Inter is the UI font, JetBrains Mono the editor and mono font, both actually loading (no fallback stack rendering).
- [ ] Nothing in the chrome is smaller than 10px or larger than 32px.
- [ ] No font weight below 400 or above 700.
- [ ] Transition base is 180ms cubic-bezier(0.16, 1, 0.3, 1); fast 126ms, slow 252ms.
- [ ] Hover and colour transitions on small controls are 120 to 140ms.
- [ ] Overlays enter and leave at 380ms with a 0.97 scale and a 12px lift on exit.

Colour
- [ ] The default theme has zero hue: white accent, neutral greys. Any blue in the chrome is a bug.
- [ ] Only five surface values exist in the default theme: #0D0D0D, #141414, #1C1C1C, plus the border pair #1C1C1C and #141414.
- [ ] Text is three values only: #F5F5F7, #B8B8BE, #6E6E76.
- [ ] Selection, focus ring and active underline are white, not accent-coloured.
- [ ] Theme switching re-derives every --theme-* variable; no hardcoded hex outside the token layer.
- [ ] Status colours are #6ee7a0 success, #f5b85d warning, #f27575 danger, #8ab4f8 info, soft variants at 14% alpha.
- [ ] Inset hairlines use 4% white, standard rings 7%, strong rings 12%. No 1px solid grey borders anywhere.

Logo and assets
- [ ] Logo is used only as a single-colour mask in chrome; the gradient variant appears on the loading screen only.
- [ ] Loading backdrop is radial-gradient(ellipse at center, #111214, #070708 70%).
- [ ] Theme art layers are pointer-events none, sit behind the workbench, and respect prefers-reduced-motion.
- [ ] Provider and launcher marks keep their original aspect ratio and are contained, never stretched.

---

## 10. Gaps and caveats

- No running screenshot exists in the archive. All geometry above comes from the serialized
  DOM, the component templates and the CSS bundle. Nothing was rendered or executed.
- The two builds disagree on branding. 2622 is Madium (`<title>Madium</title>`, "Welcome
  to Madium"); 2596 is constraintt.ez (window title, "Continue to constraintt.ez"). Treat the
  brand string as one token.
- 2596 has 9 settings tabs (General, Client, Decompiler, Editor, Appearance, Custom CSS, MCP,
  Keybinds, System and Help); 2622 has 12 (adds Language, Files, Account, and moves the MCP
  icon from box to plug).
- 2596's rail has 3 pages; 2622 adds Accounts.
- The info and soft status tokens never appear in `index.html`; they live in the `--md-*` /
  `--lin-*` design-system block inside `0.BVkVNNqm.css` (offset 89314). Those values are
  quoted verbatim in 3.3, so nothing is inferred.
- Monaco ships its own fonts and `codicon.ttf` (121972 B) in `_app/immutable/assets/`,
  but the app does not use codicons; every icon is inline SVG.
- Settings schema, for reference, lives in the same `CfS2bpar.js` array as the tab list, with
  per-setting type (toggle, slider, dropdown, text, keybind), default and unit. Useful if the
  rebuild needs a matching preferences surface.
