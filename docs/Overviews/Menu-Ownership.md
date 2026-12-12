What mak4 retires from Apple's menu bar and what remains native.

When the panel runs, **mak4** stops Apple from producing native menu-bar outputs
and title windows while keeping WindowServer and Cocoa services running.
Run **mak4 -v -p -s** or **make test-panel-retirement** to inspect live
retirement state.

The panel has one composed window for each menu Space.
WindowServer composites those client windows through the general window and Space services.
That connection gives mak4 no control of the native menu-bar producer.

To retire a part of the bar is to stop the native production, registration and recreation of that part.

- Not retirement: An empty, hidden, offscreen or transparent native window.

- Not retirement: A stopped WindowServer, ControlCenter or agent. Those processes also supply other system services.

mak4 can keep `NSMenu` and `NSStatusItem` as the interfaces of an application.
mak4 can keep the system providers of state and actions.
mak4 must retire or redirect the bar windows, the registration, the publication and the recreation.

State on the admitted builds:

- Application title windows: Retired.

- WindowServer menu outputs: Retired while the panel runs. See [Menu Outputs](../Internals/Menu-Outputs.md).

- Status registration and status windows — Retired for the items the panel draws, which leave the status bar of WindowServer.
  Windowless items close their native windows.
  The native clock of Control Centre leaves the status bar with its replicas; its own window stays off screen.
  **make test-panel-retirement** checks the live state.
  See [Status Lifecycle](../Internals/Status-Lifecycle.md).

- Relaunched status owner: Control Centre or the input agent receives the status runtime directly (`src/panel/status-launch.c`).

- Reveal production: Native. The native reveal drives the panel.

- SkyLight UUID: `995bcbdd56563d16bfa10ab357c2a13e`

- AppKit UUID: `61f710be91323cc2883d066365fba1ad`

An address identifies a place in an admitted image, not a portable interface.

## Native Dependencies

Each entry names a source file and the parts of the Apple bar or of WindowServer that the file uses.

### AppKit and panel

- `src/menubar/native-titles.c`: Replaces `NSMenuBarDisplayWindow._ensureReplicantWindows` and calls `_removeAllReplicants`.
  Restores through the display methods and the layout methods.
  Global policy and per-bar reveal, display and status-space metadata remain native.

  Retired source-ID requests start with four zero IDs before forwarding to AppKit.
  Native policy generation continues without publishing title-window resources.
  **status** counts intercepted source requests as `retiredTitlePublications`.
  See [Space publication](Spaces.md).

- `src/menubar/bar.c` native title retirement — Requires the admitted retirement of the title producer.
  An unsupported integrated setup returns an error before a change of the active runtime.

- `src/menubar/bar.c`, menu model and tracking — Reads `NSMenu` and `NSMenuItem`.
  Uses native popup tracking, menu presentation and scoped input hooks (`tests/menubar-bar.m`).

  When opening the Help menu, `src/menubar/bar.c` loads `Shortcut.framework` (`SCTInitShortcut()`), sets `NSApp.helpMenu` and posts `NSMenuDidBeginTrackingNotification`.
  If `_previousMenu` (`SCTCarbonMenu`) is present, `src/menubar/bar.c` presents that container so the Help search field appears.
  `src/menubar/menu-model.c` tracks `_nextMenu` during cancellation and keeps native keyboard handling while `NSText` has focus.
  Closing the Help menu posts `NSMenuDidEndTrackingNotification` and restores `NSApp.helpMenu`.

- `src/panel/remote-view.c`: Reads the native AX menu bar of an app without a runtime through `MAK4AXMenuView`.
  Starts AX actions.

- `src/panel/panel-host.c`: Records the front app of each Space from Workspace, AX and window data.
  Controls composition, geometry, input and popup anchors.

- `src/menubar/spaces.h`: Reads the published menu height and general Space topology.
  Uses AppKit fullscreen Space identities and the active Space query.

- `src/panel/space-reveal.h`, `src/panel/space-state.c`: Reads the Space reveal through an admitted client request independent of
  native output windows. See [Space lifecycle](Spaces.md).

- `src/panel/window-events.c`: Watches the coverage windows selected by the host. The host reads reveal
  progress from WindowServer notifications, independently of native output
  windows. See [Window Events](../Library/Window-Events.md).

