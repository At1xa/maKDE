# MAK4-PANEL(7)

## NAME

mak4-panel — current replacement coverage and native menu-bar retirement checklist

## DESCRIPTION

The installed panel supplies the bar's desired visible components. Native bar
retirement is incomplete. This checklist records the current implementation and
remaining work only. A checked item means the stated boundary is implemented;
it does not certify unrelated owners or untested configurations.

Retirement means stopping native rendering, registration and recreation while
preserving the replacement and reversible restoration. Transparency, hidden
views, empty native windows, offscreen native bar outputs and covering Apple's
bar do not meet that condition. Offscreen **mak4-owned rendering sources** are
part of the replacement compositor, not evidence of native retirement.

WindowServer remains the system compositor. Retire its Apple menu-bar producers,
not the WindowServer process. General WindowServer window/Space services and
system data/action services may remain in use without retaining Apple's bar.

## FUNCTIONAL COVERAGE

- [x] One host-owned composition per native menu Space: Oxygen background,
  application icons, global application menu, tray and inert KDE clock.
- [x] Host-owned docking/floating geometry and animation; components share body
  coordinates, a fixed native envelope and one graphics transaction.
- [x] App menus use native menu models/actions with replacement labels; scoped
  tracking supports selection, switching, dismissal and keyboard input.
- [x] Tray roots supply live hosted surfaces; pointer events and current popup
  anchors are forwarded to their owners. Integrated tray copies are live layers.
- [x] Panel height is published through WindowServer's display metric; the live
  display reports 48 pt, matching the configured body thickness.
- [x] Fullscreen reveal and Mission Control fade are connected to native events.
  These connections remain retirement dependencies below.
- [x] App-icon context menus, persistent panel size, installed on/off/status/toggle
  and restoration paths exist.
- [x] Desktop/fullscreen presentation, Space switching, tray interaction, app-menu
  tracking and docking/undocking are implemented. Repeat these checks after
  native producer retirement, including display/scale changes, input-source
  changes and new status items.


## NATIVE OWNERSHIP

| Owner / boundary | Current implementation | Remaining retirement work |
|---|---|---|
| AppKit application title windows | Producer retirement is active in all six loaded app runtimes; each reports zero native title windows; unsupported admission is rejected before applying replacement | Cover app launch/relaunch, menu/display changes and owners unavailable to injection |
| AppKit menu publication and presentation | Menu models/tracking are reused; native presentation/reveal objects and publication machinery remain | Separate menu data/actions from native bar publication and presentation; prove remaining publication cannot recreate Apple outputs |
| WindowServer menu-bar outputs | Seven native `Menubar` outputs remain in normal operation; mak4 owns separate composed output windows. `mak4 menubar outputs-retire` gates creation into the native null-output branch and rebuilds every menu Space. Live, its companion placement reveals fullscreen title bars under the panel on real pointer-at-top (`outputs-trace`); status windows break | Connect it to `panel on`/`off` once overview fade and the status lifecycle work without outputs; maintain the panel's general WindowServer connection |
| WindowServer height / work area | Native display metric is published; app runtimes also adjust `NSScreen.visibleFrame` | Verify height, window placement, drag limits, titlebar clearance and notifications without any native bar output; remove redundant client adjustments only after proof |
| AppKit system-status registration / cloning | Nine original system slots remain; tray content is hosted separately. Without native outputs WindowServer clips these windows to 0×0 and popups/actions stop | Replace registration, ordering, visibility, replication and recreation with a mak4 compatibility lifecycle; retire original windows and clones |
| ControlCenter | Seven hosted entries, including an inert clock entry; replacement clock is drawn by the host | Retire native bar/clock producers while retaining required system state/actions and popup behavior |
| TextInputMenuAgent | One hosted entry; original system slot remains | Retire native registration; preserve input-source selection, updates and popup/input behavior |
| SystemUIServer | Process is running; status runtime is unavailable in the live query | Inventory actual menu extras and their producer APIs; running alone does not prove bar ownership or replacement coverage |
| Spotlight / AirPlayUIAgent | Processes are running; current audit does not establish independent bar-item coverage | Identify whether each publishes bar items directly or through another owner; replace any required item before retiring its producer |
| Fullscreen reveal | Host and app runtimes consume native bar visibility, reveal progress and native `Menubar` movement | Replace bar-dependent reveal policy/progress with a proved WindowServer/Space contract that works after native output teardown; companions are placed inside WindowServer only |
| Mission Control / Dock | Native overview notifications and Dock menu-bar alpha transactions drive the composed panel | Prove the fade source survives bar retirement or connect the whole panel to the underlying overview transaction independently |
| Notifications | Notification services remain native; panel height is published | Verify banner placement and fullscreen behavior after bar retirement; notification widgets/actions remain excluded |

