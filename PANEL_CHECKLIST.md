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
- Global Menu titles and converted tray items are drawn by the panel from owner
  data; uncovered tray views retain their hosted path.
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
| WindowServer outputs | `outputs-retire` gates the native output creator; panel lifecycle retires/restores outputs | Make the status lifecycle independent of native outputs |
| Height/work area | Server display metric and client visible-frame adapters publish panel height | Verify placement, drag limits, title-bar clearance and notifications after retirement |
| Status registration/cloning | Converted items are unregistered; covered base constructors create no native window or registration | Retire pre-existing model windows; cover subclass constructors and complete ordering, assignment, visibility and restoration without losing settings or actions |
| System menu owners | Control Center and keyboard icons are drawn from state by the panel | Remove retained native model windows; inventory SystemUIServer, Spotlight and AirPlay ownership and preserve required services |
| Fullscreen reveal | Native reveal drives host and companion placement | Cover fullscreen Spaces created after startup, display changes and split-screen tiles |
| Mission Control | Dock alpha transactions fade the panel with native outputs retired | Replace the separate overview blur producer |

Contracts and implementation boundaries:
[native ownership](research/MENU_BAR_RETIREMENT.md),
[Space lifecycle](research/NATIVE_BAR_SPACES.md), [tray](research/TRAY.md).

## RETIREMENT

1. [x] Give the Mission Control fade an output-independent contract. The Dock's
   transaction fades the panel with every native output retired;
   `make test-panel-fade` checks it live.
