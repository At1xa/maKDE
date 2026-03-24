# Current agent handoff

## Checkout and desktop

- Workspace: `/Users/a1/Documents/Source/downloaded/mak4`.
- Branch: `menubar-replacement`; platform tested: macOS 14.5, Apple silicon.
- HEAD: `9b57267` — Plasma's adaptive panel opacity on the shared background, after
  `41803ca` added the appearance state machine, the KDE Digital Clock and Global Menu
  metrics, and the Oxygen status-icon hosting.
- The working tree is clean; `make test` passes at this HEAD.
- The native menu bar and Dock with injected Oxygen artwork are the accepted
  visual reference. Replacement previews were turned off and native roots restored
  at the end of the last live validation. No desktop state was changed while
  writing this handoff. Do not close T3. No PR exists.

## Required result

Reproduce native menu/status behavior with exact KDE 6 Oxygen rendering. Preserve
what the user likes about the existing injected Dock and bar; do not introduce
new visual designs. The default is attached, thin, with one desktop-facing
separator. A thicker option must support Dock applications/items, excluding Trash.
Thickness must not imply extra borders. Floating placement is a later integrated
option. Widgets and the Apple menu (left-hand logo) are excluded; Apple-menu support was removed from the menu surface. Native-or-better input latency and total resource
use are acceptance gates, not established results.

## Committed cleanup

`da30ebc` consolidates geometry, height and finite RGB validation in
`src/menubar/surface-config.hpp`, used by both `bar.mm` and `status.mm`.
The Makefile fingerprints status runtime classes using all relevant dependencies.
All five tracked Markdown documents describe current status rather than a
chronological investigation. Forty operational transcripts are archived locally
under ignored `research/local/archive/research/evidence/`; three relevant
benchmark artifacts remain tracked. The status fixture uses pointer-sized
WindowServer IDs and aligns the physical cursor during synthetic native dragging.

## Uncommitted implementation

### Plasma 6 panel model and shared background (this pass, uncommitted)

Reference sources are cloned read-only under ignored `research/local/kde/`:
plasma-workspace, plasma-desktop, libplasma and kwin at v6.4.6, ksvg master.
Every rule below cites them; Big Pickle's spec (`research/local/big-pickle-kde6-panel-spec.md`)
was checked line by line. It mis-stated two things (a docked full-width bottom panel keeps
its top border; KWin's shadow is drawn under the translucent panel edge), so do not reuse
those claims.

- `src/menubar/panel-geometry.hpp` (pure C++, `make test` runs `tests/panel-geometry.cpp`):
  `PanelView::preferredSize/geometryByDistance/restore` (fill/fit/custom length, centre
  default alignment, offset only for left/right custom, MINSIZE 10, thickness 20 … half
  screen), Panel.qml floating gap (8 px: Oxygen has no `floating` prefix),
  `updateEnabledBorders` (docked drops its own edge, then any border reaching a screen
  edge), applet insets (main.qml `spacingAtMinSize`, fixed margins + smallSpacing), and
  KWin's shadow quads (`PanelShadows` padding + `ShadowItem::buildQuads` with corner/edge
  redistribution, corners cropped, edges stretched; shadows sit under the window).
- `bar.json` keys are Plasma's: `location`, `thickness`, `lengthMode`, `alignment`,
  `offset`, `minLength`, `maxLength`, `floating`; plus `blurStrength` (KWin 0–15, default 15),
  `contrast`, `shadow`, `backgroundOwner`. Old `edge/height/x/y/width/panelStyle` are
  rejected. Fit/custom take their longest length until content length is shared.
- One background per display (`panel-background.hpp`), owned by `backgroundOwner`
  (default Control Center), click-through below transparent menu/status surfaces. Layers:
  `NSVisualEffectView` backdrop in the Oxygen mask with its filters replaced by KWin's
  blur (σ per strength from simulating KWin's dual-Kawase shaders on an impulse; CA
  `inputRadius` ≈ σ in points, measured) and `ContrastEffect::colorMatrix` with Oxygen's
  plasmarc (0.3/0.5/1.9; exact affine `0.15·S(1.9)·x + 0.175`), `marginWidth` = KWin
  expandSize, backdrop `scale` = KWin downsampling; then shadow tiles; then the frame.
  KWin's noise (≤4/255 before ×0.15) is omitted. A bare `CABackdropLayer` in our window is
  ignored by WindowServer; AppKit's effect view is required.
