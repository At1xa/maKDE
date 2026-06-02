# Remaining work

## FOR GPT — CONTINUE FROM HERE (handoff from Claude, Oct 31)

Branch `menubar-replacement`. Current architecture is in research/NOTES.md.
Always: `make test AUTO_INSTALL=0`, then `make install`, then `git commit` (user asked for commits).
User runs the installed `mak4`, never `./mak4`.

### Nov 1 — whole-panel composition refactor
- User requires one monolithic panel: tasks, background, menu, tray and clock must
  share geometry and animation. Per-owner animation placement was removed.
- Each per-Space native window now has a fixed envelope for all nine KDE floating
  poses. One body-local composition holds tasks/clock and remote menu/tray views.
  `layoutPanels` applies artwork and body geometry in one disabled-actions transaction.
  `animatePanel` only uses cached data; no topology/coverage queries or owner IPC.
  Its next tick is scheduled before the graphics commit, avoiding an extra delay
  after each frame. General measurement handles owner/lifecycle changes separately.
- Menu sources no longer consume menu-layout notifications or overwrite their
  interaction anchor from an independently computed screen frame. Tray producers
  receive dimensions and lifecycle in local coordinates. Forwarded input carries
  composed screen geometry; host endpoint message 5 supplies popup anchors on demand.
  Existing forwarded events already carry the anchor, avoiding an extra round trip.
- Clock text has a small cached backing under the shared body. The tasks/clock
  container no longer reallocates a full-width text bitmap on every gap change.
  Menu hit regions exclude transparent source padding so tray/task input passes through.
- Artwork cache grew from 8 to 64 bounded entries: nine poses require 27 images
  (translucent, opaque, mask) per display size/scale. `Background::prepare` warms
  them at setup. Cache-retention and eviction tests cover the new working set.
- Tests exercise whole-composition geometry and popup anchors in both directions,
  fixed native envelopes, and absence of coverage invalidation on animation.
  `MAK4_PROFILE_PANEL=1` logs background/content/remote/drawing/commit durations;
  status reports live animationFrames and maximum complete-frame duration.
  Earlier sub-millisecond cached-layout measurements were not full animation cost:
  profiling showed graphics commits dominate changed poses (roughly 7–20 ms here).
- Final `make test AUTO_INSTALL=0`, `make test-panel-host AUTO_INSTALL=0`, installation
  and installed `mak4 panel on` passed. Live status after reload: 9 animation updates,
  maximum complete animation frame 14.126 ms, six hosted tray layers and selected menu.
  The complete composition pose test measured 18.79 ms maximum including commits.
  Visual acceptance of the new composition remains with the user.

### Oct 31 continuation — docking animation
- Follow-up: user reported lag and a displaced clock. Clock contentBottom was updated only
  when contentHeight changed; animated gaps preserve height. It now updates every layout,
  with drawing and accessibility sharing Renderer::contentFrame. Preview tests cover eight
  padding positions in both directions with constant body/content height.
- Removed coverage invalidation from tray layout callbacks and menu/tray surface/width
  announcements. Background geometry updates reuse the host's cached coverage rather than
  calling applyAppearance's querying overload. Desktop animation no longer performs native
  fullscreen/reveal/active-Space queries per output. Host test verifies layout does not
  invalidate coverage; twelve cached layouts measured a maximum of 0.85 ms in this run.
- User confirmed fading is fixed. Preserved the unfinished Stationary-only Space binding,
  parent-Space fade registration, endpoint ownership guard and overview geometry tests.
- Implemented 200 ms floatingness animation, InCubic docking / OutCubic floating, restarting
  from the current value on reversal. Geometry uses round(8*f), with constant body thickness.
  Host updates the existing artwork/window only when the rounded gap changes; menu owners
  receive fractional floatingness and tray owners receive moving screen coordinates.
- Source checked directly: KDE plasma-desktop v6.4.6 desktoppackage/contents/views/Panel.qml
  lines 46–57, 135–138; plasma-workspace v6.4.6 shell/panelview.cpp updateFloating().
- `make test AUTO_INSTALL=0`, `make test-panel-host AUTO_INSTALL=0`, and the additional
  menu-background animation/window-and-layer-retention checks pass. `make install` passed.
  Visual acceptance of docking/undocking and interrupted transitions remains with the user.

### Rules the user enforces
- Use REA (research/tools/reverse, lldb on the admitted builds) for native behaviour; never guess.
  Verify a design's key premise with the smallest live probe BEFORE building on it (the
  "KDE inside WindowServer's bar" attempt failed for skipping this; see NATIVE_BAR_SPACES.md "Result").
