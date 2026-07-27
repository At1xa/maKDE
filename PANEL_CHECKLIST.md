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
   remaining stages of [status items](research/STATUS_ITEMS.md#stages): sandboxed
   transport, model-window retirement, remaining third-party content, tray
   containment geometry, owner/state work, Global Menu anchors, interim-path
   cleanup and compatibility acceptance. Preserve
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
2. [x] **Single app icons: `src/icons.c`.** The `app-icon` branch runs
   `build/appicon-core` through the C root broker. It preserves small/large/match
   modes, size profiles, bundle IDs and paths, default and explicit backups,
   login-user preparation, privileged writes, verification, reset-list handling,
   refresh and update status 3 as a no-op.
3. [x] **Single folder icons: `src/icons.c`.** The `folder-icon` branch runs
   `build/foldericon-core`. It preserves match/canvas fitting, default folder
   artwork, `--for` targets, the explicit-image requirement for other targets,
   applied backup conflict checks, user/root separation, verification, update
   status 3 and refresh/restoration.
4. [ ] **Password prompt: `src/askpass.sh`.** C elevation supplies it as
   `SUDO_ASKPASS`. Replace it with a native askpass executable; keep broker
   reuse, noninteractive sudo first, cancellation and the per-run refusal flag.
   Objective-C is appropriate only for the Cocoa secure-input dialog; keep
   broker/process logic in C. Preserve sudo's stdout contract, keep passwords
   out of logs and command arguments, and verify success, cancellation, no-GUI
   failure and subsequent broker reuse.
5. [x] **Shared elevation: `src/cli.sh`.** Removed. App and folder icons reuse
   C elevation with the root/UID-derived socket identity, broker argument
   handling and refused authorization behaviour.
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

Remaining work only, numbered in implementation order. Take straightforward
reductions first; correctness and visual fidelity remain requirements. Do not
benchmark every change or require a significant measured uplift. Use targeted
measurement when it resolves an implementation choice; report only verified
performance claims. Keep native producer retirement as the architectural goal.

1. [ ] **Preview and clock metrics.** Cache resolved geometry and metrics in
   `src/panel/preview.mm` across intrinsic sizing and layout. Invalidate from
   size, surface configuration, font, locale and content changes. Avoid duplicate
   layout calculations and unnecessary clock drawing rebuilds. Preserve
   intrinsic sizing, resizing and accessibility values.
2. [ ] **Retained state and transient allocations.** Check owner churn,
   replacement, restart and PID reuse for other retained state. Reduce remaining
   placement dictionaries/boxing in `src/panel/source-layout.m` where useful.
   Drop unused caches and use compact storage only where bounds are established.
   Check current cleanup paths before claiming growth; preserve retryable
   publication and cancellation. Do not narrow logical item identities.
3. [ ] **Window snapshots.** Review `src/menubar/native-menu-frames.hpp`,
   frame refresh and coverage in `src/panel/panel-host.mm`,
   `src/panel/fade-sources.m` and background coverage. Share compatible snapshots
   within an event batch or query exact window IDs. Preserve off-screen native
   discovery and ownership validation; do not globally use OnScreenOnly.
   Keep coverage invalidation separate from reveal movement. Preserve
   registration/removal, Space/display changes and failed-validation recovery.
4. [ ] **Panel raster memory.** In `src/menubar/panel-image.cpp`,
   `panel-background.hpp`, `runtime.cpp` and the underlying theme renderer,
   replace full-width translucent/opaque frame artwork with compact stretchable
   or tiled artwork where pixel equivalence is established. Cover panel and
   WindowServer consumers; retain necessary endpoint/in-flight poses instead
   of warming every gap pose. Preserve exact corners, borders, tiling, masks,
   scale, opacity and theme semantics. A single contentsCenter is not admitted
   for the current nonuniform frame. Verify transition behavior and pixel
   equivalence; use retained-byte and physical/dirty-memory checks when choosing
   the representation. See [panel rasters](research/PANEL_RASTERS.md).
5. [ ] **WindowServer roots and mutation hooks.** Rework `roots()`, `collect()`,
   `reattach()`, `verify()`, `setName:` and root-class `setSublayers:` handling in
   `src/menubar/runtime.cpp` together. Retain discovered roots and validate them
   cheaply; rediscover on display/context changes or failed validation. Compare
   native strings without a std::string allocation per visited layer. Use cheap
   identity/type gates with native equality fallback; names are not guaranteed
   to be interned. Avoid unnecessary reattachment scheduling. Establish the real
   tree-depth bound before reducing 40. Preserve replacement and temporary
   absence recovery. Never call CG/SLS client display APIs from WindowServer.
6. [ ] **Status rendering.** Review `src/menubar/status-view.m`,
   `status-pixels.c` and per-entry publication state in `status.mm`. Reduce
   surface/context allocation, clearing and full-buffer comparison while keeping
   published frames immutable. Owner and host IOSurface references share backing
   storage. Reuse requires a proven receiver/queue lifetime or acknowledgement
   contract; do not blindly alternate two surfaces. Pooling, dirty regions or
   hash-assisted exact comparison are options; unchecked hashes cannot suppress
   publication. Preserve unchanged-frame suppression, failure recovery,
   queue-pressure behavior and idle behavior.
7. [ ] **Runtime orchestration.** Complete the C replacements listed under
   runtime language migration. Use native process APIs for identity checks,
   readiness and termination. Preserve birth-time validation, elevation, status
   output and restoration; keep runtime scripts in LuaJIT where still needed.
8. [ ] **Blur under change.** Restrict KWin passes to compositor damage expanded
   by KWin's expandSize and aligned to 2^iterations texels. Preserve pixels inside
   the clip and verify changing content under the panel. See
   [blur](research/KWIN_BLUR.md).
9. [ ] **Independent fullscreen reveal notifications.** Investigate a concrete
   host event contract for fractional reveal, including with native outputs
   retired. Establish timing, scope, cancellation, restart and Space-switch
   behavior with an admitted-build probe. A non-owning probe receiving no
   callbacks does not settle availability. Preserve the wake-up-only owner path
   until a replacement is validated; do not send reveal amounts or restore
   owner-side geometry gates.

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
