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
- [x] Tray roots supply live hosted surfaces; WindowServer delivers input to the
  source at its slot, so popups anchor to it. Integrated tray copies are live layers.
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
| WindowServer menu-bar outputs | Seven native `Menubar` outputs remain in normal operation; mak4 owns separate composed output windows. `research/tools/windowserver outputs-retire` gates creation into the native null-output branch and rebuilds every menu Space; `panel on` and `panel off` retire and restore it every time. Live, its companion placement reveals fullscreen title bars under the panel on real pointer-at-top (`outputs-trace`); WindowServer answers menu-bar visibility from the reveal, so status-item popups open (`server-visibility.hpp`) | Give the overview fade and the status lifecycle an output-independent contract |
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
9. [ ] Recheck installed performance: interactions at most 50 ms; mak4 on and off
   at most 0.5 s each, with password-entry time reported separately. Measured now:
   icon-theme restore 0.9 s and cold apply 3.0 s (the per-target bash loop in
   src/cmd/oxygen-theme.sh and verify), panel on about 1.8 s (four sequential
   WindowServer requests, Global Menu injection, spawns), panel off 0.5 s, Finder
   preferences relaunch 0.2 s. Cached layout
   timing is not complete animation or interaction timing.

## PERL AND PYTHON REPLACEMENT

Project-owned tools use LuaJIT, Bash or native code. REA itself and its packages
remain upstream code under ignored `research/local/rea`. The project-written
`research/tools/rea`, `rea-session`, `rea-swiftc`, `rea-control-center` and
`reverse` are LuaJIT wrappers, not upstream REA files.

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
7. [x] **Final dependency audit.** Project scripts, including the REA wrappers,
   have no Perl or Python interpreter dependency. `make test-research-tools` checks
   UUID validation, JSON, process supervision and the read-only MCP session contract.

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

## HOSTED INPUT

1. [x] **Separate input from composition.** The own-panel
   [mirror probe](research/HOSTED_INPUT.md) retains its hosted content at system
   alpha zero and receives native input in the source, with no slot clicks.
   Client alpha remains one; the source adds no composed output.
2. [ ] **Native source placement.** Tray frames are pushed without replies on
   layout changes; tagged sources sit over their slots and receive native input.
   Tray and Global Menu sources make no synchronous placement requests, and the
   host relays no pointer events. Cover Space switches, fullscreen reveal, Mission
   Control, popup anchoring and restore live.
3. [x] **Panel lifecycle.** Panel startup enables hosted input; restoration disables
   it after source owners retire.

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
4. [ ] **plasmarc.** Read the theme's `[BlurBehindEffect]` and `[AdaptiveTransparency]`
   settings instead of Oxygen's values.
5. [ ] **Icon themes.** Look up tray, task and folder icons through the
   freedesktop icon theme rules (`index.theme`, `Inherits`, sizes, scalable,
   symbolic) instead of fixed `oxygen-icons` paths. `themes/*.tsv` names icons by
   standard name.
6. [ ] **Window buttons.** Oxygen's decoration is C++ that `src/buttons/export.cpp`
   reproduces; Breeze's is separate code. Aurorae decorations are SVG and are
   the generic path; other compiled decorations each need a port.

## KWIN BLUR

KWin 6.8 blurs behind a panel with dual Kawase (BlurStrength 1-15, default 15); its
onscreen pass multiplies the result by a saturation matrix (Saturation 100-500,
default 150), and a noise pass adds `rand() % NoiseStrength` levels (0-14, default 5).
KWin 6.8 has no backgroundcontrast effect: Plasma still sends Oxygen's `[ContrastEffect]`
values (contrast 0.3, intensity 0.5, saturation 1.9), and nothing receives them. mak4's
panel names its backdrop's `gaussianBlur` filter `mak4-kawase-<strength>-<noise>`,
follows it with KWin's saturation `colorMatrix`, and captures at device scale with no
margin, inside the panel's one window per Space (config keys `blurStrength`,
`saturation`, `noiseStrength`). `mak4 panel on` turns on WindowServer's Kawase hook
(`research/tools/windowserver kawase-on`, `src/menubar/server-kawase.mm`), which renders that filter
with KWin's passes and noise; without the hook WindowServer draws a Gaussian of the same
width (`blurSigma`, `inputNormalizeEdges`) with the same matrix. `mak4 panel off` runs
`kawase-off`, and `kawase-status` reports whether QuartzCore's entry points hold their
original instructions.