- No app-specific code or exclusions. Replace Apple components; never skin/hide/make transparent.
- bash/C/C++/ObjC++ only. KDE 6 + Oxygen visuals from KDE source.
- Speed budget: interactions ≤ 50 ms; `mak4 on`/`off` under 1 s (now ~1.2 s on, ~0.7 s off).
- Never call CG/SLS client display APIs inside WindowServer (crashed it once).
- Before any live command that changes state, check `pgrep -fl "panel-items panel"` (Claude once
  ran a restore on a live panel by mistake).

### Done this round (untested live unless noted)
- `mak4 on/off/status`: one password dialog (src/askpass.sh, elevate_once), ms timings with
  `phases` and `panel phases` lines, parallel panel steps, parallel app menus (title-controller.mm
  dispatch_apply), `off` instant when already off (`$DOCK_STATE/applied` marker), Finder lookups
  instant (app_pid) with waits only after relaunch (launched_pid). User confirmed the timings.
- Panel off restores WindowServer height BEFORE app menus (else apps keep the panel height).
- server-height.hpp publish() posts notification 127 so apps re-lay out menu bars (fixed T3/Chromium).
- Per-Space front-app map (`org.mak4.panel.fronts`) so each Space keeps its own menu strip.
  User says the desktop flash STILL happens.
- Mission Control fade: src/dock/menubar-fade.hpp in the dock-background runtime wraps the Dock's
  SLSTransactionSetMenuBarSystemOverrideAlpha / Clear... imports (__auth_got, IA + slot-address
  signing) and applies the same SLSTransactionSetWindowSystemAlpha to the host's exact output IDs
  in the same transaction. Per-Space windows are now Managed|Stationary|IgnoresCycle.
  Check with `mak4 dock-background fade-status` (fades=N) after the user opens Mission Control.

### Next, one at a time
Fade activation: verified live after replacing the protected import-page mapping
with a byte-identical anonymous read-only mapping. `fade-on` succeeds and the
live hook counted 709 fade calls; installed runtime release/reinstall also passed.
The user confirmed the panel fades; single-window appearance still needs acceptance. The runtime now uses
this mapping method directly, with replacement/restoration coverage in
tests/dock-import-page.cpp. Native mapping contract: NATIVE_BAR_SPACES.md.

1. Single-window conversion is implemented for both tray and menus. status.mm and bar.mm
   keep offscreen source windows with forced AppKit occlusion visibility; panel-host.mm
   embeds their live CALayerHosts in the existing per-Space host window. Tray Space copies
   are retired in integrated mode. Existing control ports forward down/up/drag and menu
   hover; owners queue AppKit events so tracking loops receive releases. Popup anchors
   use visible slot coordinates. Source windows still exist offscreen as rendering producers.
   Live: six tray layers and one selected menu layer appear in the host; the separate
   menu/tray surfaces disappear from the display edge. All six app runtimes publish six
   menu contexts each. Empty, unvisited Spaces may have no known front app yet.
   Tests: remote-surface.mm checks cross-process rendering, redraw and nested release;
   menubar-status.mm checks offscreen owned-tray sources and forwarded currentEvent/release.
   The user reported other windows being treated as a bar. The prior fade collector selected
   every window at levels 26-28; it now queries host endpoint message 3 for exact output IDs.
   No layer, owner-name or application exclusion is used as an ownership heuristic. Owners
   register contexts through host endpoint message 4; there is no timed discovery retry.
   Fade registration is now bootstrapped before hooks are installed and pushed by the host
   through org.mak4.panel.fade on output creation/closure. No IPC or run-loop pumping occurs
   inside animation wrappers. Hook state and functions are internal to each dylib generation.
   `mak4 dock-background fade-on` loads the current runtime rather than addressing a stale build.
   Full tests and live host/Mission Control checks pass; the new hook counted 35 calls with
   six registered test outputs and remains enabled. Visual confirmation that ordinary apps
   no longer share the reported whole-screen fade is still pending.
   remote-surface.mm also verifies an ordinary window has a distinct context, retains its
   geometry/level/behavior, and is excluded from fade selection even at a panel window level.
   Desktop clicks, popup placement, Space transitions and unified Mission Control appearance
   still need user acceptance. The panel was off on continuation; the installed build was
   restarted, with native setup waiting on the macOS administrator-password dialog.
   `make test AUTO_INSTALL=0` and `make test-panel-host AUTO_INSTALL=0` pass. The latter
   selects an existing ordinary desktop window when invoked from fullscreen and restores
   the original app. Runtime-state tests now isolate their applied marker from live state.
