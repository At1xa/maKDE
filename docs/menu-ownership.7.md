# menu-ownership(7)

What mak4 still takes from Apple's menu bar.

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

- WindowServer menu outputs: Retired while the panel runs. See [menu-outputs(9)](menu-outputs.9).

- Status registration and status windows — Retired for the items the panel draws, which leave the status bar of WindowServer.
  Windowless items close their native windows.
  The native clock of Control Centre leaves the status bar with its replicas; its own window stays off screen.
  **make test-panel-retirement** checks the live state.
  See [status-lifecycle(9)](status-lifecycle.9).

- Relaunched status owner: Control Centre or the input agent receives the status runtime directly (`src/panel/status-launch.m`).

- Reveal production: Native. The native reveal drives the panel.

- SkyLight UUID: `995bcbdd56563d16bfa10ab357c2a13e`

- AppKit UUID: `61f710be91323cc2883d066365fba1ad`

An address identifies a place in an admitted image, not a portable interface.

## Native Dependencies

Each entry names a source file and the parts of the Apple bar or of WindowServer that the file uses.

- `src/menubar/native-titles.c`: Replaces `NSMenuBarDisplayWindow._ensureReplicantWindows` and calls `_removeAllReplicants`.
  Restores through the display methods and the layout methods.
  Global policy and per-bar reveal, display and status-space metadata remain native.

  Retired source-ID requests start with four zero IDs before forwarding to AppKit.
  Native policy generation continues without publishing title-window resources.
  **status** counts intercepted source requests as `retiredTitlePublications`.
  See [Space publication](spaces.7).

- `bar.c` native title retirement — Requires the admitted retirement of the title producer.
  An unsupported integrated setup returns an error before a change of the active runtime.

- `bar.c`, menu model and tracking — Reads `NSMenu` and `NSMenuItem`.
  Uses native popup tracking, menu presentation and scoped input hooks.

- `ax-menu-view.m::MAK4AXMenuView`: Reads the native AX menu bar of an app without a runtime.
  Starts AX actions.

- `panel-host.m`: Records the front app of each Space from Workspace, AX and window data.
  Controls composition, geometry, input and popup anchors.

- `spaces.h`: Reads the published menu height and general Space topology.
  Uses AppKit fullscreen Space identities and the active Space query.

- `src/panel/space-reveal.c`: Reads the Space reveal through an admitted client request independent of
  native output windows. See [Space lifecycle](spaces.7).

- `src/panel/window-events.c`: Watches the coverage windows selected by the host. The host reads reveal
  progress from WindowServer notifications, independently of native output
  windows. See [window events](window-events.3).

- `native-overview.c`: Observes the native AX overview notifications of the Dock.

- `dock/menubar-fade.c`: Wraps the Dock imports `SLSTransactionSetMenuBarSystemOverrideAlpha()` and `SLSTransactionClearMenuBarSystemOverrideAlphas()`.
  Applies the window alpha to the exact panel window IDs in the same transaction.
  **make test-panel-fade** checks that the fade works with every output retired.
  The fade is not retirement.

- `spaces.c`: Uses `SLSAddWindowsToSpaces()` and `SLSRemoveWindowsFromSpaces()`.
  Finds desktops and fullscreen walls in the managed Space dictionaries.
  General WindowServer integration. Stays.

- `server-skylight.c`: Admits the SkyLight image, its slide and the recovered routines the other
  server files call.
  The menu-bar height stays Apple's: AppKit caches a published height in
  every app, where a changed one outlived its restore.

- `server-outputs.c`: Gates native output creation and rebuilds every menu Space.
  See [menu-outputs(9)](menu-outputs.9).

- `server-companions.c`: Places the fullscreen companions while the outputs are retired.
  See [menu-companions(9)](menu-companions.9).

- `server-visibility.c`: Answers the visibility query for a Space without an output.
  See [menu-visibility(9)](menu-visibility.9).

- `work-area.c`: Hooks `NSScreen.visibleFrame` in injected apps to reserve the panel thickness.

- `status.c`: Adopts native item views and roots and leaves native placeholders and windows.
  Uses the original status windows for native event delivery and for the order of hosted items.
  Retires the `NSStatusItem` registrations of drawn items and of the native clock, and restores those registrations on **off**.
  The popup bridge and the module bridge use native menu windows, module windows and event loops.
  The composed frame arrives with input or in host endpoint message 5.

- `menubar/runtime.c`: Retires native menu-bar outputs, manages companions and runs Kawase blur.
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

- [implementation(7)](implementation.7)
- [research(7)](research.7)
- [terms(7)](terms.7)
- [tray(7)](tray.7)

## Caveats

The window list uses selected owner, name and level classes.
Accept retirement only on evidence of registration and teardown at the producer.
A decompiler name is no evidence of a safe teardown or of a null-output check.