- The hook admits QuartzCore 5b8ceda1-6957-3595-9775-333dde684699 and the first four
  instructions of `GaussianBlurFilter::render`, `CA::OGL::Context::blur_surface`,
  `Context::array_flush`, `MetalContext::stop_encoders`, `KeyValueArray::get_float_key`,
  `MetalContext::create_surface` and `Context::release_surface`. Both entry points
  branch to the runtime through a private copy of their code page. `render` marks its
  surface when the filter's name carries the prefix; `blur_surface` takes only that
  surface. It encodes KWin's copy, downsample, upsample and onscreen passes on
  QuartzCore's command buffer. The passes read the capture and draw into a surface
  from QuartzCore's own pool, created with the flags QuartzCore gives its blur
  surfaces. QuartzCore then composes that surface with radius 0, its own clip, blend
  and opacity, and the surface returns to the pool when `blur_surface` returns.
  QuartzCore keeps a backdrop's capture across frames and recaptures only damage
  dilated by Apple's radius, so the capture is never written, copied or swapped.
  The level textures are kept across frames, four sizes per command queue. A region
  too small for the last level (`qRound(size / 2^i)` empty) stays unblurred, as KWin's
  allocation failure leaves it. `kawase-trace` lists each backdrop's rects, scale,
  surface flags, result surface and outcome. Every other blur keeps QuartzCore's
  Gaussian: in the live session the passive hook counted only the panel's filter
  among those it saw.
- `textures[0]` is the region at logical size (`BlurParams` radius / `inputRadius`
  gives the texels per point), each level `qRound(size / 2^i)`, the last pass at device
  size, as in `blur.cpp`. KWin blurs its render target in its output's blending
  encoding, whatever the colour description, so the passes run on WindowServer's
  display-space values (Context+0x98) as they are, in the pixel format of QuartzCore's
  blur surfaces (BGRA10_XR on the built-in display). The copy is one bilinear sample
  clamped to the source region. The last pass applies the fused saturation matrix
  (`BlurParams`+0x10) and adds the noise; on a normalized format the blur is clamped
  first, as KWin's framebuffer stores it, and a float format keeps values past 1. The
  noise texture is `ensureNoiseTexture`'s: 256 x 256 `rand() % NoiseStrength` after
  glibc `srand(msec)`, repeating, indexed by the framebuffer pixel (KWin's
  `gl_FragCoord` counts from the bottom; the field is random either way).
- `make probe-kawase-hook` runs the same compiled hook in an own-process
  `CARenderer`: off, passive and on with unmarked filters, and after removal, the
  output equals QuartzCore's (max 0). Marked filters with noise 0 match KWin's pipeline
  to max 1, rms 0.12-0.31 at strengths 1, 5, 10 and 15 at 1x and 2x. On a Display P3
  half-float target they match KWin of the target's own values to max 0.6, rms 0.36.
  Noise 5 adds 0-4 levels, mean 2.00. Moving a layer under the backdrop inside a
  partial redraw matches a full redraw to max 1.
- `make probe-backdrop-kwin` blurs a coloured, structured background (an sRGB window)
  through a 48 pt strip inside a larger window. KWin's blur and saturation (NoiseStrength
  0) run on the sRGB encoding of the captured background, and the result, converted to
  the display's space, is compared with the screen's own display-space pixels (R, G, B,
  max/rms levels of 255, strengths 1/5/10/15). With the hook on, the panel's
  configuration measures 1.5/0.44, 1.6/0.40, 1.5/0.39 and 1.6/0.44, and the blur alone
  1.2/0.32, 1.4/0.37, 1.3/0.36 and 1.2/0.41. QuartzCore's Gaussian with
  `inputNormalizeEdges` and no matrix measures 28/3.0, 35/6.7, 25/7.6 and 27/7.7. The
  screen holds display-space values at the framebuffer's precision; read back as 8-bit
  sRGB, saturated colours at the sRGB gamut edge move by several levels (sRGB 8, 185, 60
  reads back 11, 185, 60), so the comparison is made in display space. These figures
  predate blurring in the display encoding, which this model does not follow (item 4).
- `make probe-kde-screenshot SHOT=... WALL=...` places the wallpaper as Plasma's
  default (scaled and cropped) under a Plasma screenshot and models the panel from the
  6.8.2 source: blur at strength 15, Saturation 150, mak4's Oxygen frame, no noise. On
  the two screenshots in `research/realkde` it differs by rms 1.4 (max 4.5 and 5.3).
  With Oxygen's 6.4 contrast step instead the difference is rms 20.
- The hook's passes take 0.86 ms of GPU time per blur on the 2848 x 96 px panel at
  strength 15 (BGRA10_XR, session mean of 182). This is from the first pass's start to
  the last pass's end, which can include other GPU work (M2, stage-boundary
  timestamps, `kawase-status`). No texture is allocated or copied per frame.
- `make kawase-sigma`: at equal width, KWin's blur and an ideal Gaussian differ by
  at most 5-7 levels of 255 across a black-to-white edge for strengths 3-15 (5.8 at
  15) and 11-12 at strengths 1-2.
- `make probe-kawase-metal`: KWin's downsample and upsample shaders run as Metal passes
  match the kawase.hpp model to max 1.9, rms 0.9 levels at strengths 5, 10 and 15.
