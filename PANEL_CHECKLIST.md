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
- KWin panel blur is visually accepted; Mission Control blur remains native.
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

Contracts: [native ownership](research/MENU_BAR_RETIREMENT.md),
[Space lifecycle](research/NATIVE_BAR_SPACES.md), [tray](research/TRAY.md).

## RETIREMENT

1. [ ] Replace status registration, ordering, assignment, replication and
   wake/recreation handling with windowless items drawn by the panel. Stages,
   priorities and compatibility requirements are in
   [status items](research/STATUS_ITEMS.md#stages).
2. [ ] Retire remaining app-side bar publication and the WindowServer producer;
   prevent recreation on new desktop, fullscreen, display and appearance events.
   See [native menu ownership](research/MENU_BAR_RETIREMENT.md).
3. [ ] Validate retirement and restoration together: no native outputs or slots,
   no producer recreation, preserved settings/order, owner restart recovery and
   exact `mak4 off` restoration.
4. [ ] Measure installed interactions against 50 ms and on/off against 0.5 s each.
   Report password-entry time separately. Cached layout timing alone does not
   establish complete interaction or animation timing.
5. [ ] Verify hosted source placement through Space switches, fullscreen reveal,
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
   routines, Spaces, Mission Control, wallpaper and Launchpad.
2. [ ] **App Dock menus.** The panel talks to the apps itself; the Dock sends
   nothing for it. CopyAppMenu (0x17aed) and DoMenuCommandWithDisplay (0x17af6)
   on each app's Dock callback port are recovered (`make probe-dock-menu`).
   Remaining: live acceptance, and ports for apps without the runtime or with
   sandboxes that cannot reach the host service.
3. [ ] Retire the Dock's tile and window production and its geometry publication
   while keeping the services above; prevent recreation on app launch, Space,
   display and preference changes; restore exactly on `mak4 off`. The frame gate
   (`dock-background frames-retire`) stops the Dock's animation thread; see
   [frame production](research/DOCK_COMPATIBILITY.md#frame-production).
   Minimize completes without the Dock's animation. Remaining: acceptance of
   Mission Control, Spaces, Launchpad and application switching while retired,
   the edge tracking region, main-thread tile creation, then enabling it in
   panel startup.
4. [ ] Serve the remaining client-facing `com.apple.dock.server` routines
   (badges, registration, getters) from the replacement.
5. [ ] Stopping the Dock process requires transferring WindowServer universal
   ownership (wallpaper, Spaces, Mission Control). It needs the
   `com.apple.private.skylight.universal-owner` entitlement, which AMFI rejects
   for mak4-signed binaries unless `amfi_get_out_of_my_way=1` is set.

## PANEL BUGS

1. [ ] **New fullscreen title bars.** Windows made fullscreen after panel startup
   retain Apple's offset. Trace client companion registration and effective
   autohide height; preserve legitimate tile-entry offset limits when applying
   `server-companions.hpp` placement.
2. [ ] **Docked pose after fullscreen.** The host saves the desktop pose and
   invalidates its coverage debounce on entering fullscreen. Returning adopts the
   saved pose directly. `make test-panel-state` covers the transitions; confirm
   the installed panel's first displayed frame live.
3. [ ] **System-catalog window buttons.** Catalogue previews supply regular
   theme buttons. Complete reproducible reversible installation/restoration,
   Small, Mini and HUD sizes, and retire the runtime when catalogues are installed.
4. [ ] **Popup spacing.** Task context menus, Global Menu menus, tray applet
   popups, tray icon menus and Control Center modules attach at one host-computed
   edge. `kdePanel::popupEdge` implements the KDE rules and `panel-items status`
   reports the edge. Remaining: visual acceptance of each popup kind, floating
   and docked.

## KWIN BLUR

Panel blur is visually accepted. The implementation, native contract and probes
are in [the blur reference](research/KWIN_BLUR.md).

1. [ ] **Mission Control blur.** Identify its native producer and KDE overview
   behaviour, then apply KWin blur to that path; the backdrop hook does not cover
   it.
2. [ ] **Live display-encoding comparison.** Update `probe-backdrop-kwin` to model
   captured display-space values rather than sRGB, and validate in a session with
   screen-capture access.

## OPTIMIZATION

Remaining work only, numbered in implementation order. Take straightforward
reductions first; correctness and visual fidelity remain requirements. Do not
benchmark every change or require a significant measured uplift. Keep native
producer retirement as the architectural goal.

1. [ ] **Owner lifetime.** Audit PID-keyed menu/tray content and surviving
   Space-keyed front/pose caches in `src/panel/panel-host.mm`; verify process
   identity, bound caches to live owners and Spaces, and preserve retryable
   publication and cancellation. Do not narrow logical item identities.
2. [ ] **Panel raster memory.** Replace full-width frame artwork with compact
   stretchable or tiled artwork where pixel equivalence is established, covering
   panel and WindowServer consumers and reducing peak transition storage. See
   [panel rasters](research/PANEL_RASTERS.md#compact-artwork).
3. [ ] **WindowServer roots and mutation hooks.** Rework `roots()`, `collect()`,
   `reattach()`, `verify()`, `setName:` and root-class `setSublayers:` together in
   `src/menubar/runtime.cpp`: retain and cheaply validate roots, rediscover on
   change, and avoid per-layer string allocation. This path serves only the
   legacy styled-native-bar mode; confirm that mode's fate first. Never call
   CG/SLS client display APIs from WindowServer.
4. [ ] **Status rendering.** Reduce image-row clearing and full-buffer comparison
   in `status-canvas.c` and `status-pixels.c` while keeping published frames
   immutable and preserving unchanged-frame suppression, failure recovery and
   queue-pressure behavior. Surface reuse needs a proven receiver/queue lifetime;
   unchecked hashes cannot suppress publication. See
   [status items](research/STATUS_ITEMS.md).
5. [ ] **Blur under change.** Restrict KWin passes to compositor damage expanded
   by KWin's expandSize and aligned to 2^iterations texels; verify changing
   content under the panel. See [blur](research/KWIN_BLUR.md).
6. [ ] **Independent fullscreen reveal notifications.** Establish a concrete host
   event contract for fractional reveal, including with native outputs retired,
   with timing, scope, cancellation, restart and Space-switch behavior admitted by
   probe. A non-owning probe that receives no callbacks does not establish
   availability. Preserve the wake-up-only owner path until validated; do not send
   reveal amounts or restore owner-side geometry gates. See
   [Space lifecycle](research/NATIVE_BAR_SPACES.md).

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
   Verify codec/container coverage, image selection, HDR/colour handling, latency,
   memory and negative-cache behaviour before replacing FFmpeg. See
   [media candidates](research/CANDIDATES.md#smaller-media-backend).

## SEE ALSO

[Implementation map](research/NOTES.md), [blur](research/KWIN_BLUR.md),
[native ownership](research/MENU_BAR_RETIREMENT.md),
[Space lifecycle](research/NATIVE_BAR_SPACES.md),
[Dock services](research/DOCK_COMPATIBILITY.md),
[native analysis](research/REA.md).
