# MAK4-PANEL(7)

## NAME

mak4-panel - replacement functionality and remaining panel work

## DESCRIPTION

The panel owns one composition per native menu Space: background, tasks, global
application menu, hosted tray content and clock. Native menu-bar retirement is
incomplete. Retirement requires stopping native output production, registration
and recreation while keeping WindowServer and general system services running.
Hidden views, transparency and covering native output do not establish retirement.

Current functionality:

- The host owns docking geometry, animation and each desktop's saved pose.
- App menus reuse native models and actions with replacement labels and tracking.
- Menus and tray items expose live hosted layers; source frames match their slots.
- WindowServer publishes the configured panel height.
- Fullscreen reveal and Mission Control fade follow native events.
- Task highlights follow each Space's front-app record.
- KWin panel blur is visually accepted. Mission Control blur remains native.
- Installed on/off/status commands and native restoration are implemented.

## NATIVE OWNERSHIP

| Boundary | Current implementation | Remaining work |
|---|---|---|
| AppKit title windows | Admitted runtimes retire native title-window producers | Verify launch/relaunch, menu/display changes and owners unavailable to injection |
| AppKit publication/presentation | Native menu data, actions and reveal machinery are reused | Separate required data/actions from native bar publication and recreation |
| WindowServer outputs | `outputs-retire` gates the native output creator; panel lifecycle retires/restores outputs | Make status lifecycle and overview fade independent of native outputs |
| Height/work area | Server display metric and client visible-frame adapters publish panel height | Verify placement, drag limits, title-bar clearance and notifications after retirement |
| Status registration/cloning | Original native registrations coexist with hosted content | Replace ordering, assignment, cloning, visibility, wake and recreation without losing settings or actions |
| System menu owners | Control Center and input-source content are hosted | Retire native producers; inventory SystemUIServer, Spotlight and AirPlay ownership and preserve required services |
| Fullscreen reveal | Native reveal drives host and companion placement | Cover fullscreen Spaces created after startup, display changes and split-screen tiles |
| Mission Control | Dock alpha transactions drive the panel fade | Prove output-independent fade and replace the separate overview blur producer |

Contracts and implementation boundaries:
[native ownership](research/MENU_BAR_RETIREMENT.md),
[Space lifecycle](research/NATIVE_BAR_SPACES.md), [tray](research/TRAY.md).

## RETIREMENT

1. [ ] Give the Mission Control fade an output-independent contract.
2. [ ] Replace status registration, ordering, assignment, replication and wake/
   recreation handling. Preserve item APIs, settings, custom views, actions,
   drag/hold semantics, accessibility and owner restart behaviour.
3. [ ] Retire remaining app-side bar publication and the WindowServer producer;
   prevent recreation on new desktop, fullscreen, display and appearance events.
4. [ ] Isolate native styling/suppression commands from the replacement path.
5. [ ] Validate retirement and restoration together: no native outputs or slots,
   no producer recreation, preserved settings/order, owner restart recovery and
   exact `mak4 off` restoration.
6. [ ] Measure installed interactions against 50 ms and on/off against 0.5 s each.
   Report password-entry time separately. Cached layout timing alone does not
   establish complete interaction or animation timing.
7. [ ] Verify hosted source placement through Space switches, fullscreen reveal,
   Mission Control, popup anchoring and restoration.

## PANEL BUGS

1. [ ] **New fullscreen title bars.** Windows made fullscreen after panel startup
   retain Apple's offset. Trace client companion registration and effective
   autohide height; preserve legitimate tile-entry offset limits when applying
   `server-companions.hpp` placement.
2. [ ] **Docked pose after fullscreen.** The host saves the desktop pose and
   invalidates its coverage debounce on entering fullscreen. Returning adopts the
   saved pose directly. `make test-panel-state` covers the state transitions;
   confirm the installed panel's first displayed frame live.
3. [ ] **System-catalog window buttons.** Catalogue previews supply regular Oxygen
   buttons. Complete reproducible reversible installation/restoration, Small,
   Mini and HUD sizes, and retire the runtime when catalogues are installed.

## KWIN BLUR

Panel blur is visually accepted. The implementation and regression probes are in
[the blur reference](research/KWIN_BLUR.md).