2. [ ] Replace status registration, ordering, assignment, replication and wake/
   recreation handling with windowless status items drawn by the panel, in the
   stages of [status items](research/STATUS_ITEMS.md#stages): REA and
   fixture, IOSurface transport, owned Oxygen views, input, third-party items,
   Control Center modules, registration, accessibility and ordering, Global Menu
   model windows, system icons from state, removal of interim paths. Preserve
   item APIs, settings, custom views, actions, drag/hold semantics, accessibility
   and owner restart behaviour. Converted slots expose accessibility labels and
   presses. Current priorities are sandboxed pixel/control transport,
   pre-existing model-window retirement, redundant IPC/service work, Global Menu
   anchor retirement and deletion of hosted/context paths. Preserve current
   features; drag and richer accessibility compatibility remain after those
   performance priorities. Plasma Desktop 6.8.2 source is in
   research/local/plasma-6.8.2/plasma-desktop; port its panel containment margins
   and CanFillArea handling before changing the tray's effective thickness.
3. [ ] Retire remaining app-side bar publication and the WindowServer producer;
   prevent recreation on new desktop, fullscreen, display and appearance events.
4. [x] Isolate native styling/suppression commands from the replacement path.
   WindowServer refuses styling while outputs are retired and retirement while
   styling is applied; `mak4` refuses either start over the other.
5. [ ] Validate retirement and restoration together: no native outputs or slots,
   no producer recreation, preserved settings/order, owner restart recovery and
   exact `mak4 off` restoration.
6. [ ] Measure installed interactions against 50 ms and on/off against 0.5 s each.
   Report password-entry time separately. Cached layout timing alone does not
   establish complete interaction or animation timing.
7. [ ] Verify hosted source placement through Space switches, fullscreen reveal,
   Mission Control, popup anchoring and restoration.

## DOCK RETIREMENT

The panel replaces the Dock's tasks, so the Dock is retired the way the menu bar
is: its production stops, not its visibility. Hiding, autohide, transparency or
covering Dock windows do not establish retirement. Services the Dock hosts for
the system (Spaces, Mission Control, wallpaper, Launchpad, app switching) keep
running until a replacement owns them. Contracts are in
[Dock compatibility](research/DOCK_COMPATIBILITY.md).

1. [ ] Inventory the Dock's producers and services against the panel: tile
   production and rendering, Dock windows, animation, geometry publication
   (`SLSSetDockRectWithOrientation`) and reservations, `com.apple.dock.server`
   routines, Spaces, Mission Control, wallpaper and Launchpad. Record which the
   panel replaces and which stay native.
2. [ ] **App Dock menus.** The panel talks to the apps itself; the Dock sends
   nothing for it. The contract is recovered: CopyAppMenu (0x17aed) and
   DoMenuCommandWithDisplay (0x17af6) on each app's Dock callback port
   (`make probe-dock-menu`). Injected apps hand their callback port to the host,
   which builds the task context menu from the app's reply and sends the chosen
   command back. Remaining: live acceptance, and ports for apps without the
   runtime or with sandboxes that cannot reach the host service.
3. [ ] Retire the Dock's tile and window production and its geometry
   publication while keeping the services above; prevent recreation on app
   launch, Space, display and preference changes; restore exactly on `mak4 off`.
4. [ ] Serve the remaining client-facing `com.apple.dock.server` routines
   (badges, registration, getters) from the replacement so apps keep their Dock
   APIs once native production stops.
5. [ ] Stopping the Dock process requires transferring WindowServer universal
   ownership (wallpaper, Spaces, Mission Control). It needs the
   `com.apple.private.skylight.universal-owner` entitlement, which AMFI rejects
   for mak4-signed binaries unless the `amfi_get_out_of_my_way=1` boot argument is
   set.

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
4. [ ] **Popup spacing.** Task context menus, Global Menu menus, tray applet
   popups, tray icon menus and Control Center modules attach at one edge the
   host computes from KDE and publishes to every owner: PopupPlasmaWindow pads
   the anchor to the panel window with margin 0, unless the panel prefers
   floating applets (floating and not covered, Panel.qml), when the applet area
   edge plus `Kirigami.Units.largeSpacing` applies (CompactApplet.qml).
   `kdePanel::popupEdge` implements it; `panel-items status` reports the edge.
   Remaining: visual acceptance of each popup kind, floating and docked.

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

The installed dispatcher and theme controller are `src/mak4.c` and
`src/theme.c`. Remaining replacements, in implementation order:

1. [x] **WindowServer controller.** `src/windowserver.c` replaces the shell
   controller; `mak4-root` admits `build/mak4-windowserver`. Installed on/off
   replaced a stale image, reapplied its height record and restored the bar.
2. [ ] **Single app icons: `src/cmd/appicon.sh`.** The C dispatcher's
   `app-icon` branch executes this script. Move argument parsing and lifecycle
   into C, reusing `appicon-core`, `src/command.h` and the root broker.
   Preserve small/large/match modes, size profiles, bundle IDs and paths,
   default and explicit backups, login-user preparation, privileged writes,
   verification, reset-list handling, refresh and update status 3 as a no-op.
   Check every subcommand, malformed arguments, paths with spaces, failed
   writes and restoration with disposable fixtures before live acceptance.
3. [ ] **Single folder icons: `src/cmd/foldericon.sh`.** The `folder-icon`
   branch executes it. Move dispatch and backup discovery into C, retaining
   `foldericon-core`. Preserve match/canvas fitting, default folder artwork,
   `--for` targets, the explicit-image requirement for other targets, applied
   backup conflict checks, user/root separation, verification, update status
   3 and refresh/restoration. Cover target aliases, argument errors, existing
   backups and partial failure without changing shared-cache ownership.
4. [ ] **Password prompt: `src/askpass.sh`.** Both C elevation and
   `src/cli.sh` supply it as `SUDO_ASKPASS`. Replace it with a native askpass
   executable; keep broker reuse, noninteractive sudo first, cancellation
   and the per-run refusal flag. Objective-C is appropriate only for the Cocoa
   secure-input dialog; keep broker/process logic in C. Preserve sudo's stdout
   contract, keep passwords out of logs and command arguments, and verify
   success, cancellation, no-GUI failure and subsequent broker reuse.
5. [ ] **Shared elevation: `src/cli.sh`.** App-icon and folder-icon scripts
   source it. Reuse C elevation
   instead of porting another copy. Preserve source-checkout build checks,
   the root/UID-derived socket identity, broker argument handling and refused
   authorization behaviour. Remove it after its remaining consumers migrate.
6. [x] **Unused shell copies.** The theme and window-buttons shell copies are
   removed; theme orchestration and `buttons_service()` run in C.
7. [ ] **Shell inside C: `src/report.c:rss()`.** `popen()` runs `/bin/ps`
   through `/bin/sh` when `proc_pidinfo()` cannot read a task, including the
   root helper. Replace the shell with direct spawn/capture in C. Preserve the
   privileged-process fallback, KiB conversion and unavailable-value handling;
   measure invocation counts before claiming a reporting speedup.

Bash remains build/install/test glue: `scripts/install.sh`, asset exporters,
tests and research probes are outside runtime migration. LuaJIT runtime and
process modules already run without Bash and are not replacement candidates.
Keep complete theme application, verification and restoration in on/off;
measure end-to-end latency and child-process counts before and after each port.

## OPTIMIZATION

Source inspection identifies these candidates; speedups require measurement.

The [hot-path worklist](research/STATUS_ITEMS.md#hot-path-worklist) orders the
remaining work: panel raster memory, WindowServer root discovery/name hooks,
status allocation/copy work, task-model/theme/metrics caches and compatible
window snapshots. Reveal uses amount-free owner wake-ups and host-owned amount
reads/window movement; a host-only fractional event source still needs validation.
Popup geometry, tray-child lookup and placement-field comparison are cached.
Retain immutable published surfaces and off-screen discovery where required.
Task artwork now resolves prefixes/margins once, shares integer-keyed cached
images, and skips unchanged per-button frame requests. Task accessibility
arrays follow item revisions; clock accessibility labels follow date/time
content. Activation-only model updates copy only changed selection records;
structural events retain full snapshots and exact comparison. Preview
geometry/metrics remain open.
The legacy mak4 desktop capture/copy producer and per-status-item copy
registries are absent. Hosted source windows/contexts remain retirement work.
Panel raster cache ownership is bounded to 64 MiB/64 entries; WindowServer's
cache is bounded to 8 MiB/eight entries. Blur masks use compact exact repeated
columns with resizable NSVisualEffectView caps. Full-width frame rendering and
warming every gap pose remain. Compact frame artwork and endpoint/in-flight
retention are next;
the existing nonuniform frame cannot use an unverified single contentsCenter.

1. [x] **Production install manifest.** `make production` writes
   `build/.production-manifest`; the installer copies only those entries. Probes,
   benchmarks and test dylibs stay in `build/`, so earlier development builds do
   not change installed contents.
2. [ ] **Runtime orchestration.** Complete the C replacements listed above;
   use native process APIs for identity checks, readiness and termination.
   Panel spawning, readiness, PID-record checks, termination and legacy
   preview cleanup use `src/panel-process.lua` through LuaJIT FFI to libproc/libc.
   Status-owner discovery, hosting and restoration use `src/status-owners.lua`:
   top-windows output, libproc executable paths and concurrent posix_spawn
   children, with no `ps`/`awk`/`sort` pipeline or Bash job fan-out.
   The main dispatcher, theme controller and window-buttons service are C;
   remaining shell boundaries are listed under runtime language migration.
   Preserve birth-time validation,
   elevation, status output and restoration; measure on/off latency.
3. [x] **Cache filename validation.** `iconcache.hpp` checks the fixed UUID
   length, dashes and uppercase hex directly; `<regex>` is no longer included.
4. [x] **Icon workers.** Workers start one per queued job up to four, so an empty
   or single-job batch stays serial. The pool never exceeds four.
5. [x] **Asset installation.** Runtime artwork totals 54 MiB. Installation removes
   `assets/sources` (4.2 MiB) and the asset build scripts, which stay in the
   checkout. All runtime icon sizes are retained.
6. [ ] **Blur under change.** Damage under the panel re-runs KWin's passes over
   the whole backdrop (2848x96 px). Run them over the compositor clip expanded
   by KWin's expandSize and aligned to 2^iterations texels, so the pixels inside
   the clip are unchanged ([blur](research/KWIN_BLUR.md)); measure blur cost per
   frame with a probe window updating under the panel.
7. [ ] **panel-items memory.** Its footprint is 26 MB at idle (`footprint`, not RSS).
   Replace growable containers with fixed caps where the domain is bounded (at
   most 32 pinned applications) and drop caches the panel no longer reads;
   measure footprint before and after.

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
- Global menus in window decorations are a separate workstream.
- Apple-logo menus, hot corners, widgets and clock actions are excluded.

## SEE ALSO

[Implementation map](research/NOTES.md), [blur](research/KWIN_BLUR.md),
[native ownership](research/MENU_BAR_RETIREMENT.md),
[Space lifecycle](research/NATIVE_BAR_SPACES.md), [native analysis](research/REA.md).
