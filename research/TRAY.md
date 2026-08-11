# Tray rendering and interaction

## Component ownership

src/menubar/icons.cpp installs an owned NSView through NSStatusItem.view.
The original SwiftUI icon view is detached and retained only for off restoration.
No opacity changes, layout-blocking hooks or transparent native icon duplicates
are used. The owned view draws theme artwork from native service state observers.
Native status registration and WindowServer menu production are separate ownership
work; replacing a renderer does not establish retirement of those services.

Control Center modules without state of their own to show (accessibility,
AirDrop, display, hearing, keyboard brightness, music recognition, screen
mirroring, Stage Manager, user switcher) take one fixed icon, that of the
nearest Plasma applet, from src/menubar/module-icons.c. Names without Oxygen
symbolic artwork use KIconLoader's fallbacks: a shorter name, or the plain icon
at its 22 px design (assets/build-tray.sh).

src/menubar/status.mm hosts owned views directly. Native parent constraints are
inactive while hosted and restored with the original parent and frame on off.
The legacy hosting path for unported custom status views retains their native tree;
it is not claimed as a renderer replacement.

## New owners

WindowServer registers status items itself (`SystemStatusBarRegisterWindow`,
SkyLight `_SLSTransactionSystemStatusBarRegister*`) and posts connection
notification 0x335, without data, when an item registers or leaves; an
ordinary window does not post it (own status-item and window fixtures with
native outputs retired). The panel host registers for 0x335
(`src/menubar/native-status-items.hpp`), coalesces each burst into one
main-queue turn and compares the owners of layer-25 windows with
`status.pids`. An owner not yet hosted gets the same `menubar-status on --pid`
command `mak4 panel on` runs, with its output in `status.log` and the pid added
to `status.pids` on success, so `panel off` restores it as well. An owner started
with `MAK4_PANEL_CHANNEL` in its environment is a disposable owner (tests) and is
left alone.

## KDE geometry

Source: Plasma 6.8.2 applets/systemtray/qml/main.qml (tasksGrid, ExpanderArrow,
Layout.minimumWidth) and main.xml, laid out by Qt 6.10 GridLayout
(qtbase src/gui/util/qgridlayoutengine.cpp). Default scaleIconsToFit=false,
iconSpacing=2, Kirigami smallSpacing=4 and smallMedium icon=22.

One grid holds every owner's items; the Control Centre expander is not one of
them. Rows are bounded by item count and floor(thickness/(22+4)), with minimum
one. Cell width is 22 below 22 pt thickness and 22+4*iconSpacing = 30
otherwise, whatever the item's own length; content wider than a cell, which
Plasma's icon items never have, widens its column to that width. Cell height
is floor(thickness/rows). Cells fill each column from the top; columns run
from the clock. At 56 pt, six icons occupy three columns of two 30x28 cells.

The expander (ExpanderArrow, implicitWidth = itemSize = 22) is a full-height
column after the grid. The tray is smallSpacing wider than grid plus
expander. Neither column fills, so Qt divides the 4 pt in proportion to their
widths, rounds the column boundary with qround (floor(x+0.5)) and centres
each item in its column, rounding its x the same way. Without an expander the
grid is centred in the surplus.

| Items at 48 pt | Tray | Grid x | Expander x |
|---|---|---|---|
| 1 + expander | 56 | 1 | 33 |
| 2 + expander | 86 | 2 | 64 |
| 7 + expander | 236 | 2 | 214 |
| 3, no expander | 94 | 2 | none |

src/panel/tray-grid.c owns this calculation (`make test-tray-grid`). The owner
side's src/menubar/tray-geometry.hpp sizes owned views until the host's cells
arrive. Complete cell bounds define both hover and clicks.

## Native activation

src/menubar/status-activation.hpp admits ControlCenter UUID
222bb8872e443d95bed581f8c80d8805 and the activation entry's instruction signature.
The module field is located through runtime ivar metadata. Swift weak storage
lifetime and module ownership are preserved; unsupported images are rejected.

| Native entry | Contract |
| --- | --- |
| 0x10034e410 | Constructs status item, module action closure and NSHostingView |
| 0x100350be4 | Loads weak coordinator box and module from closure context, branches to activation |
| 0x10036a970 | Loads coordinator, obtains NSApp.currentEvent, dispatches module/event |
| 0x10036a500 | Module presenter selection and lifecycle |
| 0x10036a7f0 | Press/release policy, including the 0.5-second hold boundary |
| 0x10034f220 | Binds a module popover to the status item's source view |
| 0x100350d7c / 0x100520780 | Source view is NSStatusItem.view, independent of its renderer class |
| AppKit 0x18456fcf4 | NSStatusItem.setView updates content ownership and length |
| 0x1000e1d00 | Module placement: top-left from the source rect, screen frame and ceil((statusItem._window height - item.view height) / 2) (0x1000e1e10..0x1000e1e6c); setFrameTopLeftPoint: only when it changed |
| 0x1001fa3c8 | Presents the module from +[NSMenu _requestMenuBarVisibility:alreadyInState:completionBlock:]'s block, run once the menu bar is visible |
| 0x10034f438 | Source rect: CGRectInset(NSAccessibilityFrameInView(source view), -2 or -10, 0) |
| 0x10015c75c / 0x10015d6ec | Global mouse-down monitor (mask 0x200000a): dismisses a visible module when the press is not in the module window |
| AppKit NSAccessibilityFrameInView | [view.window convertRectToScreen:[view convertRect:rect toView:nil]] |

