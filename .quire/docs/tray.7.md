tray rendering and interaction

## Component ownership

`src/menubar/status.c` installs owned status views and retired native status items
for owners admitted on macOS 27.2.1 build 26B131.
The original icon view is detached and retained only for off restoration.
The owned view draws theme artwork from native service state observers.
Renderer replacement does not retire native status registration or WindowServer menu production.

Control Center modules without state to show take one fixed icon from
`src/menubar/module-icons.c`. These modules include accessibility, AirDrop,
display, hearing, keyboard brightness, music recognition, screen mirroring,
Stage Manager and user switcher. Each icon comes from symbolic tray artwork (`applets/22x22`, with Oxygen as
fallback), using the nearest Plasma applet where available.
The tray uses neither plain application nor mimetype icons.

`src/menubar/status.c` supplies the panel foreground to the windowless renderer.
`mak4_status_render_appearance()` selects Dark Aqua for a light foreground and Aqua for a dark foreground.
Custom views that draw from their effective appearance remain legible on the panel. Restoration returns each view's saved
appearance. Coloured artwork retains its own pixels.

The legacy hosting path for unported custom status views retains their native tree;
the legacy path is not a renderer replacement.

## New owners

WindowServer posts connection notification `0x335` when the native status list
changes. The [status notice module](status-notice.3.md) owns registration
and coalesces bursts before main-queue delivery. The host compares owners of
layer-25 windows with `status.pids`.

An owner not yet hosted receives the same **menubar-status on --pid** command
used by **mak4 panel on**. Output goes to `status.log`; a successful PID enters
`status.pids`, so **panel off** also restores the new owner.
Owners launched with `MAK4_PANEL_CHANNEL` are disposable fixtures and remain
untouched by discovery.

## KDE geometry

Source: Plasma 6.8.2 `applets/systemtray/qml/main.qml` (tasksGrid, ExpanderArrow,
Layout.minimumWidth) and main.xml, laid out by Qt 6.10 GridLayout
(qtbase Qt GridLayout engine). Default scaleIconsToFit=false,
iconSpacing=2, Kirigami smallSpacing=4 and smallMedium icon=22.

One grid holds every owner's items, excluding the Control Centre expander.
Rows are bounded by item count and `floor(thickness / (22+4))`, with minimum one.
Cell width is 22 below 22 pt thickness and `22+4*iconSpacing = 30` otherwise.
Content wider than a cell widens its column; Plasma's icon items never need
this extension.

Cell height is `floor(thickness / rows)`.
Cells fill each column from the top; columns run from the clock.
At 56 pt, six icons occupy three columns of two 30x28 cells.

The expander (ExpanderArrow, implicitWidth = itemSize = 22) is a full-height
column after the grid. The tray is smallSpacing wider than grid plus
expander. Neither column fills, so Qt divides the 4 pt in proportion to column widths.
Qt rounds the column boundary with `qround` (`floor(x+0.5)`) and centres each
item in its column, rounding the item's x the same way. Without an expander the
grid is centred in the surplus.

| Items at 48 pt | Tray | Grid x | Expander x |
|---|---|---|---|
| 1 + expander | 56 | 1 | 33 |
| 2 + expander | 86 | 2 | 64 |
| 7 + expander | 236 | 2 | 214 |
| 3, no expander | 94 | 2 | none |

`src/panel/tray-grid.c` owns this calculation (`make test-tray-grid`). `src/menubar/status.c` uses the shared grid metrics to size owned views
until the host's cells arrive. Complete cell bounds define both hover and clicks.

## Native activation

macOS 27.2.1 build 26B131 uses a different ownership path:

- ControlCenter: UUID `885273cfc3963570834a4a4048452fd9`.
- MenuBarAgent: UUID `620d253b62a43c8788bfbd220d006cae`.
- AppKit: UUID `84d3429a075d366d95d136b2d44e8b5d`.

MenuBarAgent's `MenuBarCore.DisplayItemAppKitWindow` contains application-menu
views and `SceneHostDisplayItemContainerView` instances. Their
`NSSceneHostingView` and `NSScenePresentationView` children compose scene content.
ControlCenter's hosted scene root is
`MenuBarClient.ControlCenterItemSceneGroup.MenuItemSceneContentView`, inside
`FBSSceneEnsuringWrapperView`. Scene identifiers are opaque controlcenter-UUID
values, not autosave names.

Neither process's system status bar
inventory described the visible system icons in the live probe. An empty
legacy inventory therefore cannot prove that requested icons are absent.

`+[NSStatusItemHost allHosts]` enumerates registered AppKit hosts, including
TextInputMenuAgent's host. That inventory does not cover all system icons.
Its getter at `0x18b3838f4` reads a Swift registry and bridges the result.
The 292-byte own-process range has SHA-256
`fe5c02c715127c1b2cd8501f19cb38ebc6c939fb79835cf7404d4f2f57bd5d67`;
REA reconstructs the registry access but loses the authenticated return.

The retired legacy bridge (`status-activation.c`) admitted ControlCenter
UUID `222bb8872e443d95bed581f8c80d8805`, not this build. Its closure and
activation entries are `0x100350be4` and `0x10036a970`. Legacy evidence remains
under `$MAK4_RESEARCH/local/current-analysis`. Do not transplant those offsets.
The icon runtime rejects unsupported action contracts before reporting success.

