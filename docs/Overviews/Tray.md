System Tray rendering and interaction.

The System Tray widget draws macOS status items and Control Center icons in a
KDE grid beside the Digital Clock.
Their clicks and popups keep working.
Run **mkd -v -p -s** to inspect retired status windows and
**make test-suite** (including `tests/tray-grid.c` and
`tests/tray-applets.c`) to check tray layout.

## Widget ownership

`src/menubar/status.c` installs owned status views and retired native status
items for owners admitted on macOS 27.2.1 build 26B131.
The original icon view is detached and retained for restoration; the owned view
draws theme artwork from native service observers.

Control Center modules without state use fixed symbolic tray artwork
(`applets/22x22`, Oxygen fallback) from `src/menubar/status-render.c`.
These modules include accessibility, AirDrop, display, hearing, keyboard
brightness, music recognition, screen mirroring, Stage Manager and user
switcher.
The tray uses neither plain application nor mimetype icons.

`mkd_status_render_appearance()` selects Dark Aqua for a light panel
foreground and Aqua for a dark foreground, keeping custom views legible.
Restoration returns each view's saved appearance; coloured artwork keeps its
own pixels.
Unported custom status views retain their native view tree on the hosting path.

## New owners

WindowServer posts connection notification `0x335` when the native status list
changes.
[Status Notice](../Library/Status-Notice.md) coalesces bursts before the
host runs [Status Discovery](Status-Discovery.md) on a worker.

For regular applications the host probes the launched PID on
`NSWorkspaceDidLaunchApplicationNotification`.
Accessory apps can create a scene item without sending either notification.
The host observes insertions into `NSWorkspace.runningApplications` and
probes each new accessory after 100 ms. If no item is ready, the host retries
after 400 ms and again after 1.5 s. A changed process birth time invalidates
the probe.

With Accessibility access, an app's own nonempty
`AXExtrasMenuBar` identifies the owner even without a layer-25 window.
The host also queries known MenuBarClient owners to initialize their scene
accessibility trees after a cold start. A client can expose its scene items
locally even when the external query returns no bar.
**make test-status-discovery** checks delayed items and owner identity.

Each unhosted owner receives **menubar-status on --pid** (logging to
`status.log`) and enters `status.pids` so **panel off** restores that owner.
Disposable fixtures launched with `MKD_PANEL_CHANNEL` remain untouched.

## KDE geometry

Source: Plasma 6.8.2 `applets/systemtray/qml/main.qml` (tasksGrid,
ExpanderArrow, Layout.minimumWidth) and `main.xml`, laid out by Qt 6.10
GridLayout (`scaleIconsToFit=false`, `iconSpacing=2`, Kirigami
`smallSpacing=4`, `smallMedium=22`).

One grid holds every owner's items, excluding the Control Centre expander:

- **Rows**: Bounded by item count and `floor(thickness / (22+4))`, minimum 1.
- **Cell width**: 22 below 22 pt thickness, `22+4*iconSpacing = 30` otherwise.
- **Cell height**: `floor(thickness / rows)`.
- **Order**: Cells fill each column from the top; columns run from the clock.
  At 56 pt, six icons occupy three columns of two 30x28 cells.
- **Expander**: Full-height 22 pt column after the grid.
  The tray adds `smallSpacing` (4 pt) divided proportionally between grid and
  expander, rounded with `qround` (`floor(x+0.5)`).

| Items at 48 pt | Tray | Grid x | Expander x |
|---|---|---|---|
| 1 + expander | 56 | 1 | 33 |
| 2 + expander | 86 | 2 | 64 |
| 7 + expander | 236 | 2 | 214 |
| 3, no expander | 94 | 2 | none |

`src/panel/tray-grid.c` and `src/panel/tray-expander.h` own layout calculations.
The expander draws `arrow-down` on `top` panels and `arrow-up` on `bottom` panels.
`src/menubar/status.c` uses these metrics until host cells arrive; full cell
bounds define hover and clicks.

## Native activation

Admitted macOS 27.2.1 build 26B131 image UUIDs:

- **ControlCenter**: `885273cfc3963570834a4a4048452fd9`.
- **MenuBarAgent**: `620d253b62a43c8788bfbd220d006cae`.
- **AppKit**: `84d3429a075d366d95d136b2d44e8b5d`.

MenuBarAgent's `MenuBarCore.DisplayItemAppKitWindow` holds application-menu
views and `SceneHostDisplayItemContainerView` instances with
`NSSceneHostingView` and `NSScenePresentationView` children.
ControlCenter's hosted scene root is
`MenuBarClient.ControlCenterItemSceneGroup.MenuItemSceneContentView` inside
`FBSSceneEnsuringWrapperView`.

`+[NSStatusItemHost allHosts]` enumerates registered AppKit hosts, including
TextInputMenuAgent's host.
The getter at `0x18b3838f4` has a 292-byte own-process range with SHA-256
`fe5c02c715127c1b2cd8501f19cb38ebc6c939fb79835cf7404d4f2f57bd5d67`.
The icon runtime rejects unsupported action contracts before reporting success.
Current native evidence lives in `build/probe/controlcenter-theme-26B131/`.

## Panel placement and switching

Tray lifetime is independent of foreground menu and task width allocation.
The composition cache skips tray layout when items, cell area and theme colour
are unchanged.