- `CA::OGL::Context::blur_surface` grows the destination by `ceil(2.8 x radius)`
  per side and intersects it with the source surface; the backdrop's source is its
  capture, clipped to the window. Without `inputNormalizeEdges` (or
  `inputNormalizeEdgesTransparent`) the Gaussian of a layer shorter than 2.8 x radius
  fails outright, in WindowServer and in an own-process `CARenderer` alike; on the
  48 pt panel that is strength 6 and up. `inputHardEdges` only reduces the error.
- `make probe-backdrop-edge` measures the live Gaussian backdrop through a 48 pt
  strip: strengths 3, 5, 10 and 15 measure sigma 7.0, 14.0, 44.5 and 91.5 for 6.97,
  14.79, 43.65 and 89.54, within 6.4 levels of KWin from strength 10.
- KWin's `blur.cpp` reads only the blur shape's bounding rect: the screen under it
  is copied at logical size into clamp-to-edge textures, downsampled and upsampled,
  the last pass at device size. `expandSize` only enlarges repaints and shrinks
  opaque regions; nothing outside the rect is sampled. The backdrop likewise reads
  only its layer's bounds (the panel rect), whatever its `marginWidth`, so mak4
  sets no margin.
- With the blur effect active, libplasma 6.8 selects the `translucent/` SVGs
  (`ThemePrivate::updateKSvgSelectors`, keyed on the blur effect); Oxygen's is a link
  to the 70%-body `widgets/panel-background.svg` that mak4 renders.
- `make probe-panel-kwin` compares the live top panel with KWin 6.8's blur and
  saturation of the pixels below the panel window, under mak4's Oxygen frame (black at
  its SVG opacities; the SVG has no colour-scheme classes). With the hook on, away from
  text and icons the body is 0-2 levels above the noiseless model, within KWin's noise
  of 0-4 levels. AppKit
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
2. [x] **KWin's blur in WindowServer.** The Kawase hook renders the panel's backdrop
   with KWin 6.8's passes in the display encoding, saturation and noise, and restores
   QuartzCore's instructions when off.
3. [ ] **Mission Control blur.** Mission Control visibly blurs with Apple's blur, not
   KWin's, while the hook is on. `kawase-trace` lists only backdrops that reach
   `blur_surface` marked by `GaussianBlurFilter::render` after `emit_filter`'s backdrop
   callers; Mission Control's blur takes another path (unidentified: a content blur,
   another filter type or another caller). Identify that producer and how KDE's
   overview blurs its background before replacing it.
4. [ ] **Live probe in the display encoding.** `make probe-backdrop-kwin` still runs
   KWin's model on the sRGB encoding of the background. Model it on the screen's
   display-space values instead, as `probe-kawase-hook` does for its P3 target. From
   this session it measured 90/37 at strength 15 with both the current hook and the
   previous one, so it was not reading the blurred strip (Screen Recording or a
   covering window); rerun it from a session that can capture the screen.

## OPEN ISSUES

1. [x] **Active task on Space switch.** The Task Manager's highlight over the front
   app uses the host's per-Space front record, including grouped process IDs, without
   waiting for Workspace activation. Space changes preserve the destination record
   until an application activation updates it. The highlight delay is no longer
   observed live; its causal connection to this change is not established.
2. [x] **Blur leaving fullscreen.** The dark-to-light transition is no longer observed
   live; its causal connection to the appearance changes is not established. Appearance
   coverage is filtered by each panel's Space; inactive panels retain their opacity,
   and a Space change settles opacity without a fade.
3. [ ] **Fullscreen title bar under the panel.** A revealed fullscreen title bar
   (close, minimize, zoom) clears the panel only for windows already fullscreen when
   the panel started; a window made fullscreen afterwards keeps Apple's offset. Apply
   the companion placement (src/menubar/server-companions.hpp) to fullscreen Spaces
   created later. The native maximum offset is the maximum of tile-entry offsets
   supplied by the client companion registration, not an output-creation field.
   Trace the new window's registration and effective autohide height before changing
   that limit; preserve legitimate client offsets.
4. [ ] **Window buttons from the system catalogs.** make preview-button-catalog
   shows 14 pt Oxygen buttons drawn from patched catalog copies (title bars take the
   opposite colour set, unfocused windows the dark one). Remaining: a reproducible,
   reversible install and restore of the twelve SystemAppearance catalogs (needs
   Authenticated Root disabled from Recovery), Small, Mini and HUD frame sizes, and
   retiring the window-buttons runtime when the catalogs are installed.
5. [ ] **Docked pose after fullscreen.** Returning from fullscreen to a desktop
   whose window touches the panel briefly shows a floating panel before it docks.
   Fullscreen has no active desktop docking owner; entering it saves the previous
   desktop's pose and invalidates its pending coverage debounce. Returning restores
   that pose directly. `make test-panel-state` checks the host without live windows.
   Remaining: confirm the installed panel's first frame on a live fullscreen switch.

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