- Exporter writes KSvg fixed margins (`margins` lines; north/south 6, thick 8) and the
  eight `shadow-*` tiles with `shadow` hint margins (8). PNG pieces are byte-identical.
- Status native slots map against the panel frame (exact native positions on a full-width
  docked panel); KDE content insets apply to packed fallback and the menu start.

Not yet KDE-complete: the floatingness animation when `floating: true` transitions between
docked and floating (adaptive opacity is now drawn; see the item 5 note below), fit/custom
content length across owners, and pixel comparison against a real Plasma session. The backdrop
composite could not be verified by screen capture from a test harness (captures are unreliable
for backdrops and one captured other screen content; that file was deleted). Verify by eye.
`tests/menubar-multi-owner.py` currently fails at HEAD too: WindowServer reports the
disposable owners' native status windows off screen on this desktop (environmental).

### Status lifecycle fix — preserve during visual corrections

`status.mm` associates a weak removed-item set with each native window using the
stable `mak4MenubarStatusClosedItems` selector key. A retained removed status item
cannot be rehosted by a later runtime build; the weak set does not retain it.
Window reuse by a different item remains eligible. The removed window is ordered
out explicitly. The status regression fixture retains the removed item/window,
attempts to expose that window, upgrades runtimes, and checks that it stays removed.

### Foreground fixture and tests

`tests/menubar-status.py` creates a disposable signed application bundle for the
fixture. The fixture becomes a regular foreground app with a small window/menu,
waits for native slots, and restores the previous application and cursor. The
bundle/window are removed. Tests must run serially with the native bar visible.

New `tests/menu-panel.cpp` checks image ownership, cache reuse/eviction, directional
assets, scale/geometry, missing artwork and failure handling. New
`tests/menu-background.mm` checks clipped seams at 1x/2x and idle redraw behavior.
`tests/menubar-bar.mm` checks artwork configuration, invalid-config preservation
and geometry alongside its existing native menu/AX behavior checks. The Makefile
links `build/menu-panel.o` into the relevant runtimes and exposes dedicated tests.

## Existing compatibility foundation

The app-menu preview retains original NSMenu actions and submenu tracking, uses
cached CoreText models, coalesces mutations, switches roots with mouse/arrows,
and supports tested AX press/cancel and restoration. Status hosting moves intact
native content trees, supports custom views, adopts newly created items inside
instrumented owners, and preserves fitting native cross-owner slots. Local
compaction is reported as `packedGroups`; shared compressed layout is pending.
Native Cmd-drag is constrained to the real native bar's vertical span.

Control Center placement uses a scoped public window-setter hook and restores
native module anchors. Five active module types have three-position live checks;
inactive Now Playing preserves its no-popup behavior. This is partial native
compatibility, not a complete independently recreated Control Center.

Wi-Fi public/native events share coalesced fresh RSSI reads, with session/interface
checks rejecting stale results. Typed native hooks forward original arguments.
ThreadSanitizer and actual callback delivery have recorded evidence. End-to-end
RF-to-icon latency remains unmeasured. See `research/REA.md` for conversion scope.

## Verification and evidence

Completed logs in ignored `research/local/current-pass/`:

| Log | Verified scope |
| --- | --- |
| `all-tests.log` | `make test` passed at its recorded revision |
| `status-final-regression.log` | Latest status fixture including removed-item upgrade; zero failures |
| `final-test-menubar-bar.log` | Menu behavior, AX, geometry, validation and teardown |
| `final-test-menu-panel.log`, `final-test-menu-background.log` | Cache/background consistency |
| `oxygen-final-pixels.log` | Shared renderer/native layer checks |
| `test-menubar-status-native.log` | Plain/sandbox loading, idle layout and restore |
| `test-menubar-multi-owner.log` | Two-owner slot placement and exact ownership restoration |
| `test-menubar-titles-native.log` | Owner loading, idle counters, upgrade and restore |
| `module-oxygen.log` | Native Control Center module behavior/restoration at three positions |

Earlier aggregate `final-results.json` and `native-results.json` include status
failures from a different fixture revision; use the latest individual status log.
Passing logs establish their recorded scope, not one complete final integration
run of every subsequent edit. Visual experiments and screenshots are under
`live-panels/`, with command logs in `live-panels-defaults.log`. Those captures
are not accepted design references. Native item identity was preserved for eight
Control Center hosts in both experimental configurations, followed by restoration.

Useful commands, run foreground integrations sequentially:

```bash
make test
make test        # fast, no foreground windows
make test-live   # foreground suites, run alone with the native bar visible
```