2. Verify tray hover and generic popovers against the actual owners; source-local AppKit
   tracking areas and view-relative popup APIs need live acceptance after remote hosting.
3. Then: docking animation (gap=round(8*f), 200 ms, InCubic dock/OutCubic float), tray click
   reliability, test consolidation (tests/check.hpp style), remaining Python tests -> bash/C++.

Details: research/NATIVE_BAR_SPACES.md (all REA notes), PANEL_CHECKLIST.md (Apple process list).
Older entries below are history.


**Oct 31 latest (Claude):** commits 46ece43, 570d3dd, 870cebf, 391efce. User timings: on ~1.2 s
(panel 780: stop 149, menus 340, spawn 100, height 78), off ~0.7 s. `off` when already off is now
instant (applied marker). Panel off restores height BEFORE app menus (Alacritty kept a 56/48 pt layout
when they raced). Mission Control fade via Dock runtime (fade-on/off/status) untested live.
NEVER run live restore commands without checking `pgrep -fl "panel-items panel"` first (Oct 31:
menus off was run on a live panel and had to be re-applied).
Next: single window stage 1 (tray): status.mm source windows off-screen with
_setOcclusionStateIsVisible:YES, contexts published to the host, CALayerHost per item per Space,
input forwarded (down/up/drag), module placement from the slot frame, hover forwarding later.

**Oct 31 speed pass (Claude), target < 1 s on and off.** User data (on 2351 ms: panel 1569 = stop 95,
menus 594, spawn 139, height 179, icons 250, status 251; build/tidy 201; features 332. off 3783 incl.
2715 password typing, panel-off 525). Changes: menubar-bar on/off applies all apps in parallel
(title-controller.mm dispatch_apply); panel on runs height, tray (status owners in parallel) and menus
concurrently and skips the duplicate icon pass (MAK4_ICONS_APPLIED); panel off stops both processes
at once, 10 ms polling, restores owners/menus/height concurrently; tidy_state single ps + parallel
pings (88 ms). Timings print in ms with `phases` and `panel phases`.

**Oct 31 later (Claude):** user budget: anything above 0.05 s is too slow. `mak4 on` measured 21 s with
features ~4 s; `phases` line now added (password, build, load, features, panel). After Cmd-Q of
Finder, folderpreview took 12.6 s: app_pid waited 10 s for a non-running app; now instant
(launched_pid waits only after mak4 relaunches an app). menubar-events-test is intermittent.
Next, one by one: (1) cut `mak4 on` using the phases data; (2) single window stage 1 = tray via
CALayerHost; (3) menus via CALayerHost; (4) Mission Control fade (Dock REA).

**Oct 31 (Claude):** single-window plan with verified CALayerHost premise in NATIVE_BAR_SPACES.md
("Single panel window"). `mak4 on/off` now print per-feature durations (user: on is too long).
User: Cmd-Q on the desktop quits Finder and stalls mak4: get `sample` of panel-items / menubar-bar
watch while stalled before changing anything. Desktop flash still present after the fronts map.

**Oct 30 (Claude): height regression.** After `panel off` restored WindowServer's height to 24, T3 and
Chromium kept a 48 pt menu-bar layout (AX: bar h=48, first menu y=24) so their titles rode up in the
old skin bar; other apps updated. Cause: server-height publish() skipped notification 127 (safe
aperture changed), which WindowServer posts from SLCADisplay::set_safe_aperture_mode_direct with
{display id, has-aperture} and AppKit handles (_NSMenuBarDisplayManagerSafeApertureChanged ->
_invalidateSafeApertureOnDisplay:). publish() now posts it per display (post_notification 0x185d51cdc,
instruction-checked). AppKit also registers 101 (did reconfigure), 121, 119, 125. Check with
/tmp-style AX probe: every app's AXMenuBar height must equal the server height after on/off.

**Oct 30 (Claude): the "KDE inside WindowServer's bar" direction FAILED and was fully removed**
(see NATIVE_BAR_SPACES.md "Result"). Code is back to the separate KDE panel. Next direction is the
user's call; the Oct 31/Nov 1 entries below about steps 1-4 are obsolete.

