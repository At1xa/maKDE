# Tray rendering and interaction

## Component ownership

src/menubar/icons.cpp installs an owned NSView through NSStatusItem.view.
The original SwiftUI icon view is detached and retained only for off restoration.
No opacity changes, layout-blocking hooks or transparent native icon duplicates
are used. The owned view draws Oxygen artwork from native service state observers.
Native status registration and WindowServer menu production are separate ownership
work; replacing a renderer does not establish retirement of those services.

src/menubar/status.mm hosts owned views directly. Native parent constraints are
inactive while hosted and restored with the original parent and frame on off.
The legacy hosting path for unported custom status views retains their native tree;
it is not claimed as a renderer replacement.

## KDE geometry

Source: Plasma systemtray package/contents/ui/main.qml tasksGrid, items/AbstractItem.qml
and items/StatusNotifierItem.qml. Default scaleIconsToFit=false, iconSpacing=2,
Kirigami smallSpacing=4 and smallMedium icon=22.

Rows are bounded by item count and floor(thickness/(22+4)), with minimum one.
Cell width is 22 below 22 pt thickness and 30 otherwise. Cell height is
floor(thickness/rows). At 48 pt, six icons occupy six 30x48 cells; at 56 pt they
occupy three columns of two 30x28 cells. src/menubar/tray-geometry.hpp owns this
calculation. Complete cell bounds define both hover and clicks.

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

Hosted sources stay offscreen. Their window's convertRectToScreen: answers the
item's frame in the panel composition, so Control Center computes module
placement natively from the visible icon; point conversions are unchanged.
Global monitors in a status owner do not receive presses on its own hosted
items, as natively they are that owner's window events. The forwarded press then
reaches the item, and Control Center switches modules through its own press path.
While an item's menu tracks, a press anywhere on the panel closes it without
AppKit's outside-press fade, as the Global Menu closes its titles; the forwarded
press then opens the pressed item.
Control Center's presenter (0x10036a500) dismisses the open module (0x10015cea4)
before creating the next (0x10015b980), and the module takes key focus. With
Apple's bar the front app's window therefore resigns key on open, becomes and
resigns key once on a switch, and becomes key on close (recorded inside the app);
on the panel, modules behave like the Global Menu's popups instead: the module
window does not become key, so the front window stays focused. Control Center
still dismisses it on outside presses (0x10015c75c) and switches through its
presenter. 0x10036a7f0 acts on the press and closes the
module on a release 0.5 s after the stored press, so forwarded events keep their
order when a press waits for a tracking loop. Module placement during the swap
uses the composed frame the press delivered, without a host round trip; with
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
Hosted sources are offscreen, so AppKit tracking areas never see the real
pointer; forwarded pointer movement sends owned Oxygen views mouseEntered: and
mouseExited:, which drive their Icon.active hover.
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

`make test-status-tracking` checks tracked release coordinates, full owned-cell
hitboxes and exact constraint restoration without needing the native menu bar.
The icon-host fixture checks actual NSStatusItem view replacement, original-view
detachment, off restoration and action admission failure outside the native owner.

Physical input probes must query current WindowServer bounds and verify owner PID
and on-screen state. NSWindow.frame can be stale during Space transitions.
research/tools/click.mm supports `--window PID WINDOW_ID [X_FRACTION Y_FRACTION]`;
it rejects hidden or foreign targets. Synthetic events and model transitions alone
do not prove reliable native popup behavior.