Full-replacement CPU/GPU/memory/wakeup and latency parity remains unproven.
Stop analysis tools and model helpers before performance measurement.

## REA and Dock analysis

The working local REA/Ghidra workflow is documented in `research/REA.md`.
REA revision: `e5ee3ac658cd10ba23700e1757c86ce0a4520406` in
`research/local/rea`. Ghidra 12.1.4, Temurin 25.0.4.1 and isolated Node 24.18.0
are configured. Apple binaries and raw pseudocode stay ignored. Static-session
projects are ephemeral; saved session results are the reproducible evidence.
Do not promise a persistent GUI project for an ephemeral session.

Dock analysis added in this working tree:

- Binary: `research/local/binaries/Dock-arm64e`.
- UUID: `485b91459ff03738b6fddc9d9eb50e6c`.
- SHA-256: `e71245cf14e3ae243e909108dad7a27c06a95db2d527bd594a3c68aeba3b81e2`.
- Metadata: 4,004 Objective-C implementations.
- Evidence: `research/local/current-pass/rea-dock/`, five completed requests,
  four selected functions decompiled; concise candidate tracked summary is
  `research/dock-items.json` (currently untracked).

`DOCKInstallTransaction dockContents` associates numeric identifiers with native
tiles under a mutex; `tileForIdentifer:` looks them up through `NSMapGet`.
`Tile fileURL` resolves resource/bookmark URLs. Base `Tile bundleIdentifier`
returns nil; the desktop-tile override is identified but not decompiled in that
batch. Live ABI, item lifetime and action routing remain unvalidated. No Dock
applications have been integrated into the replacement. Never use recovered
Swift signatures or guessed object offsets as validated runtime interfaces.

## Helpers and administrator access

Claude CLI model `opus` ran Opus 5.5 for scoped configuration/backend work.
OpenCode `opencode/big-pickle` supplied a repository audit; findings require source
verification and its suggested deletions were not applied. Reports/prompts are
in `research/local/current-pass/claude-*` and `big-pickle-*`. Keep helper scopes
bounded; prohibit global stash/reset and live desktop mutations. Do not terminate
the user's existing OpenCode server.

A scoped read-only pass can also run on Opus through `agy` (verified):

```bash
agy --model claude-opus-4-6-thinking --disable-slash-commands --print "prompt"
```

Its findings still require source verification; do not let it edit files.

The existing administrator broker can share one authentication per pass:

```bash
research/tools/admin-pass start
MAK4_ADMIN_PASS=1 ./mak4 menubar status
research/tools/admin-pass stop
```

It uses a peer-UID-checked UNIX socket, executable allowlist and expiry. It is
available, not automatically started. No elevation was used for this handoff.

## Next execution order

User direction (2026-10-17): the KDE-spec bar looked good. Do not add test fixtures for emoji
or right-to-left text (removed). Keep tests lean: `make test` (fast) and `make test-live`
(foreground, run alone). Build the bar's contents next, in this order:

1. Status icons on the replacement surface: app icons and every system status item
   (volume, Bluetooth, battery, Wi-Fi, ...). The Oxygen tray artwork and live state
   tracking already exist in `src/menubar/icons.cpp` (injected into Control Center); reuse
   them on the hosted status items rather than adding new trackers.
2. Clock on the right: KDE's Digital Clock applet, not macOS's clock
   (`research/local/kde/plasma-workspace/applets/digital-clock/`): its layout, date
   format, font sizing and spacing. Event-driven: one timer to the next minute boundary.
3. App menu on the left (app name, File, Edit, View, Window, Help): already drawn by
   `bar.mm`; match KDE's Global Menu applet (`plasma-workspace/applets/appmenu/`) metrics.
4. REA follow-up for docking at other thicknesses: see REA.md "Dock screen reservation".
5. Adaptive opacity and floatingness animation per Panel.qml — adaptive opacity is done
   (`9b57267`); the floatingness geometry animation is what is left.

### Done at HEAD (`88e842d`, `c44a486`)

- Item 1 — status icons on the hosted surface. `src/menubar/icons.cpp` `attach()` now falls
  back to `hostedHost()` when the native window's content view is the empty placeholder a
  replacement surface leaves: `status.mm` moves the intact tree, so the host is found from
  the status item's own view (or button), whose ancestor chain still reaches the
  `NSStatusBarContentView`. `window.statusItem` stays intact, so the lookup is exact. The
  Oxygen artwork and live state tracking in `icons.cpp` are reused unchanged.
  `tests/menubar-icon-host.mm` covers the moved-host lookup, the button-backed item, and
  rejection of an item or tree without a host.