1. [ ] **Mission Control blur.** Identify its native producer and KDE overview
   behaviour, then apply KWin blur to that path. The current backdrop hook does
   not cover it.
2. [ ] **Live display-encoding comparison.** Update `probe-backdrop-kwin` to model
   captured display-space values rather than sRGB, and validate in a session
   with screen-capture access.

## RUNTIME LANGUAGE MIGRATION

1. [ ] Replace installed Bash orchestration and service lifecycle scripts with
   LuaJIT. Preserve arguments, status output, elevation, load order, process
   birth-time checks and restoration. Bash remains build/install/test glue.
2. [ ] Prefer C or Objective-C for native work. C++/Objective-C++ require a
   significant advantage for the specific use case.

## OPTIMIZATION

Source inspection identifies these candidates; speedups require measurement.

1. [ ] **Production install manifest.** Replace the build-directory scan with an
   explicit production file list. Exclude probes, benchmarks and test dylibs;
   make installed contents independent of earlier development builds.
2. [ ] **Runtime orchestration.** Move Bash lifecycle and command logic to LuaJIT;
   use native process APIs for identity checks, readiness and termination.
   Panel spawning, readiness, PID-record checks and termination use
   `src/panel-process.lua` through LuaJIT FFI to libproc/libc. Other services,
   status-owner discovery and the main dispatcher still need migration.
   Preserve birth-time validation,
   elevation, status output and restoration; measure on/off latency.
3. [ ] **Cache filename validation.** Replace the per-call C++ regex in
   `iconcache.hpp` with fixed-format UUID validation and remove its regex header.
4. [ ] **Thumbnail subprocesses.** Profile video fallback frequency and the cost
   of ffprobe, ffmpeg and PNG encode/decode. Evaluate a C interface returning
   pixels while preserving codec coverage and negative-cache behaviour.
5. [ ] **Finder cache eviction.** Measure full-map victim scans and queued-job
   scans at the 4,096-entry limit; use indexed eviction/work tracking if material.
6. [ ] **Icon workers.** Cap workers at the job count and use a serial path for
   small batches. Consider pool reuse only after measuring repeated workloads.
7. [ ] **Asset installation.** Audit required icon sizes and build-only inputs;
   evaluate smaller installation profiles without losing runtime artwork.
8. [ ] **Shared C++ utilities.** Measure binary size and compile time before
   extracting filesystem, cache and image helpers into narrow C modules.
   Keep Cocoa integration in Objective-C and GPU rendering native.

## KDE THEMES

1. [ ] Select Plasma theme, icon theme and colour scheme through build variables;
   use role-based asset paths while keeping current configuration keys working.
2. [ ] Complete FrameSvg tiling, stretched borders and insets from KSvg; verify
   Breeze, Breeze Light and Breeze Dark exports.
3. [ ] Read theme colours, with the selected colour scheme as fallback.
4. [ ] Read `BlurBehindEffect` and `AdaptiveTransparency` from the selected theme.
5. [ ] Resolve icon names through freedesktop inheritance, size and symbolic rules.
6. [ ] Support decoration artwork beyond the Oxygen exporter; Aurorae is the
   generic SVG path, while compiled decorations require their own rendering code.

## MEDIA FALLBACK

1. [ ] Evaluate a smaller local thumbnail backend using disposable fixtures.
   Verify codec/container coverage, image selection, HDR/colour handling,
   latency, memory and negative-cache behaviour before replacing FFmpeg.
   The detailed proposal is in [media candidates](research/CANDIDATES.md#smaller-media-backend).

## SCOPE

- Keep WindowServer and non-bar system services running.
- Use admitted-build REA and own-process probes for private contracts.
- Never call CG/SLS client display APIs inside WindowServer.
- Preserve existing windows/settings and restore test state.
- No app-specific exceptions or transparency-based producer shutdown.
- Dock service ownership, wallpaper ownership and global menus in window
  decorations are separate workstreams.
- Apple-logo menus, hot corners, widgets and clock actions are excluded.

## SEE ALSO

[Implementation map](research/NOTES.md), [blur](research/KWIN_BLUR.md),
[native ownership](research/MENU_BAR_RETIREMENT.md),
[Space lifecycle](research/NATIVE_BAR_SPACES.md), [native analysis](research/REA.md).