The live census establishes native production, not complete ownership discovery.
It classifies WindowServer `Menubar` outputs and selected system slots; it does
not enumerate every third-party registration or establish producer teardown.
Exact interfaces and source locations: [native menu ownership](research/MENU_BAR_RETIREMENT.md).

## RETIREMENT ORDER

1. [x] Map the current dependencies: native title/publication producers, status
   registration and wake/recreation paths, WindowServer output lifecycle, reveal,
   fade, height and restoration. Distinguish OS services from bar producers.
2. [x] Verify the shutdown design's premise with the smallest admitted-build
   probe: can native bar production stop while the existing composed panel,
   height, Space lifecycle, input, reveal and fade continue? Record the actual
   teardown and recreation contracts before installing a producer gate.
   `outputs-retire` keeps WindowServer, height, Spaces, global menu and tasks
   working; fullscreen companion placement and status windows depend on the
   output (see the [ownership map](research/MENU_BAR_RETIREMENT.md)).
3. [ ] Give the Mission Control overview fade an output-independent contract.
   Fullscreen reveal is done: title-bar companions are placed inside WindowServer
   while outputs are retired (`server-companions.hpp`, installed by `outputs-retire`)
   and, verified live with a physical mouse, reveal to `y=48` under the panel and
   back as the native animation runs. Companion placement is the only supported
   method (see [fullscreen companion placement](research/MENU_BAR_RETIREMENT.md#fullscreen-companion-placement)).
   The remaining output-independence work is the overview fade.
4. [ ] Replace status registration and recreate/wake handling. Preserve native
   item APIs as compatibility inputs, settings/order, custom views, actions,
   drag/hold semantics, accessibility and owner restart behavior. Close native
   slots/clones through their verified lifecycle without losing saved state.
5. [ ] Retire remaining app-side bar publication/rendering and the WindowServer
   bar producer. Remove existing outputs and prevent creation on new desktop,
   fullscreen, display, appearance and front-application changes.
6. [x] Require admitted title-producer retirement; reject unsupported integrated
   replacement before changing the active runtime. No title-view hiding fallback.
7. [ ] Remove or isolate native bar styling/suppression commands from the
   replacement path; they remain outside the retirement contract.
8. [ ] Verify shutdown and restoration together: no native outputs/slots/clones,
   no native producer recreation, preserved system settings and item order,
   new app/owner support, crash/restart recovery and exact `mak4 off` restoration.
9. [ ] Recheck installed performance: interactions at most 50 ms; on/off target
   under one second, with password-entry time reported separately. Cached layout
   timing is not complete animation or interaction timing.

## PERL AND PYTHON REPLACEMENT

Perl and Python are gone outside REA. Leave REA itself, its packages and its
integration tools unchanged:
`research/tools/rea`, `rea-session`, `rea-swiftc`, `rea-control-center` and
`reverse`. Merely living under `research/tools` does not make a tool part of REA.

1. [x] **Native timeouts.** `mak4` timing uses `mak4-stat ms` (`src/stat.c`).
   `scripts/agents.lua` bounds each agent turn with LuaJIT FFI process-group
   supervision.
2. [x] **Native hashing.** `build/mak4-hash` (`src/hash.c`, CommonCrypto)
   replaces every non-REA `shasum` call with byte-identical output.
3. [x] **Single admin path.** `mak4-root` (`src/root.c`) is the only elevation
   broker.
4. [x] **Native probe build paths.** `make probe-wifi-scale` builds and runs the
   Wi-Fi probe; make builds `controlcenter-probe`'s library and client, and its
   Bash launcher loads the library under its content hash. `custom-status-probe`
   is Bash and keeps its scoped SwiftBridging VFS overlay.
5. [x] **Control Center check.** `make test-status-tracking` covers popup anchors and
   restoration of hosted tray items; `controlcenter-probe` inspects Control Center.
6. [x] **Native blur calculator.** `make kawase-sigma` (C++) reproduces all 15
   `blurSigma` values and reports the Kawase/Gaussian edge difference.
7. [x] **Final dependency audit.** No tracked or installed file outside the five REA
   tools has a Perl or Python shebang or calls Perl, Python, `shasum` or NumPy.

## MEDIA FALLBACK EVALUATION

This is a proposed experiment, separate from Perl/Python removal. The current
FFmpeg path supports Finder folder thumbnails, not the panel. Candidate reasoning
and upstream sources: [smaller media backend](research/CANDIDATES.md#smaller-media-backend).

1. [ ] Establish an uncached local media fixture set and record native versus
   FFmpeg fallback coverage. Do not read arbitrary user media to build the corpus;
   use known redistributable/disposable samples. Separate video-frame generation
   from audio-cover extraction and account for negative-thumbnail caching.
2. [ ] Pin a reduced FFmpeg library build enabling only fixture-required
   demuxers, parsers, decoders and local-file input. Disable programs, networking,
   external autodetection, encoders, muxers, devices and unnecessary libraries.
   Retain format/codec/util/scaling libraries; verify actual configure output and
   linked closure rather than assuming flags alone prove minimization.
3. [ ] Build a native `mak4-thumbnail` helper with one local-file request, stream
   metadata/duration, seek, decode, aspect/rotation handling and bounded RGBA output.
   Replace ffprobe with libavformat duration, not a second subprocess. Keep native
   Quick Look/ImageIO/cover paths first. Bound input work, output dimensions and
   parent wall-time; reap failed/hung helpers and preserve cache behavior.
4. [ ] Compare result dimensions, frame timestamp/selection, colors, cover presence,
   error handling, dependency size, latency and RSS. Verify selection/HDR differences
   explicitly. Only then decide whether reduced FFmpeg is sufficient or a smaller
   codec-plus-container stack merits a prototype for a deliberately narrower scope.
5. [ ] If accepted, integrate install/build rules and preview callers together,
   remove executable discovery and PNG intermediate where the new protocol permits,
   and update docs to identify the remaining library dependency. Run required
   runtime/focused checks, install and commit; preserve the user session.

## KDE THEMES

Oxygen is the default, but artwork should come from any Plasma desktop theme,
icon theme and colour scheme. Today the build reads fixed Oxygen paths
(`oxygen/desktoptheme/oxygen`, `oxygen-icons`) into `assets/oxygen-*`, and the
runtime reads those directories. The runtime already consumes generic Plasma
FrameSvg pieces (`pieces.tsv`), so most work is in the exporters.

1. [ ] **Theme selection.** Make variables name the Plasma theme directory, icon
   theme and colour scheme, defaulting to Oxygen. Asset directories are named by
   role (panel, tasks, tray, icons), not by theme; `config/panel.json` keys keep
   working.
2. [ ] **Complete FrameSvg.** `src/dock/export.cpp` refuses Breeze
   (`libplasma/src/desktoptheme/breeze`): it tiles the center (`hint-tile-center`),
   tiles borders (no `hint-stretch-borders`) and has insets (`hint-*-inset`).
   Port these from libplasma/KSvg FrameSvg, record each piece's mode in
   `pieces.tsv`, and draw tiles in `src/dock/frame.hpp`. Check the arithmetic
   against FrameSvg's source, then export Breeze, Breeze Light and Breeze Dark.
3. [ ] **Colours.** Use the theme's `colors` file; when it has none (Breeze),
   use the selected colour scheme, as Plasma does.
4. [ ] **plasmarc.** Read blur, contrast and opacity settings per theme instead
   of Oxygen's values.
5. [ ] **Icon themes.** Look up tray, task and folder icons through the
   freedesktop icon theme rules (`index.theme`, `Inherits`, sizes, scalable,
   symbolic) instead of fixed `oxygen-icons` paths. `themes/*.tsv` names icons by
   standard name.
6. [ ] **Window buttons.** Oxygen's decoration is C++ that `src/buttons/export.cpp`
   reproduces; Breeze's is separate code. Aurorae decorations are SVG and are
   the generic path; other compiled decorations each need a port.

## KWIN BLUR

KWin blurs behind a panel with dual Kawase (strength 1-15, default 15). mak4 asks
WindowServer's backdrop for a Gaussian of the same width (`blurSigma`) with
`inputNormalizeEdges`, inside the panel's one window per Space.

- `make kawase-sigma`: at equal width, KWin's blur and an ideal Gaussian differ by
  at most 5-7 levels of 255 across a black-to-white edge for strengths 3-15 (5.8 at
  15) and 11-12 at strengths 1-2.
- `make probe-kawase-metal`: KWin's downsample and upsample shaders run as Metal passes
  match the kawase.hpp model to max 1.9, rms 0.9 levels at strengths 5, 10 and 15.
- `CA::OGL::Context::blur_surface` grows the destination by `ceil(2.8 x radius)`
  per side and intersects it with the source surface; the backdrop's source is its
  capture, clipped to the window. Without `inputNormalizeEdges` (or
  `inputNormalizeEdgesTransparent`) the blur of a layer shorter than 2.8 x radius
  fails outright, in WindowServer and in an own-process `CARenderer` alike; on the
  48 pt panel that is strength 6 and up. `inputHardEdges` only reduces the error.
- `make probe-backdrop-edge` measures the live backdrop configured as the panel's,
  through a 48 pt strip: strengths 3, 5, 10 and 15 measure sigma 7.0, 14.0, 44.5
  and 91.5 for 6.97, 14.79, 43.65 and 89.54, within 6.4 levels of KWin from
  strength 10.
- KWin's `blur.cpp` reads only the blur shape's bounding rect: the screen under it
  is copied at logical size into clamp-to-edge textures, downsampled and upsampled,
  the last pass at device size. `expandSize` only enlarges repaints and shrinks
  opaque regions; nothing outside the rect is sampled. The backdrop likewise reads
  only its layer's bounds (the panel rect), whatever its `marginWidth`, so mak4
  sets no margin.
- `make probe-backdrop-kwin` blurs a structured background through a 48 pt strip
  inside a larger window and compares it with that KWin model of the same pixels
  (max/rms, levels of 255, strengths 5/10/15): `inputNormalizeEdges` 11/4.0,
  22/5.8, 26/8.1; `inputNormalizeEdgesTransparent` 11/3.9, 22/5.8, 28/8.4;
  `inputHardEdges` 45/10, 74/29, 68/33; no key 45/12, 85/38, 102/54. The error
  depends on where the strip's ends fall on the bands (a hard edge at an end gives
  the larger values): normalizing averages what clamp-to-edge repeats. Capture
  scale 1, 0.5 or the panel's changes these by about one level.
- KWin's backgroundcontrast (chain position 21, after the blur) multiplies the
  sRGB-encoded blurred pixels as `tex * (contrast * saturation * intensity)`, the
  translation weighted by alpha; `contrastMatrix` is the same matrix. With the effect
  active Plasma uses `translucent/` SVGs; Oxygen's is a link to the 70%-body
  `widgets/panel-background.svg` that mak4 renders. `make probe-backdrop-contrast`:
  the backdrop applies the matrix on sRGB as KWin does (rms 0.7-3.5 per channel at
  strengths 5 and 15; 59-63 if it were linear light, 57-89 without it).
- `make probe-panel-kwin` compares the live top panel with KWin's blur and contrast
  of the pixels below the panel window, under mak4's Oxygen frame (black at its SVG
  opacities; the SVG has no colour-scheme classes). Away from text and icons the
  body matches to about one level, with Apple's `Menubar` output present or retired
  (`mak4 menubar outputs-retire`). On a dark, unsaturated wallpaper (about
  40/24/20) the contrast step leaves a tint of 4-5 levels, as KWin would. AppKit
  moves a window placed there below the published 48 pt bar, so a test window does
  not reach most of the panel; layer 0 would also count as covering it.
- QuartzCore's backdrop blur (`default.metallib`) downsamples, then runs separable
  `narrow_blur_7` to `narrow_blur_27` kernels; it is not an ideal Gaussian either.
- `make probe-blur-cost` blurs the same noise to the same smoothness, reading the
  panel plus a 150 pt expansion (3448 x 696 px at 2x; KWin reads only the panel)
  and writing only the panel (2848 x 96 px), so it overstates both blurs. Its Kawase
  passes follow KWin's `blur.cpp`, whose shaders, offsets and halfpixel are the
  same in 6.4.6 and 6.8.2. On an M2 per frame:
  strength 5, Core Animation 0.40-0.51 ms and Kawase 0.70-1.09 ms; strength 15,
  0.83-0.93 ms and 1.10-1.17 ms. Without KWin's copy of the background, which
  WindowServer's capture would replace, Kawase takes 0.79-0.86 and 0.90-1.00 ms.
  Kawase is not cheaper. At strength 15, Core Animation with `inputNormalizeEdges`
  on the 96 px-tall window capture takes 0.82-0.91 ms.

1. [ ] **Visual check.** Confirm on the installed panel that the blur at strength 15
   matches KWin's look, including the panel's top and bottom edges.
2. [ ] **KWin's blur in WindowServer.** Only if the Gaussian's edge difference is
   visible: replace the backdrop's `downsample_blur`/`narrow_blur` passes with dual
   Kawase, developed against the same CA::OGL path in an own-process renderer
   first, then admitted and installed in WindowServer with exact restoration.

## SCOPE AND CONSTRAINTS

- Keep WindowServer and the system's non-bar services running. Native Dock service
  replacement is separate work; it must not displace menu-bar retirement.
- Dock-strip/service ownership, wallpaper ownership, other KDE themes and global
  menus in window decorations remain separate workstreams.
- Excluded features: Apple-logo menu, hot corners/settings adapters, widgets,
  clock actions and Finder/Notification Centre clock actions.
- Use KDE source/assets for appearance and exact-build REA for private contracts.
  Validate UUIDs, signatures and instruction bytes; use own-process probes first.
- No app-specific exceptions, autohide workaround or transparency-based shutdown.
  Keep AMFI enabled and preserve browser compatibility.
- Never call CG/SLS client display APIs inside WindowServer. Never use session
  destruction as bar retirement. Check the live panel before state-changing tests
  and restore test state. Current audit/checklist work does not shut anything down.

## SEE ALSO

[Implementation map](research/NOTES.md),
[native menu ownership](research/MENU_BAR_RETIREMENT.md),
[native Space contracts](research/NATIVE_BAR_SPACES.md),
[tray contract](research/TRAY.md), [native analysis](research/REA.md).
