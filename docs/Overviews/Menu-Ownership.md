What mkd retires from Apple's menu bar and what remains native.

When the panel runs, **mkd** stops Apple from producing native menu-bar outputs
and title windows while keeping WindowServer and Cocoa services running.
Run **mkd -v -p -s** or **make test-panel-retirement** to inspect live
retirement state.

The panel has one composed window for each menu Space.
WindowServer composites those client windows through the general window and Space services.
That connection gives mkd no control of the native menu-bar producer.

To retire a part of the bar is to stop the native production, registration and recreation of that part.

- Not retirement: An empty, hidden, offscreen or transparent native window.

- Not retirement: A stopped WindowServer, ControlCenter or agent. Those processes also supply other system services.

mkd can keep `NSMenu` and `NSStatusItem` as the interfaces of an application.
mkd can keep the system providers of state and actions.
mkd must retire or redirect the bar windows, the registration, the publication and the recreation.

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

## Global Menu

The Global Menu widget (`MKDGlobalMenuWidget`, `src/panel/global-menu-widget.c`)
draws the titles that `MenuBarAgent` publishes for the front app.
The controller in `src/menubar/status-menus.c` reads those titles from
`MBMenuBarItemXPCClient` and opens native AppKit menus over XPC.
Applications receive no injected runtime, and the Global Menu has no AX
fallback, bridge or proxy path.

A single click on a title opens its menu.
Pointer hover then switches titles; the outgoing popup stays on screen until
the replacement appears, so no frame shows the panel without a popup.
A second click on the open title closes the menu.
An idle pointer over the titles never opens a menu.

Keyboard navigation selects titles using the rectangles the panel measured
with its configured font.
The panel sends only the selected title's frame and action to `MenuBarAgent`.
The panel checks the click number on each close notice, so a late reply
cannot dismiss a newer menu.

### Close

`MenuBarAgent` closes a menu with `closeMenuForItemID:source:` and source 5.
AppKit then ends its `NSMenuBarTrackingSession` at once instead of keeping a
stale session that would toggle the next open closed.
The controller ignores click-inside closure replays from that session, so a
click inside an open menu leaves that menu open.

### Placement and hold

`src/menubar/server-popup.c` anchors Global Menu popups inside WindowServer:

- Placement: `mkd_ws_popup_place()` aligns the visible card with the panel
  edge after subtracting the window-local `event_shape` margins at
  `[win+0x110]`. `mkd_ws_popup_place()` shares its geometry with
  `mkd_popup_place()`, which the Icon-Only Task Manager and System Tray use;
  see [Popup Menu](../Library/Popup-Menu.md).
- Move: the hook resolves `WSPackagesScheduleCoalescedWindowMoveEventIfNeeded`
  and posts `window_post_move_event` with zero delay (0ms).
  The hook runs on move and after `CGXOrderWindowList` (`hooks[HK_ORD].cont`)
  shows the popup, syncing `NSWindow._frame` on top and bottom panels.
- Children: a downward walk of the movement group
  (`accumulateMovementGroup_recursive`) moves child windows such as
  `_NSGlassEffectWindow` with the popup.
- Switch hold: `WSWindowFreezeContent` keeps the outgoing popup's content
  until the replacement orders in, then `WSWindowThawContent` releases the
  outgoing popup. A hold lasts at most `MKD_POPUP_HOLD_MS` (200ms).
- Hover filter: `CGXFilterEventToConnection` withholds pointer moves and
  drags over the panel but outside the visible popup from the menu's app.
  AppKit tracking thus never reacts to empty panel hover, and the panel alone
  switches titles. The visible popup rectangle is published through a seqlock
  (`vis_box`), so the event path never waits.

**make test-status-unit** (`tests/status-menus.m`) exercises the controller with
a local AppKit client. **make test-popup** (`tests/popup-place.c`) checks the
shared placement.

## Native Dependencies

Each entry names a source file and the parts of the Apple bar or of WindowServer that the file uses.

### AppKit and panel

- `src/menubar/status-menus.c`: Hooks `MenuBarAgent`'s `MBMenuBarItemXPCClient` to receive per-app menu-item titles directly and trigger native AppKit dropdowns via XPC without injecting user applications.

- `src/menubar/server-popup.c`: Anchors, holds and filters AppKit menu popup windows against the active top or bottom panel edge inside WindowServer. See [Global Menu](#global-menu).

- `src/panel/global-menu-widget.c`: Draws Global Menu titles from `MenuBarAgent` and tracks title switching.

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
  **make test-menubar-contracts** (`tests/menubar-fade.c`) checks the import-page
  hook and restoration offline.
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
  `src/mkd.c` backs up and restores `_HIHideMenuBar` alongside WindowServer work-area state.

- `src/menubar/status.c`, `src/menubar/status-windows.c`: Adopts native item views and roots and leaves native placeholders and windows.
  Uses the original status windows for native event delivery and for the order of hosted items.
  Retires drawn status items, scene replicas (`AppKit.NSHostedViewSceneWindow`), and the native clock while suspending `ClockController` minute timers.
  `mkd_status_agent_retire()` retires `MenuBarAgent` display windows while keeping scene providers active.
  Empty metrics and update replay run only during restore on **off**.

  Extends `BentoBackdrop` and normalizes `ModuleWindow` `shadowInsets.top` on bottom panels.
  Suppresses non-widget `NSPopover` animations at status+2 level, intercepts windowless `NSMenu` popups, and syncs Control Center expander rotation.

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

**make test-live** (`tests/panel-retirement.c`) and **mkd -v -p -s** list live
native outputs, selected system slots and published height without modifying
desktop state.
An empty list never certifies retirement.

A controller **status** query reports only the owners that respond.
Do not use **inspect** as a read-only query. **inspect** can load a runtime.
Keep research artifacts under `$MKD_RESEARCH`.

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