`scripts/status-owner-probe.c` records ownership, class fields and view trees
on the main queue. `scripts/objc-method-bytes.c` extracts exact method ranges
without invoking the selected method. Current evidence is under
`build/probe/controlcenter-theme-26B131/`.

## Panel placement and switching

Tray lifetime is independent of the foreground application's menu and task
width allocation. Menu overflow does not remove tray children. The composition cache skips tray layout when published items, cell area and
theme color are unchanged. Activation alone does not refresh status owners or
redraw cells.

Task selection updates the changed selection states and Global Menu follows
the foreground owner. Coverage checks still follow activation for panel reveal
and appearance.

Module popups use the largest visible contained content child for their body
margins. Smaller keyboard helper views do not shift the horizontal anchor.
The shared popup placement calculation centres that body on the clicked cell
and preserves the shared vertical popup edge.

Each hosted owner's source window draws at its panel slot and takes native
clicks. The panel pushes slot geometry to the owner.
`convertRectToScreen:` answers the slot frame, letting Control Center compute
module placement from the visible icon.
These sources are interim; [status items](status-items.7.md) describes
windowless replacement.

Global monitors in an owner do not receive presses on that owner's items;
WindowServer delivers those presses to the source.
Control Center switches modules through its own press path.
While an item's menu tracks, a panel press closes the menu without AppKit's
outside-press fade, as Global Menu closes its titles.

### Module switching

Control Center's presenter (`0x10036a500`) dismisses the open module
(`0x10015cea4`) before creating the next (`0x10015b980`).
With Apple's bar, the module takes key focus.
The front app resigns key on open, becomes and resigns key on a switch,
and becomes key on close.

On the panel, the module window stays non-key and the front window stays focused.
Control Center dismisses the module on outside presses (`0x10015c75c`) and
switches through its presenter.
`0x10036a7f0` acts on the press and closes the module on a release 0.5 s after
the stored press. Native press and release ordering stays intact.

Module swaps use published source frames.
Native and hosted switches replace modules between 2 ms samples.
Control Center re-places the hidden old module before the new module.
Only a window placed for the first time takes the press; each module has a window.

KDE's `PopupPlasmaWindow::updatePosition` and system-tray layout define the
vertical position (libplasma and Plasma 6.4.6).
The module's visible top is 8 pt (`Kirigami.Units.largeSpacing`) below the panel
body while floating, and 0 when docked.
Content views define the visible top: 1 pt inside a module window,
6 pt inside Control Center's window.
A module placed before SwiftUI layout is placed again on the next main-queue turn.
**panel-items status** lists tray layers' screen rects with top-left origins.

### Hosted input

Without native menu outputs, WindowServer clips a custom item's status window
to 0x0. AppKit holds the root at height 0 through a constraint.
Content still draws centred on the root, but a zero-height root rejects hit tests.
The source container directly hit-tests item content at the point clamped by
`retargetItemEvent:`. Resizing the root would conflict with AppKit's constraint.

Custom views call `-[NSStatusItem popUpStatusItemMenu:]` for their menus.
Native placement anchors to the clipped window at the display edge.
Hosted menus instead use the panel slot, as the item's menu property does.
Hosted sources receive native pointer movement; owned theme views use
`mouseEntered:` and `mouseExited:` to drive `Icon.active` hover.

AppKit highlights a status-button cell throughout menu tracking through
`-[NSControl mouseDown:]` and `-[NSButtonCell highlight:withFrame:inView:]`.
Hosted cells and legacy `drawStatusBarBackgroundInRect:withHighlight:` callers
map that highlight to Kirigami `Icon.active` while hovered or open.
AppKit's selection artwork is never drawn.
Layouts for another Space preserve published sources, avoiding tray-layer recreation.

Both mouse-down and mouse-up reach the admitted native routine. Generic AppKit
tracking retargets padded-slot events and updates currentEvent. Accessibility
uses the same module activation bridge. Native action admission and model
transitions are verified separately from popup visibility and live acceptance.

## Verification

All tray owners use the shared cell layout. `tray-placement.h` centres both
panel artwork and owner-rendered content on device pixels; the same placement
also supplies raster input offsets. Generic custom views keep their natural
height inside the cell. Flipped layer-backed views are normalized before pixel
publication.

`make test-status-view-exports` limits rendering exports to tray placement and
cached publication.

Window-dependent custom content, including NSHostingView trees, uses the
hosted source path so clicks pass through native window dispatch. Its natural
content height remains centred in the shared cell, and native view ownership
restores on removal. `make test-status-window-input` checks the window-dependent
path, centred click coordinates and restoration without an item-specific action.

`make test-status-tracking` checks tracked release coordinates, full owned-cell
hitboxes and exact constraint restoration without needing the native menu bar.
The icon-host fixture checks actual NSStatusItem view replacement, original-view
detachment, off restoration and action admission failure outside the native owner.

Physical input probes must query current WindowServer bounds and verify owner PID
and on-screen state. NSWindow.frame can be stale during Space transitions.
`scripts/click.mm` supports `--window PID WINDOW_ID [X_FRACTION Y_FRACTION]`;
the command rejects hidden or foreign targets. Synthetic events and model transitions alone
do not prove reliable native popup behavior.