- Item 2 — KDE's Digital Clock. `src/menubar/clock.hpp` is the compact applet's layout as
  pure C++ (one-line/two-line state, label heights, font sizes, content size) with
  `file:line` citations into `DigitalClock.qml` 6.4.6 and the `config/main.xml` defaults.
  `bar.mm` formats the locale short date and time, lays the lines out at the right of each
  display, and schedules a single timer to the next minute boundary. `tests/clock.cpp`
  checks the rules; the bar test checks the clock is drawn and switches off. At the
  configured 24 px thickness the applet area is 22 px, so the compact applet is the
  one-line form (`adaptive`, date shown, no time zone).
- Item 3 — Global Menu metrics. `bar.mm` sizes the app-menu items with the `menubaritem`
  frame's 6 px hint margins on each side and zero column spacing. `FrameSvgPrivate`
  defaults `enabledBorders` to `AllBorders`, so the delegate's `rest.margins` is the fixed
  margin (`MenuDelegate.qml:57-60`; `breeze/widgets/menubaritem.svg`). The bar test asserts
  the first item's width is the measured label width plus 12.

### Done at HEAD (`9b57267`, `41803ca`)

- Item 5, adaptive opacity — the reachable part is wired. `src/menubar/panel-appearance.hpp`
  is `Panel.qml`'s state machine (its four branches, the non-compositing override, the
  `floatingApplets && !floating` term), Kirigami's `longDuration` 200 ms, OutCubic for
  `panelOpacity` and direction-dependent InCubic/OutCubic for `floatingness`, and the rounded
  8 px floating padding, all cited. `tests/panel-appearance.cpp` covers the truth table and the
  curves. `src/menubar/panel-covered.hpp` answers Panel.qml's touching-window question from the
  window server (layer-0 window of another process vs the panel's dodge region, +1 px in from
  the screen edge): event-driven, re-read only when an app is activated, hidden or quits, the
  Space changes or a display is reconfigured — no timer, no global event tap. The shared
  background exports Oxygen's `solid/widgets/panel-background.svg` into a `solid/` subdirectory
  of the panel pieces (Oxygen draws the body at 70% opacity; the solid frame is the same at
  100%), caches it in the same content-addressed directory the bar already makes, and
  cross-fades the opaque layer with Core Animation control points that are exactly OutCubic.
  `opacityMode` (`adaptive`/`opaque`/`translucent`, default `adaptive`) and `panelCovered`
  (pins the covered state for testing) are the new config keys; the preview status line reports
  the resulting `opacity=N%`. Oxygen's opaque and translucent panel masks are byte-identical, so
  `Panel.qml:73`'s `panelMask` switch needs no equivalent here.
- Item 5, floatingness — the animation *math* is done and tested; the geometry animation is
  not. With `floating: false` (the default) `floatingness` is always 0, so nothing is missing
  from the default panel. To finish: drive `floatingness` with the tested curves, recompute the
  panel geometry per step through `kdePanel::floatingPadding`, and apply `floatPanel`/
  `floatingApplets` to the applet hints.

Remaining after this pass: 4, and the floatingness geometry from 5. The Apple menu (left-hand
logo) and widgets remain excluded. App icons for third-party menu-bar apps are rehosted as-is;
only the Oxygen artwork for macOS's own items is replaced.

### Self-test for the appearance

```bash
make assets                                   # exports the translucent and solid frames
./mak4 menubar-status-preview on ControlCenter    # Control Center owns the background
./mak4 menubar-status-preview status ControlCenter # reports ..., backgrounds=1, opacity=N%
```

`config/menubar.json` picks the appearance and is reapplied with `off` then `on`:

- `"opacityMode": "opaque"` — the panel is always fully opaque Oxygen artwork.
- `"opacityMode": "translucent"` — always the 70% body.
- `"opacityMode": "adaptive"` (default) — translucent, turning opaque while a window covers
  the panel. On macOS a normal window cannot reach the top strip the menu bar owns, so the
  visible trigger is a full-screen app; `"panelCovered": true` pins the state to look at the
  opaque frame without one. `opacity=0%` is translucent, `opacity=100%` opaque, and the value
  slides over 200 ms on a real change.

Known: `make test-live` menubar-bar "menu switch order wrong" failed once at
`tests/menubar-bar.mm:227` (timing of the AXPress switch; it passed on the previous run
and precedes any edited fixture). `menubar-multi-owner` needs free room in the native bar.
