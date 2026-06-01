# Remaining work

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
