Tray rendering and interaction.

The panel system tray draws macOS status items and Control Center icons in a
KDE grid next to the clock, keeping clicks and popups working.
Run **mak4 -v -p -s** to inspect retired status windows and
**make test-tray-grid AUTO_INSTALL=0** to check tray layout.

## Component ownership

`src/menubar/status.c` installs owned status views and retired native status
items for owners admitted on macOS 27.2.1 build 26B131.
The original icon view is detached and retained for restoration; the owned view
draws theme artwork from native service observers.

Control Center modules without state use fixed symbolic tray artwork
(`applets/22x22`, Oxygen fallback) from `src/menubar/module-icons.c`.
These modules include accessibility, AirDrop, display, hearing, keyboard
brightness, music recognition, screen mirroring, Stage Manager and user
switcher.
The tray uses neither plain application nor mimetype icons.

`mak4_status_render_appearance()` selects Dark Aqua for a light panel
foreground and Aqua for a dark foreground, keeping custom views legible.
Restoration returns each view's saved appearance; coloured artwork keeps its
own pixels.
Unported custom status views retain their native view tree on the hosting path.

## New owners

WindowServer posts connection notification `0x335` when the native status list
changes.
[Status Notice](../Library/Status-Notice.md) registers and coalesces bursts before main-queue
delivery; the host compares layer-25 owners against `status.pids`.

Each unhosted owner receives **menubar-status on --pid** (logging to
`status.log`) and enters `status.pids` so **panel off** restores that owner.
Disposable fixtures launched with `MAK4_PANEL_CHANNEL` remain untouched.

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

`src/panel/tray-grid.c` owns this calculation (`make test-tray-grid`).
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

Use `scripts/status-owner-probe.c` to inspect ownership and view trees, and
`scripts/objc-method-bytes.c` to extract method byte ranges.
Current evidence lives in `build/probe/controlcenter-theme-26B131/`.

## Panel placement and switching

Tray lifetime is independent of foreground menu and task width allocation.
The composition cache skips tray layout when items, cell area and theme colour
are unchanged.
Module popups centre the largest visible content child on the clicked cell,
ignoring smaller keyboard helper views.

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
its presenter; `0x10036a7f0` acts on press and closes on a release 0.5 s later.

KDE's `PopupPlasmaWindow::updatePosition` (libplasma and Plasma 6.4.6) sets the
module's visible top 8 pt (`Kirigami.Units.largeSpacing`) below the floating
panel body, and 0 when docked.
Content views set the visible top: 1 pt inside a module window, 6 pt inside
Control Center's window.
Modules placed before SwiftUI layout are placed again on the next main-queue
turn.
**panel-items status** lists tray layers' screen rects with top-left origins.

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
uses the same activation bridge.

## Verification

`tray-placement.h` centres panel artwork and owner-rendered content on device
pixels and supplies raster input offsets.
Flipped layer-backed views are normalized before publication.

- **make test-status-view-exports**: Limits rendering exports to tray placement
  and cached publication.
- **make test-status-window-input**: Checks window-dependent custom views
  (including NSHostingView), centred click coordinates and restoration.
- **make test-status-tracking**: Checks tracked release coordinates, owned-cell
  hitboxes and constraint restoration without the native menu bar.

Physical input probes must query WindowServer bounds and verify owner PID and
on-screen state because `NSWindow.frame` can be stale during Space transitions.
`scripts/click.c` supports `--window PID WINDOW_ID [X_FRACTION Y_FRACTION]`
and rejects hidden or foreign targets.

## See Also

- [Getting Started](Getting-Started.md)
- [Panel](Panel.md)
- [Status Items](Status-Items.md)
- [Status Lifecycle](../Internals/Status-Lifecycle.md)
- [Status Notice](../Library/Status-Notice.md)