- `src/menubar/native-overview.c`: Observes the native AX overview notifications of the Dock.

- `src/dock/menubar-fade.c`: Wraps the Dock imports `SLSTransactionSetMenuBarSystemOverrideAlpha()` and `SLSTransactionClearMenuBarSystemOverrideAlphas()`.
  Applies the window alpha to the exact panel window IDs in the same transaction.
  **make test-panel-fade** checks that the fade works with every output retired.
  The fade is not retirement.

### WindowServer and status

- `src/menubar/surface.c`: Uses `SLSAddWindowsToSpaces()` and `SLSRemoveWindowsFromSpaces()`.
  Finds desktops and fullscreen walls in the managed Space dictionaries.
  General WindowServer integration remains active.

- `src/menubar/server-sky.c`: Admits the SkyLight image, its slide and recovered routines.
  Gates native output creation, places fullscreen companions, answers visibility
  queries and enforces drag exclusion.
  WindowServer also centralizes screen work-area reservation across menu height,
  autohide, Dock rect and broadcast hooks while restoring native state on
  shutdown.
  See [Menu Outputs](../Internals/Menu-Outputs.md), [Menu Companions](../Internals/Menu-Companions.md) and [Menu Visibility](../Internals/Menu-Visibility.md).

- `src/menubar/work-area.c`: Supplies only the configured top panel thickness to
  the matched notification-padding caller.
  `NSScreen.visibleFrame` stays unhooked.
  `src/mak4.c` backs up and restores `_HIHideMenuBar` alongside WindowServer work-area state.

- `src/menubar/status.c`, `src/menubar/status-windows.c`: Adopts native item views and roots and leaves native placeholders and windows.
  Uses the original status windows for native event delivery and for the order of hosted items.
  Retires drawn status items, scene replicas (`AppKit.NSHostedViewSceneWindow`), and the native clock while suspending `ClockController` minute timers.
  `mak4_status_agent_retire()` retires `MenuBarAgent` display windows while keeping scene providers active.
  Empty metrics and update replay run only during restore on **off**.

  Extends `BentoBackdrop` and normalizes `ModuleWindow` `shadowInsets.top` on bottom panels.
  Suppresses non-applet `NSPopover` animations at status+2 level, intercepts windowless `NSMenu` popups, and syncs Control Center expander rotation.

  The composed frame arrives with input or in host endpoint message 5.

- `src/menubar/kawase.c`: Retires native menu-bar outputs and runs Kawase blur.
  Native layer styling and title opacity commands are rejected.

## Native Interfaces

The interfaces of the output, visibility, companion and status paths are in the section 9 pages.

- `NSMenuBarDisplayWindow._ensureReplicantWindows`, `0x184b6b204`: The lazy producer of the title sources.
  The hook gates the producer and retires the replicants.

- `SLSTransactionSetMenuBars()`, encoder `0x185f64c90`, decoder `0x185d5727c` — Publishes the settings of each bar, the global settings and the source window IDs.
  Source publication is not the final output of the server.

- `managed_space_add_window()`, `0x185dfc588`: An internal contract between server objects.
  A call with the numeric Space ID of a client is not possible.

- `WSDisplayGetMenubarHeight()`, `0x185e97a7c`: Reads the server `Display+0xd8`.

- `SLSGetDisplayMenubarHeight()`, `0x185eac5bc`: Reads the published shared display metric.

## Audit

`build/menu-retirement-audit PANEL_HEIGHT` lists the native outputs and selected system slots.
The audit compares the published height.
An empty list never certifies retirement.

A controller **status** query reports only the owners that respond.
Do not use **inspect** as a read-only query. **inspect** can load a runtime.
Save raw probe output under `build/probe`.

1. Before a change of live state, find the running panel.
2. Never call a CG or SLS client display API inside WindowServer.
3. Never use session teardown to retire the bar.

## See Also

- [Getting Started](Getting-Started.md)
- [Implementation](Implementation.md)
- [Research](Research.md)
- [Terms](Terms.md)
- [Tray](Tray.md)

## Caveats

The window list uses selected owner, name and level classes.
Accept retirement only on evidence of registration and teardown at the producer.
A decompiler name is no evidence of a safe teardown or of a null-output check.