REA evidence is under local/current-analysis: full-image controlcenter analysis,
raw status-controller, status-activate, module-toggle, module-press and module-gate
sessions. Saved-project symbolic exports corroborate external names omitted by
raw spans. Image SHA256 is
32af71d6a5132ffeeeaa1923f86f4ee3f79e2c4d3d7a9055cc757128cdb1e36c.

## Panel placement and switching

Tray lifetime is independent of the foreground application's menu and task
width allocation. Menu overflow does not remove tray children. The composition
cache skips tray layout when the published items, cell area and theme color
are unchanged; activation alone does not refresh status owners or redraw cells.
Task selection updates the changed selection states and Global Menu follows
the foreground owner. Coverage checks still follow activation for panel reveal
and appearance.

Module popups use the largest visible contained content child for their body
margins. Smaller keyboard helper views do not shift the horizontal anchor.
The shared popup placement calculation centres that body on the clicked cell
and preserves the shared vertical popup edge.

Each owner's source window draws itself at its panel slot and takes its own
clicks, as a status window does over Apple's bar; the panel holds only the slot
geometry it pushes to the owner. The window's convertRectToScreen: answers that
frame, so Control Center computes module placement natively from the visible
icon. These source windows are interim: [status items](STATUS_ITEMS.md) replaces
them with windowless items drawn by the panel. Global monitors in a status owner
do not receive presses on its own items,
which WindowServer delivers natively to the source. Control Center
switches modules through its own press path.
While an item's menu tracks, a press anywhere on the panel closes it without
AppKit's outside-press fade, as the Global Menu closes its titles.
Control Center's presenter (0x10036a500) dismisses the open module (0x10015cea4)
before creating the next (0x10015b980), and the module takes key focus. With
Apple's bar the front app's window therefore resigns key on open, becomes and
resigns key once on a switch, and becomes key on close (recorded inside the app);
on the panel, modules behave like the Global Menu's popups instead: the module
window does not become key, so the front window stays focused. Control Center
still dismisses it on outside presses (0x10015c75c) and switches through its
presenter. 0x10036a7f0 acts on the press and closes the
module on a release 0.5 s after the stored press. Native press/release ordering
is retained. Module placement during the swap
uses the source frame pushed on layout changes, without a host round trip; with
Apple's bar the old module is replaced by the next between consecutive 2 ms
samples, and the hosted switch now matches that. Control Center re-places the old
module, hidden, before the new one; only a window placed for the first time takes
the press, as Control Center creates a window per module.
The vertical position is KDE's (PopupPlasmaWindow::updatePosition, libplasma 6.4.6;
systemtray main.qml and Panel.qml, plasma 6.4.6): the module's visible top is
Kirigami.Units.largeSpacing (8) below the panel body while the panel floats, 0 when
docked. The visible top is the top of the module window's content views that do not
fill it: 1 pt for a module, 6 pt for Control Center's own. A module placed before
SwiftUI laid it out is placed again on the next main-queue turn.
`panel-items status` lists each tray layer's screen rect (top-left origin).

A custom item's root follows its original status window. Without native menu-bar
outputs WindowServer clips that window to 0x0 and AppKit holds the root at height 0
(an active height == 0 constraint); the item content still draws centred on it, but
no hit test enters a 0-high view. The source container hit-tests the item content
directly, at the point retargetItemEvent: clamped into it. Resizing the root instead
conflicts with AppKit's constraint.
-[NSStatusItem popUpStatusItemMenu:], which custom views call for their own menus,
anchors to that clipped window at the display's edge; for a hosted item the menu is
presented from its panel slot instead, as an item's menu property is.
Hosted sources receive native pointer movement. Their owned theme views receive
mouseEntered: and mouseExited:, which drive Icon.active hover.
AppKit highlights a status button's cell for the whole menu tracking
(-[NSControl mouseDown:] -> -[NSButtonCell highlight:withFrame:inView:]); hosted
cells and legacy drawStatusBarBackgroundInRect:withHighlight: callers turn that
into the Kirigami Icon.active highlight, as on tray icons and Global Menu titles,
while hovered or open. AppKit's selection is never drawn.
A layout for another Space keeps the published sources, so Space switches do not
recreate tray layers.

Both mouse-down and mouse-up reach the admitted native routine. Generic AppKit
tracking retargets padded-slot events and updates currentEvent. Accessibility
uses the same module activation bridge. Native action admission and model
transitions are verified separately from popup visibility and live acceptance.

## Verification

All tray owners use the shared cell layout. `tray-placement.h` centres both
panel artwork and owner-rendered content on device pixels; the same placement
also supplies raster input offsets. Generic custom views keep their natural
height inside the cell. Flipped layer-backed views are normalized before pixel
publication. `make test-status-render` checks asymmetric artwork from flipped
and unflipped drawRect and layer-backed views at 1x and 2x.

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
research/tools/click.mm supports `--window PID WINDOW_ID [X_FRACTION Y_FRACTION]`;
it rejects hidden or foreign targets. Synthetic events and model transitions alone
do not prove reliable native popup behavior.