**Nov 1 later:** step 2 layout REA recorded (NATIVE_BAR_SPACES.md, "Step 2 REA"); coding not started.
**Oct 30 (Claude): `mak4 bar on|off|status`** runs the new pipeline (height + `menubar replace` + all apps
in menuOutput=windowserver via a `barmenus` watcher); exclusive with `panel`; `mak4 off` stops it.
User test of `menubar replace` alone: Oxygen background worked but at Apple's 24 pt (panel off had
restored the height) - expected. Apple's pills (SLMenuBarSelectionPillContainer, Pill_1/2/StatusItem)
are kept hidden in replace mode (KDE shows an open menu by brightened text). Awaiting `bar on` test.
**Nov 1, step 2 follow-up:** Apple-menu view now zero width (never opens; task space is just before
`start`); an open menu's title uses appletHover::foreground (isHighlighted). Apple's selection pill is
drawn by WindowServer in the bar output: find its layer with `mak4 menubar dump` and replace it in
runtime.cpp replace mode (not hide). Holding step 3 (tray) until the user tests steps 1-2.
**Nov 1, step 2 built (untested live):** src/menubar/kde-titles.hpp + bar.mm mode `"menuOutput":"windowserver"`
(config/menu-windowserver.json): hooks NSMenuBarItemView _effectiveFont / idealWidth / drawRect: and an
added setFrame: (KDE x = applet start + KDE widths; Apple-menu view = empty task slot). AppKit's own
layout still runs (_layoutEachTitle is objc_direct, not hookable). Status: kdeTitles= kdeDraws= kdeFrames=.
If kdeFrames stays 0, AppKit positions with setFrameOrigin:/setFrameSize: instead; hook those.
Test: `mak4 panel off; mak4 menubar replace; MAK4_MENU_CONFIG=/opt/homebrew/libexec/mak4/config/menu-windowserver.json mak4 menubar-preview on TextEdit`.
**Nov 1 (Claude):** order changed to 1) KDE background replaces Apple's bar background in WindowServer,
2) menus into image windows, 3) tray in native status windows, 4) tasks as a left status item.
Step 1 built: `mak4 menubar replace` (runtime.cpp replace mode): the bar's SLMenuBarBackdropLayer
content becomes the KDE panel image; Apple's material surfaces are kept only for restore, never
shown; no extra layer, no opacity tricks. Attached (docked) art only; floating + animation later.
Untested live (WindowServer code: user must save work first).

**Oct 31 (Claude): DECIDED: take over WindowServer's bar part; build order in NATIVE_BAR_SPACES.md (last section). Step 1 = menus into image windows.** Earlier note: User wants (a) desktop-dependent
global menu with no refresh/flash on switches, (b) one solid bar that fades in Mission
Control like Apple's. REA (NATIVE_BAR_SPACES.md, last section): both are properties of
WindowServer's per-Space Menubar output, fed by each app's image windows through
SLSTransactionSetMenuBars. Proposed: render KDE titles into those image windows and make
the KDE panel part of that output, rather than separate client panels. Also open:
fullscreen->desktop switch flashes the global menu height again after GPT's change.

Follow the process order in [../PANEL_CHECKLIST.md](../PANEL_CHECKLIST.md).
Current architecture is in [NOTES.md](NOTES.md); native mechanisms are in the
topic documents linked by [README.md](README.md).

- Tray acceptance is pending. Owned views replace native renderers through
  NSStatusItem.view; no native icon opacity/layout gates are permitted. The native
  module action bridge must preserve down/up and hold semantics. See TRAY.md.
  Verify actual popup visibility with current WindowServer geometry, and confirm
  battery artwork contains only the owned icon. Synthetic input is insufficient.
- Animate docking with Plasma floatingness: gap=round(8*f), 200 ms, InCubic when
  docking and OutCubic when floating. Feed fractional geometry to all owners;
  avoid rebuilding background windows on animation frames.
- Retire native menu production and native status registrations reversibly.
  Height publication alone does not complete retirement.
- Verify fullscreen reveal responsiveness, new-Space behavior and unified
  Mission Control fade with the installed panel.
- Consolidate tests using tests/check.hpp without reducing coverage. Remaining
  Python includes native title/status fixtures, multi-owner checks and benchmarks.
- Add offscreen docking coverage using synthetic window lists.

Use REA for native behavior and KDE6 for appearance. No owner-specific workarounds
or exclusions. Always replace components; never suppress native rendering.
Hidden native surfaces do not establish retirement. Write runtime
code in Bash/C/C++/ObjC++. Run `make test` and `make install` after changes.
Never call CG/SLS client display APIs inside WindowServer.