Global menus, task menus and tray popups use `mkd_popup_slot()` to align
the left edge of the visible content with the clicked cell. Near the right
edge of the display, the popup shifts left just enough to fit. Module
windows use the largest visible content child to exclude transparent margins.
Passive system banners stay centred on their source.

Hosted owners draw at panel slots pushed by the host; `convertRectToScreen:`
returns the slot frame so Control Center anchors modules to the visible icon.
These sources are interim; [Status Items](Status-Items.md) covers windowless
replacement.
While an item's menu tracks, a panel press closes the menu without AppKit's
outside-press fade.

### Module switching

Control Center's presenter (`0x10036a500`) dismisses the open module
(`0x10015cea4`) before creating the next (`0x10015b980`).
On the panel, module windows stay non-key so the front window keeps focus.
Control Center dismisses on outside presses (`0x10015c75c`) and switches via
its presenter. `0x10036a7f0` acts on press and closes on a release 0.5 s later.

When a press targets another item, the tray retains the visible module
and defers its native close or order-out request. A reused window keeps
its place on screen. A new module first settles its layout and restores
its opacity. The tray draws and flushes the replacement before releasing
the previous window and reporting the new popup to the panel.

System Tray menus use the same [Popup Hold](../Library/Popup-Hold.md) as the
Icon-Only Task Manager. For a replayed press, the tray keeps the closing windows until the
replacement appears or the panel requests dismissal. A one-shot `MKD_POPUP_HOLD_MS` (200 ms)
timeout releases deferred dismissals if the target opens no popup.

KDE's `PopupPlasmaWindow::updatePosition` (libplasma and Plasma 6.4.6) offsets
module popups by 8 pt (`Kirigami.Units.largeSpacing`) from a floating panel
body, and 0 pt when docked or non-floating.
Popups open downward below `popupEdge` on `top` panels and upward above
`popupEdge` on `bottom` panels (`NSRectEdge` flips from min-Y to max-Y).
Content views set the visible inset: 1 pt inside a module window, 6 pt inside
Control Center's window.
Modules placed before SwiftUI layout are placed again on the next main-queue turn.

`src/menubar/status-cc.c` intercepts `setFrameOrigin:` on `ModuleWindow`, validates top-pinned full-height layout with `mod_unsettled()`, and observes `NSViewFrameDidChangeNotification` to re-pin when content moves or resizes.
Unsettled layouts retry on the main queue for up to four turns with a 50 ms
fallback to restore opacity.
**panel-items status** lists tray layers' screen rects with top-left origins;
its `widgetLayers=` field counts System Tray items with a widget layer
(`hasWidgetLayer`).

### Hosted input

Without native menu outputs, WindowServer clips custom status windows to 0x0
and AppKit constrains the root to height 0.
The source container hit-tests item content at the point clamped by
`retargetItemEvent:` instead of resizing the constrained root.

Hosted menus from `-[NSStatusItem popUpStatusItemMenu:]` anchor to the panel
slot.
Owned theme views use `mouseEntered:` and `mouseExited:` to drive
`Icon.active` hover.
Hosted cells and `drawStatusBarBackgroundInRect:withHighlight:` callers map
highlights to Kirigami `Icon.active` while hovered or open; AppKit's selection
artwork is never drawn.
Layouts for another Space preserve published sources.

Both mouse-down and mouse-up reach the admitted native routine; accessibility
uses the same activation path.

## Active item highlight

`src/panel/tray-highlight.c` draws Plasma's `CurrentItemHighLight` behind the
System Tray item whose popup is open.
`src/panel/tasks-export.c` with **--tabbar** exports the `widgets/tabbar.svg`
active-tab frames; `src/theme-switch.c` runs that export into the theme cache
(`CACHE_TAG` `v6.8.4-17`).
The highlight uses `north-active-tab` on a `top` panel, `south-active-tab` on a
`bottom` panel and `active-tab` when the theme lacks the edge frame.
The highlight layer sits at `zPosition` -1 under the item layers.
The highlight fades in over 100 ms (OutCubic), slides between items over 200 ms
(InOutCubic) and fades out over 100 ms (InCubic).

## Click animation

`MKDTrayItemView` (`src/panel/tray-item-view.c`) follows Plasma's
`AbstractItem` press feedback.
A press shrinks the item about its centre to 0.9 over 50 ms (OutQuart).
A release grows the item back to 1.0 over 150 ms (OutCubic); a release before the
shrink finishes waits for the shrink first.

## Verification

`tray-placement.h` centres panel artwork and owner-rendered content on device
pixels and supplies raster input offsets.
Flipped layer-backed views are normalized before publication.

- **make test-tray-applets**: Checks System Tray widget icons, highlight gamma,
  keyboard, sound and now-playing widgets, placement rects and `arrow-down` and `arrow-up` expander orientation in-process.
- **make test-status-drawing** (under `test-live`): Checks windowless tray
  rendering, input and bottom-panel popup placement (`--bottom-popups-live`).
- **make test-status-tracking** (under `test-suite`): Checks tracked release
  coordinates, owned-cell hitboxes and constraint restoration without the
  native menu bar.

Physical input probes query WindowServer bounds and verify owner PID and
on-screen state because `NSWindow.frame` can be stale during Space transitions.

## See Also

- [Getting Started](Getting-Started.md)
- [Panel](Panel.md)
- [Status Items](Status-Items.md)
- [Status Lifecycle](../Internals/Status-Lifecycle.md)
- [Status Notice](../Library/Status-Notice.md)
