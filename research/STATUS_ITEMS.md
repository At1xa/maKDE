# MAK4-STATUS-ITEMS(7)

## NAME

mak4-status-items - windowless status items drawn by the panel

## SYNOPSIS

The panel is one window per menu Space. Global Menu titles and tray items are
drawn inside it from data their owners publish. Owners keep their models and
actions; nothing of theirs is on screen, hidden, transparent or parked off screen.

## DESCRIPTION

### Rules

- One panel window per menu Space holds background, tasks, Global Menu, tray and
  clock. No second window per item, per owner or per layer.
- No proxies: no CALayerHost copies, captured images of live windows or
  duplicate windows. A native component is replaced or retired, never hidden by
  transparency, alpha zero, off-screen placement or covering.
- Idle cost: with nothing changing, the panel and the processes it touches do no
  work; it redraws once a minute for the clock.
- Performance must at least surpass Apple's bar: on every path the panel and
  the owners do less work than the native path; parity is the floor.
- C for status-item logic, to remove runtime and dispatch overhead from the hot
  paths. New code, and any change larger than a minimal edit, is a C99 module
  with a plain header. Objective-C only where Cocoa requires it (AppKit
  overrides, NSView rendering). The Objective-C++ and C++ files (status.mm,
  panel-host.mm, remote-view.hpp, icons.cpp) take only minimal glue edits;
  logic changed there moves into C. C++ only with a stated concrete advantage.
  Private contracts are recovered by exact-build REA and validated by the
  smallest own-process probe before use.

### Reimplementation status

Stages 1 to 4, 6 and 10 are complete. Stages 5, 7 and 8 are in progress.
Stages 9 and 11 have not started ([stages](#stages)).

Working now, with the panel on:

- Control Center's six Oxygen items, Caffeine's custom view and plain status
  buttons ([plain buttons](#plain-status-buttons)) are windowless, drawn as
  layers of the panel window and retired from WindowServer's status bar. They
  take input, menus, popovers and module placement from their slot.
- All six Control Center items are drawn by the panel: Battery, Sound and Now
  Playing from its own state; Wi-Fi, Bluetooth and the expander from the icon
  Control Center reports ([system icons](#system-icons-from-state)). Control
  Center renders one frame per item at conversion and none after.
- The keyboard layout is drawn by the panel from the input source while mak4's
  keyboard icon is on. Apple's clock item stays inert; the panel draws its own
  clock.

Still native: every pre-existing converted item's NSStatusBarWindow (zero size,
composited nowhere), SwiftUI status views, drag removal, and
the Global Menu's model windows. The hosted source-window path remains for
items the windowless paths do not cover.

Status-item code by language:

| Language | Files |
|---|---|
| C | status-pixels.c (surfaces, Mach transport, Icon.active), status-contract.c (native admission, saved positions), status-order.c (Apple's item order), popup-place.c (popup placement), tray-grid.c (tray cells), tray-applets.c, tray-art.c, tray-battery.c, tray-keyboard.c, tray-playing.c, tray-sound.c, battery-icon.c (system icons) |
| Objective-C | status-view.m (rendering), status-views.m (AppKit answers for windowless views), status-registration.m (registration retirement), status-lifecycle.m (new item creation and restoration), status-accessibility.m (owner labels and actions), tray-accessibility.m (panel accessibility slots), icon-owner.m (weak item lookup), tray-expander.m (expander animation) |
| Objective-C++ | status.mm (owner runtime), panel-host.mm and remote-view.hpp (panel side) |
| C++ | icons.cpp (Oxygen views; Wi-Fi, Bluetooth and expander state), tray-geometry.hpp, remote-surface.hpp |

Stage 11 removes the interim paths from status.mm and panel-host.mm. Logic
left in the Objective-C++ and C++ files moves into C as later stages change it.

### Why the panel draws status items itself

Measured on macOS 14.5 (top floating 48 pt panel, 1440x900 pt display), quiet
idle measured in a background job with the terminal idle:

- Panel copies of owner windows held at system alpha zero: every owner repaint,
  even with identical pixels, invalidated the panel backdrop and re-ran its full
  blur, about 28 times per second (WindowServer 13.5 % against 3.7 % with
  Apple's bar). Removing the hidden sources and copies brought WindowServer to
  parity (3.4-3.9 % against 3.6 %).
- Owner windows at the slots then had to follow the panel by pushed frames:
  a frame of lag during animations, hiding and Space switches in the owner, and
  separate windows against the single-window rule.
- Retiring native outputs without the native status update left desktop Spaces
  at appearance 0, so AppKit kept a replicant of every status item and re-laid
  each one out per update; server-menu-status.hpp now gives every retired Space
  the panel's appearance.

Drawing published data inside the panel window removes all three: items move,
hide and switch Spaces with the panel because they are its layers, and a repaint
reaches the panel only when the item's pixels change.

### Model

Owner side, in the status runtime injected into each owner (status.mm):

- NSStatusBar and NSStatusItem are taken over so items create no AppKit status
  window and register nothing with WindowServer's system status bar.
- Each item's button or custom view lives in a windowless view hierarchy. It is
  rendered into an IOSurface only when its content changes; an unchanged
  rendering (byte comparison) publishes nothing.
- The runtime publishes per item: identity, length, scale, the surface and its
  accessibility description, through the owner's control port.
- APIs that need a window answer from the panel slot the host pushes:
  button.window and its frame and conversions, popUpStatusItemMenu:, the menu
  property and highlight, length, visibility, autosaved position and ordering,
  removal by drag.

Panel side (panel-host.mm):

- One layer per item in the panel window, its contents the owner's IOSurface.
  The host lays every owner's items out as one Plasma system tray
  (`tray-grid.c`, [KDE geometry](TRAY.md#kde-geometry)): a cell per item, the
  Control Centre expander as the tray's own column immediately left of the
  clock, and the tray's smallSpacing surplus. `tray-layout.m` caches the cells
  until item metadata, owners or the panel thickness change.
- Each raster placement carries its `cell`, also for a hidden slot. The owner
  renders the whole cell with its view centred, as mak4_status_render_cell
  draws it, and keeps the view's own width. Input and popover anchors are
  offset to where the view is drawn; the root's own origin stays zero, since
  AppKit draws nothing for a parentless view moved off it. An owner reports
  each item's content width as `length` (22 for an owned Oxygen view).
  Malformed cells are ignored; an owner keeps the last valid one. A host
  without cells leaves owners at their own sizes, and the panel shows a
  surface of another size centred, unscaled.
- A sandboxed owner (App Sandbox, e.g. ProtonVPN) registers no control port,
  and the sandbox refuses it the pixel service (`BOOTSTRAP_NOT_PRIVILEGED`,
  `mak4_status_pixels_denied`). Its items keep the hosted path, and the status
  report shows `restricted=1`. The host sends such an owner its slots as the
  `org.mak4.panel.source-layout` distributed notification, naming the
  owner's port. The source window then takes its cell, content centred, and
  its own clicks. An owner that publishes surfaces again gets its layout sent
  again, so one that was not yet listening is not left unplaced.
- Presses, releases, hover and scrolling go to the owner with their timestamps
  and are judged as the owner's own events, as remote-open is for the Global Menu.
- Accessibility is exposed by the panel and forwards actions to the owner.
- Popups (menus, Control Center modules) anchor at the slot frame and popup edge
  the host already computes (kdePanel::popupEdge).

mak4's own Oxygen system icons (icons.cpp: Wi-Fi, Bluetooth, battery, sound,
keyboard, Now Playing, Control Center) are drawn by the panel from system state,
as KDE draws them; their owner is involved only to open its module.

The Global Menu already follows this model (bar.mm publishMenus, remote-open):
titles are drawn by the panel. Its owner keeps a closed model window that holds
the pushed slot for popup anchoring; that window is replaced by the same slot
answer as status items (stage 9).

### Contracts to recover

AppKit 14.5 (UUID 61f710be91323cc2883d066365fba1ad), each by exact-build REA,
then an own-process fixture:

- Item creation and installation: -[NSStatusBar _statusItemWithLength:withPriority:],
  -[NSStatusItem _initWithStatusBar:length:priority:systemInsertOrder:],
  -[NSStatusBar _insertStatusItem:], -[NSStatusBar _createStatusItemControlInWindow:].
- WindowServer registration: -[NSStatusItem _wakeStatusItem] and
  +[NSCGSStatusItem statusItemWithWindowID:...] (SLSSystemStatusBarRegisterWindow).
- Window-dependent behaviour: button, -[NSStatusBarWindow initForStatusItem:],
  popUpStatusItemMenu:, menu tracking highlight, _updateItemForCurrentMetrics,
  replicants (_updateReplicant:, replicantConfigs), autosave and visibility,
  drag removal (_startStatusItemDrag:).
- Control Center (UUID per research/REA.md): its StatusItem subclasses, SwiftUI
  hosting, and module placement from the status window frame (0x1000e1d00,
  research/TRAY.md#native-activation).
- Transport: IOSurface hand-off from owner to host (IOSurfaceCreateMachPort over a
  Mach message, or another sendable form), including sandboxed owners that
  cannot reach the host's port (remoteSurface::publish falls back to a
  distributed notification today).

Large decompilation jobs write to research/local/decompiled (AppKit,
ControlCenter); their logs are in research/local/status-item-rea.

### AppKit contracts

Recovered from AppKit UUID 61f710be91323cc2883d066365fba1ad (Ghidra export of the
extracted image; callers through Objective-C method lists and selector stubs).

Creation: -[NSStatusBar _statusItemWithLength:withPriority:] calls
+[NSStatusItem _itemInStatusBar:withLength:withPriority:systemInsertOrder:], whose
-[NSStatusItem _initWithStatusBar:length:priority:systemInsertOrder:] creates the
item's NSStatusBarWindow (-[NSStatusBarWindow initForStatusItem:]). The item's
window is the object ivar read by -[NSStatusItem _window] (`ldr x0,[x0,#0x20]`).
-[NSStatusBar _insertStatusItem:] then calls -[NSStatusItem _wakeStatusItem],
which registers that window with WindowServer through
+[NSCGSStatusItem statusItemWithWindowID:confiningDisplayID:flags:priority:
systemInsertOrder:preferredPosition:appearance:] and registers each replicant
through statusItemReplicantWithWindowID:parent:confiningDisplayID:flags:appearance:.
-[NSStatusItem button] creates the button lazily in that window through
-[NSStatusBar _createStatusItemControlInWindow:].

Replicants: -[NSStatusItem _updateItemForCurrentMetrics] enumerates the metrics'
displays (_NSStatusItemMetricsEnumerateDisplays) and creates
-[NSStatusItemReplicant _initWithStatusBar:parent:] for each extra replicantConfig
(call at 0x184571060); _windowNeedsReplicantUpdate: schedules _updateReplicants.

Window readers besides the button: animateRemovalOfStatusItemWithCompletionHandler:,
animateFailedAdditionOfStatusItemToBarWithCompletionHandler:, _wakeStatusItem,
_updateReplicantsUnlessMenuIsTracking:, _itemContentViews, _setNavigationHighlight:,
_updateReplicant: and _allowReplication. Stage 7 takes over window creation in
_initWithStatusBar:length:priority:systemInsertOrder: and registration in
_wakeStatusItem; every reader above answers from the windowless host and slot.

| Method | Address | First words | Encoding |
|---|---|---|---|
| -[NSStatusBar _statusItemWithLength:withPriority:] | 0x183f9c36c | d503237f 6dbd23e9 a9014ff4 a9027bfd | @32@0:8d16q24 |
| +[NSStatusItem _itemInStatusBar:withLength:withPriority:systemInsertOrder:] | 0x183f9c3e0 | d503237f 6dbc23e9 a90157f6 a9024ff4 | @48@0:8@16d24q32q40 |
| -[NSStatusItem _initWithStatusBar:length:priority:systemInsertOrder:] | 0x18456fde4 | d503237f d10183ff 6d0223e9 a90357f6 | @48@0:8@16d24q32q40 |
| -[NSStatusBar _insertStatusItem:] | 0x183f9d1e0 | d503237f a9be4ff4 a9017bfd 910043fd | v24@0:8@16 |
| -[NSStatusBar _createStatusItemControlInWindow:] | 0x183f9d860 | d503237f 6dbc2beb 6d0123e9 a9024ff4 | @24@0:8@16 |
| -[NSStatusItem _wakeStatusItem] | 0x184570110 | d503237f d10203ff a9026ffc a90367fa | v16@0:8 |
| -[NSStatusItem _updateItemForCurrentMetrics] | 0x184570370 | d503237f a9be4ff4 a9017bfd 910043fd | v16@0:8 |
| -[NSStatusItem button] | 0x184571c1c | 1428af89 (tail branch) | @16@0:8 |
| -[NSStatusItem _window] | 0x183f9d47c | f9401000 d65f03c0 | @16@0:8 |
| -[NSStatusBarWindow initForStatusItem:] | 0x18456d424 | d503237f d101c3ff 6d012beb 6d0223e9 | @24@0:8@16 |
| -[NSStatusItem popUpStatusItemMenu:] | 0x18456fab0 | d503237f a9bc5ff8 a90157f6 a9024ff4 | v24@0:8@16 |
| -[NSStatusItem setMenu:] | 0x18456f8c0 | d503237f a9be4ff4 a9017bfd 910043fd | v24@0:8@16 |
| -[NSStatusItem setLength:] | 0x18456f2b0 | d503237f d10103ff 6d0123e9 a9024ff4 | v24@0:8d16 |
| -[NSStatusItem setVisible:] | 0x184571ad8 | d503237f a9bd57f6 a9014ff4 a9027bfd | v20@0:8B16 |
| -[NSStatusItem _uninstall] | 0x1845712f8 | d503237f a9be4ff4 a9017bfd 910043fd | v16@0:8 |
| -[NSStatusItem _startStatusItemDrag:] | 0x184571918 | d503237f a9be4ff4 a9017bfd 910043fd | v20@0:8B16 |
| -[NSStatusItem _autosavePosition] | 0x1845715c0 | d503237f 6dbd23e9 a9014ff4 a9027bfd | v16@0:8 |
| -[NSStatusItem _preferredPosition] | 0x18457137c | d503237f a9be4ff4 a9017bfd 910043fd | f16@0:8 |
| -[NSStatusBar removeStatusItem:] | 0x183f9c2d0 | 1440f04c (tail branch) | v24@0:8@16 |
| -[NSStatusItem _updateReplicants] | 0x183f9d028 | d503237f d10443ff a90d5ff8 a90e57f6 | v16@0:8 |
| -[NSStatusItem _removeAllReplicants] | 0x184572908 | d503237f d10483ff a90d6ffc a90e5ff8 | v16@0:8 |

### Control Center contracts

Control Center UUID 222bb8872e443d95bed581f8c80d8805. Its Swift symbols are
stripped; `research/tools/reverse label ControlCenter StatusItem Module --pid PID`
reads Objective-C method names from the running process (a terms list that matches
no class in the ControlCenter image aborts the run), imports them and decompiles.
Labels: research/local/ControlCenter-runtime-methods.tsv.

- ControlCenterApp.StatusItem (init 0x1003508c4) subclasses NSStatusItem, with
  ClockStatusItem (init 0x100195f44) and CompactClockStatusItem (0x100196390). It
  overrides windowDidResize: (0x100350540), so it observes its status window,
  _startStatusItemDrag: (0x10034f824), _participatesInNavigationLoop
  (0x100350538) and allowsVibrancy/setAllowsVibrancy: (0x10034f514/0x10034f524).
  StatusItem.StatusItemDelegateProxy handles userRemovedStatusItem: (0x1003506bc).
- ModuleDragSession (private class) receives userRemovedStatusItem: and
  userReturnedStatusItemToBar: (0x1003717ec/0x100371858) for drag removal.
- ControlCenterApp.ModuleWindow is the module popup: _adjustWindowToScreen
  (0x100222d64), _setModalWindowLevel (0x100222d94), canBecomeMainWindow, shadow
  options. Placement from the status window frame is at 0x1000e1d00
  ([tray](TRAY.md#native-activation)).

Stage 6 must answer the module placement from the slot; stage 8 must deliver userRemovedStatusItem: and
userReturnedStatusItemToBar: to these delegates.

The arm64e slice SHA-256 is
`32af71d6a5132ffeeeaa1923f86f4ee3f79e2c4d3d7a9055cc757128cdb1e36c`;
the universal executable SHA-256 is
`fd10ad9209aad312ef62fdc9e73e027e0517b00051749729887c8a11b4832d81`.
The entries below come from the saved Ghidra exports, checked byte-for-byte
against that UUID's arm64e slice (`__TEXT` VM address 0x100000000, file offset
0). Encodings come from the saved live Objective-C labels. Words are listed as
32-bit instruction values, from the entry through at most its first 16 bytes;
shorter entries list their complete instruction range. These are static
contract checks, not successful live fixture observations.

| Method | Address | First words | Encoding |
|---|---|---|---|
| -[StatusItem init] | 0x1003508c4 | d503237f a9be4ff4 a9017bfd 910043fd | @16@0:8 |
| -[ClockStatusItem init] | 0x100195f44 | d503237f a9be4ff4 a9017bfd 910043fd | @16@0:8 |
| -[CompactClockStatusItem init] | 0x100196390 | d503237f a9be4ff4 a9017bfd 910043fd | @16@0:8 |
| -[StatusItem windowDidResize:] | 0x100350540 | d503237f a9bc5ff8 a90157f6 a9024ff4 | v24@0:8@16 |
| -[StatusItem _startStatusItemDrag:] | 0x10034f824 | d503237f a9be4ff4 a9017bfd 910043fd | v20@0:8B16 |
| -[StatusItem _participatesInNavigationLoop] | 0x100350538 | 52800020 d65f03c0 | B16@0:8 |
| -[StatusItem allowsVibrancy] | 0x10034f514 | 52800000 d65f03c0 | B16@0:8 |
| -[StatusItem setAllowsVibrancy:] | 0x10034f524 | d65f03c0 | v20@0:8B16 |
| -[StatusItemDelegateProxy userRemovedStatusItem:] | 0x1003506bc | d503237f a9be4ff4 a9017bfd 910043fd | v24@0:8@16 |
| -[ModuleDragSession userRemovedStatusItem:] | 0x1003717ec | d503237f a9bd57f6 a9014ff4 a9027bfd | v24@0:8@16 |
| -[ModuleDragSession userReturnedStatusItemToBar:] | 0x100371858 | d503237f a9bd57f6 a9014ff4 a9027bfd | v24@0:8@16 |
| -[ModuleWindow _adjustWindowToScreen] | 0x100222d64 | d65f03c0 | v16@0:8 |
| -[ModuleWindow _setModalWindowLevel] | 0x100222d94 | d503237f a9be4ff4 a9017bfd 910043fd | v16@0:8 |
| -[ModuleWindow canBecomeMainWindow] | 0x100222d74 | 52800020 d65f03c0 | B16@0:8 |
| -[ModuleWindow shadowOptions] | 0x100222de0 | d2800000 d65f03c0 | Q16@0:8 |

Class names in the table omit the `ControlCenterApp` Swift namespace;
StatusItemDelegateProxy is nested under StatusItem and ModuleDragSession has a
private Swift discriminator. `_adjustWindowToScreen` is a no-op on this build;
it does not compute the popup's position. Placement must use the separate
status-window-frame path at 0x1000e1d00.

The resize delegate at 0x100350540 calls the background update at 0x10034f048.
That path obtains `view` through the selector stub at 0x100520780, calls
`lockFocus` at 0x100350e34, then calls
`drawBackgroundInRect:inView:highlight:` at 0x100350e64 through stub 0x1005204a0.
The same update runs from other triggers: AppKit's menu-bar visibility change
(`_MenuBarVisChangeCompleted`, entering or leaving fullscreen) and a module
notification path (0x10015c3d8). `-[NSView lockFocus]` throws for a view with no
window, which aborted Control Center twice on this build. For a windowless view
inside a converted item, NSView's `lockFocus` and `unlockFocus` therefore answer
with a one-pixel scratch context, whatever the trigger (not during the runtime's
own render); the panel draws the item and
`drawStatusBarBackgroundInRect:withHighlight:` already turns the native
highlight into Icon.active. `make test-status-drawing` locks and unlocks focus on
a converted view.

### Own-process baseline fixture

`make build/status-baseline-probe AUTO_INSTALL=0` builds the Objective-C
fixture. Run
`MAK4_PANEL_CHANNEL=status-baseline build/status-baseline-probe OUTPUT.json`
in the logged-in graphical session after checking
`pgrep -fl 'panel-items panel'`. The convenience target
`make probe-status-baseline AUTO_INSTALL=0` uses
`research/local/status-baseline/result.json`, archives an existing report under
a unique `.previous.*` name, and checks the running panel. When the panel is
running, test glue uses installed `mak4 panel off` to restore native outputs
and height before the probe, then restores `mak4 panel on` on exit, including
probe failure. A process-list error aborts the test before changing live state.
The direct command requires the native bar to be restored already: with native
outputs retired, AppKit may give the status window a zero-height frame, which
cannot anchor the baseline popover.

The fixture checks the AppKit UUID, `_window` encoding and both recovered
instruction words before reading the status-window ivar at offset 0x20. It
creates one native status item, observes its window before the button getter,
checks stable button/window identity and target/action, opens and cancels the
item's native menu, then shows and closes a popover anchored to the button.
The report includes native window and button geometry and menu/popover lifecycle
observations. Cleanup removes only its own status item and closes its popover.
It installs no hooks and changes no production lifecycle or user settings.
The channel is required at process launch so the running panel excludes this
owner from status-item attachment. Reports include intermediate window states
and `passed`; assertion failures preserve partial observations and an `error`.

A successful run must produce the JSON report with `passed` true; process exit
status alone does not establish success because AppKit can exit during
application initialization.

Verified on the admitted AppKit build with native outputs restored: creation
allocates an NSStatusBarWindow before the button getter, initially with a zero
frame. After settling, a 48-point item has a 64-by-24-point window and a
48-by-22-point button. Target/action fires once. Native menu tracking opens and
closes, then a button-anchored popover shows in its own _NSPopoverWindow and
closes. The status item's window and the button's window retain their original
identity across both operations. Native placement changes the window's origin
during menu tracking; its initial origin is not a stable popup anchor.

The live fixture and `make test AUTO_INSTALL=0` pass in the logged-in graphical
session, installation succeeds, and the panel is restored afterward. Stage 1
is complete.

### IOSurface transport fixture

`make probe-status-surface AUTO_INSTALL=0` builds and runs the stage 2 probe.
It checks the running panel first, opens one disposable receiver window, and
uses only its own per-process bootstrap service and child processes. Evidence
is written to `research/local/status-surface/result.json`; existing evidence is
archived under a unique `.previous.*` name before rerunning. Alternatively,
invoke `build/status-surface-probe OUTPUT.json` with a new
path after checking the panel state.

The sender renders three 4-by-4 BGRA candidates: two identical buffers and one
changed buffer. Byte comparison suppresses the identical rendering before
surface allocation and publication. The two published IOSurfaces travel as
Mach port descriptors; the receiver checks the kernel audit token against its
own child PID, locks and compares the received pixels, and sets the IOSurface
as a layer's contents in its visible window. Published surfaces are immutable;
the queued Mach descriptors retain them until receipt. The sender waits for a
final acknowledgement after the receiver verifies both frames. Sends are
nonblocking; receipt, acknowledgement and child exit have bounded waits.
Cleanup destroys the receiver's own receive right and checks that the service
becomes unknown within two seconds. It does not register a null service port.

A second sender installs the explicit sandbox profile
`(version 1)(allow default)(deny mach-lookup)` and records whether it can look
up the same service. This isolates denied service reachability; it is not a
survey of App Sandbox entitlements or third-party owners. A denied lookup
still needs a different transport path before supporting those owners.

Live transfer publishes two frames from three candidates, verifies receiver
layer contents and suppresses one identical rendering. The restricted sender's
lookup returns 1100 (`BOOTSTRAP_NOT_PRIVILEGED`). The probe builds and passes
static analysis. Destroying the receive right removes the service, verified by
lookup result 1102 (`BOOTSTRAP_UNKNOWN_SERVICE`). The live probe passes and
`make test AUTO_INSTALL=0` and installation succeed. Stage 2 is complete.

### Owned-view rendering fixture

`make build/menubar-icon-host-test AUTO_INSTALL=0` builds the existing renderer
test with its windowless prerequisite check. Run
`build/menubar-icon-host-test --windowless-only` from the checkout after checking
the panel process. This mode creates no status item and does not toggle the
panel. It instantiates the real Oxygen Wi-Fi view with no window, renders its
layer into an IOSurface, checks nonempty pixels and byte stability for unchanged
artwork, then checks that hover changes and restores those pixels. The view's
window remains nil and AppKit's window list must remain unchanged.

The fixture builds and passes live: unchanged artwork is byte-stable, hover
changes and restores the pixels, and rendering creates no AppKit window.
The reusable allocation, surface locks, byte comparison and Mach publication
live in the C99 module `src/menubar/status-pixels.c`. The Cocoa layer-rendering
adapter is Objective-C (`status-view.m`); the existing Objective-C++ fixture
uses it to exercise the actual C++ Oxygen renderer. Both fixtures now link the
shared C implementation; this refactoring builds and passes static analysis,
the C-only test (`make test-status-pixels AUTO_INSTALL=0`), and the windowless
Oxygen fixture. The C test checks allocation, byte comparison, BGRA contents,
the Mach packet and queued-surface lifetime after the sender releases its own
reference. The two-process receiver also passes with the shared C packet.
Queue-full and invalid-destination checks verify that failed sends return all
temporary Mach rights without increasing caller reference counts.

### Owned-view publication

In integrated mode, a view declaring both `mak4OwnTrayView` and
`mak4WindowlessTrayView` is detached into a windowless hierarchy. The runtime
creates no source NSPanel for it. Its native parent and constraints are retained
for exact restoration. The AppKit answers below are in status-views.m; the status
runtime only tells it which converted item holds a view. Converted views keep
their own classes: KVO's
`NSKVONotifying_` setters key on the object's exact class, and changing it
stopped an observed view (Caffeine) from repainting. While panel mode is on,
NSView's `setNeedsDisplay:` and `setNeedsDisplayInRect:` mark the item when a
windowless view inside it, the root or a subview, needs display; views in a
window return after one check. Bursts coalesce into one layout pass and only
dirty items render. Views with `updateLayer` render their layer tree; others
draw through `displayRectIgnoringOpacity:inContext:`, since a windowless view
gets no display cycle to refresh its layer. The status report lists each raster
item's renders and publishes (`rasterItems`) and `rasterMarks`.

Geometry metadata identifies the item by its existing native window number.
Publication starts after the host returns that identity in a slot layout, so
the receiver can reject frames for unknown or retired items. The host returns
every raster item it knows, with an empty frame and `visible` false when no
panel shows its slot (hidden fullscreen panel, another Space), so a hidden
panel does not leave the item unpublished. Changed surfaces
travel through `org.mak4.panel.status-pixels`; the C receiver verifies the kernel
audit token's effective UID and derives the owner PID from it. Pixel delivery
updates only that item's layer contents. It does not trigger a panel layout or
backdrop redraw. Unchanged renderings publish nothing. Queue-full sends request
a pushed retry after the host drains its queue; no idle timer polls either side.
An owner containing only converted views needs no native Space-topology query
for pixel updates: its layers already move with the panel.
The host watches each status owner's kernel process-exit event, including
background agents without Workspace application notifications. Exit drops its
geometry, item metadata, surface cache and watch source without polling. Watch
tokens prevent a canceled callback from retiring a newer registration.

`make test-status-drawing AUTO_INSTALL=0` exercises the owner runtime with an
isolated receiver, including a first frame from a hidden-slot acknowledgement,
changed and unchanged pixels, absence of a source window/context, and native
restoration. The panel receiver model test checks
layer contents, cache retirement and rejection of late frames. C tests and the
receiver model and owner-runtime fixture pass. The process-exit check also
passes in its own fixture.

Installed, with the panel on: all six Control Center Oxygen items are raster and
pixel-bound, and no mak4 source panel exists for them. The panel now draws
their slots itself ([system icons](#system-icons-from-state)); Caffeine's is
the raster layer left in each panel window. Over 20 idle seconds the owner rendered and
published nothing; WindowServer used 3.0 %, Control Center 1.0 % and the panel
0.0 %. Their zero-size NSStatusBarWindows remain: AppKit status registration
is retired in stage 7. Stage 3 is complete.

### Input for converted items

A raster slot view (remote-view.hpp) takes the presses, releases, scrolling
and crossings over its slot and sends them through the owner's control port as
`remote-input WINDOW TYPE X Y TIMESTAMP DELTA`, in the item root's points with
the panel event's time. The owner (status.mm deliverInput) gives presses and
scrolling to the view under the point and crossings to the root, counts the
press and makes the item the pressed entry for module placement. A press on a
visible raster slot is withheld from Control Center's dismissing global
monitor, as a press on a source window is.

The delivered event belongs to the item's native status window and is
NSApp.currentEvent while delivered, as AppKit makes a dispatched event current.
Control Center's status action (0x10036a970) passes `[NSApp currentEvent]` to
its menu coordinator (0x10036a500), which judges the press by the event's type
and timestamp (0x10036a7f0); with a stale current event it opened no module.

A press on an item with a menu presents that menu from the slot instead, and
popUpStatusItemMenu: presents from the slot while the slot is shown, as for a
source window (status.mm present); `make test-status-drawing` checks a forwarded
press presenting a converted item's menu.

Modules are placed as libplasma places an applet popup (popup-place.c `popup_place`,
from TransientPlacementHelper::popupRect, 6.8.2): content centred on the slot,
its panel-side edge on the host's popup edge (kdePanel::popupEdge, shared through
`popup_edge_top` with the Global Menu and task menus), slid inside the screen less the
system tray's margin, `largeSpacing` while the panel prefers floating applets
(sent as `popupSpacing` with each placement). The module window's transparent
margins are measured from its content views after laying them out, so a module
is placed once; nothing is specific to Control Center. The owner's requested point only identifies which item's module it is:
with no window, `NSAccessibilityFrameInView` on the item view returns the view's
own bounds, so boundModule compares against the root's bounds for a raster item
and against the source window's frame otherwise.

Core Animation does not run in a windowless tree (no presentation layer; the
animation is dropped at the next transaction), so animated owned artwork steps
itself: the Oxygen expander's 100 ms linear phase is set per frame on the main
queue and each step publishes one frame.

The host accepts a frame for any raster item in the owner's published surfaces.
Owner widths arrive on a separate channel; requiring them dropped frames that
arrived first after a panel restart, leaving slots empty. `pixelRejects` in the
host status counts rejected frames.

Live, with the six Control Center Oxygen views converted: crossings re-render
and publish the hovered artwork; a press on Battery, Wi-Fi or Sound opens its
module with its top at the panel's popup edge (CG y 55 on a desktop Space with
edge 58, 47 on a fullscreen Space with edge 48), clamped to the screen's right
edge plus the module's shadow margin; a second press closes it. The Oxygen
views declare `mak4WindowlessTrayView` and the icon fixture checks its encoding.
Stage 4 is complete.

### Third-party custom views

Under `customViews`, a custom item view that declares nothing converts like an
owned view (root = the item's view); its owner draws it and the panel shows its
pixels. Presses, menus and popUpStatusItemMenu: work as for owned views.

Such views often open an NSPopover relative to themselves. On AppKit 14.5,
`-[NSPopover showRelativeToRect:ofView:preferredEdge:]` (encoding
`v64@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16@48Q56`) raises unless the view has a
window, logs and returns unless that window `isVisible`, places the popover from
the window's frame and screen (`_NSPopoverGetPositioningRect`,
`_NSPopoverGetPositionOnScreen`) and attaches it as a child window. The native
status window cannot anchor it: with native outputs retired it is zero-height.

A raster item answers with an anchor: a deferred NSWindow object framed at the
item's slot that reports itself visible and is never ordered in, so WindowServer
has no window for it (window number -1). The popover is AppKit's own, placed and
shown from that geometry; no window is added per item. Without a shown slot the
popover is not shown, rather than raising in the owner. `make test-status-drawing`
converts a custom view, forwards a press, and checks that its popover shows
centred on the item from an anchor with no WindowServer window.

Live: Caffeine's custom view is converted (one raster layer per panel window)
and has no on-screen window. SwiftUI status views remain for this stage: a
fixture needs Swift (NSHostingView cannot be built from Objective-C), which the
language policy excludes, and the only live SwiftUI items, Control Center's, are
replaced by the Oxygen views; they convert through the same path when present.

### Plain status buttons

A plain NSStatusBarButton converts too, while the panel configuration's
`windowlessButtons` is true (the default). On AppKit 14.5 the button sits alone
in a wrapper NSView inside NSStatusBarContentView. The wrapper's width
constraint (priority 501) is the item's length, which AppKit updates for title,
image and length changes even with the wrapper out of the window; its height
constraint is 22 pt at priority 250 (own-process probe). The wrapper is the
windowless root: its constraints to the content view are deactivated, a
required 22 pt height is added so layout cannot stretch it, and it keeps the
bar's appearance (vibrant dark), so template images tint as natively. The
wrapper itself draws nothing; the button is rendered, centred on whole device
pixels in a cell of the root's width and the panel's height
(mak4_status_render_cell).

The button never receives mouseDown: NSControl tracks a press in a loop that
waits for this process's own release, which goes to the panel. The runtime
judges the press as the cell would (status.mm buttonInput): the action on the
events its `sendActionOn:` mask names (read by setting it back), with the
delivered event current, nothing while disabled, and Icon.active while held,
open or hovered. Icon.active is applied to the rendered pixels in place
(mak4_status_pixels_highlight): a 64 KB table of one byte per alpha and
component, built once, replaces icon.frag's pow per component. Menus,
popUpStatusItemMenu: and AppKit's highlight go through the same proxies as a
hosted button. Restoration removes the added height and appearance, gives back
the button's and cell's classes, re-parents the wrapper and reactivates its
constraints.

`make test-status-drawing` converts a plain item and checks: no parent or new
window, retired registration, a 48 pt cell with the button centred, Icon.active
on press, one action per release, right presses only with a right-mouse mask,
a wider cell after a longer title, and exact restoration. Fixtures that test
the hosted path set `windowlessButtons` false.

Live: TextInputMenuAgent's item is windowless and retired; with the input menu
hidden it renders nothing.

### Registration

AppKit 14.5 registers an item with WindowServer through its NSCGSStatusItem
(`_cgsItem`, NSStatusItem ivar at offset 8; replicants keep their own in
`_replicants`). `-[NSCGSStatusItem setInstalled:]` (`v20@0:8B16`) marks it in
an AppKit transaction (`NSCGSStatusItemMark_`); the commit calls
`SLSTransactionSystemStatusBarRegisterSortedWindow` (replicants:
`...RegisterReplicantWindow`) while installed and
`SLSTransactionSystemStatusBarUnregisterWindow` otherwise. Hiding and showing an
item installs it again; length and content changes do not.

Own-process probe with the native bar restored: a registered item is laid out by
WindowServer (x 972); uninstalled, a length change leaves it unplaced; installed
again it is laid out (x 962). No client query reports the registration:
`SLSSystemStatusBarGetWindowPreferredPosition` returns FLT_MAX for a registered
item too.

status-registration.m uninstalls a converted item and its replicants and keeps
`setInstalled:` at NO for registrations whose window or replicant parent belongs
to one, so showing the item does not register it again; unhosting installs it as
AppKit had it (when visible). `make test-status-drawing` checks retirement, a
hide/show and restoration; the status report counts `retired` items. Live, the
seven converted items (six Control Center, Caffeine) are retired; `panel off`
lays all native items out in Apple's bar in their order.

For items created before the runtime starts, the converted items'
NSStatusBarWindows still exist. With native outputs retired
WindowServer gives a status window zero size at the display edge and reports it
off screen from creation (own-process probe: x 1440, 0 by 0, onscreen 0), so it
is composited nowhere; ordering it out changes nothing server-side. It remains
AppKit's item object and the item identity of the panel protocol (its window
number). Removing it means answering every AppKit reader of `_fWindow` (button
creation, replicants, menus, drag, autosave) from the slot; owner discovery
also reads layer-25 windows after WindowServer's 0x335 notification. Migrating
those existing items and initial owner discovery remain for stage 7.

Main-thread base `NSStatusItem` instances created after the runtime starts use
`status-lifecycle.m`. Subclass constructors retain their current path until
their window-dependent initialization is covered by a fixture.
On the admitted AppKit build it suppresses `NSStatusBarWindow` allocation only
inside the status-item constructor and replaces wake, replication and metrics
for those items. AppKit still owns the item, native button, menu, target/action
and visibility preference. The item has neither `_fWindow` nor `_cgsItem`.
Its identity is a monotonic 64-bit value outside the native window-ID range;
the host's slot and pixel protocol treat it as opaque data. Creation, content,
length, visibility and removal notify the panel directly, without a native
registration event. Older items retain their current path. Icon ownership is a
weak item reference in `icon-owner.m`, independent of the native window. Its
admitted `_statusItems` inventory finds logical owners, including windowless
items, and observes local item changes alongside the remaining native-window
path. `status-contract.c` owns shared build and ivar admission checks.

Restoration allocates the required native windows before moving any view. A
failed allocation retains the windowless models and hooks for a later retry;
partial attachment is rolled back. Restoring assigns AppKit's manually managed
object ivars with `object_setIvarWithStrongDefault`, restores the original button
or custom view, then wakes the native item. Later method wrappers keep their
predecessor across unhook/rehook. Views requiring `NSHostingView` retain the
hosted path until their windowless rendering and input contract is covered.

`make test-status-lifecycle` checks native-window-free construction, stable
button identity, content/length/visibility, removal, failed restoration and
wrapper rehooking. `make test-status-created` loads the runtime before creating
an item and checks pixel publication, panel input, absence of a source window
and restoration of the same native button.
`make test-icon-owner` checks native inventory admission, windowless lookup,
weak owner lifetime and observer retirement. Icon shutdown restores the clock's
original requested length before clearing its weak owner reference.

### Ordering

Tray items keep Apple's order, whose input is AppKit's saved position:
`-[NSStatusItem _preferredPosition]` (`f16@0:8`) reads the item's
`NSStatusItem Preferred Position NAME` default, the distance from the bar's
trailing edge, or answers FLT_MAX without one; `_wakeStatusItem` registers it
with WindowServer. Retired native windows all stand at the display edge, so
their frames carry no order. `mak4_status_preferred_position`
(status-contract.c) calls the method on the admitted AppKit build only.

Owners order their items and report each saved position as `position` and
the item's identity as `sequence` (a hosted item's `window` is its later
host); the host orders every owner's items together before the tray grid
(status-order.c): saved positions from the clock, then items without one by
identity, oldest first, as WindowServer adds each new item at the far end.
Native window numbers grow over time; items created windowless after the
runtime started have larger identities. `make test-status-order` checks the
order, `make test-status-lifecycle` the contract read with and without a
saved position. Live: Control Centre's six items follow their saved
positions, then Caffeine and ProtonVPN in creation order.

### Accessibility

Converted tray slots expose an accessibility button in the panel, named from
the owner's accessibility label, button title, tooltip or process name.
`status-accessibility.m` publishes the label and action availability with the
item's surface metadata. Disabled controls and custom views with neither a
menu nor an accessibility press implementation report an unavailable action.
Label and action exceptions are contained in the owner; later updates can
recover. No polling or additional rendering is scheduled for accessibility.

`tray-accessibility.m` exposes only attached, visible, nonempty, labelled slots
on the active Space.
A press sends `remote-ax` with the opaque item identity to the runtime port
published with that slot. The owner checks that it is still running in panel
mode and that the matching item is rasterized, visible and placed. It opens
the item's menu through the existing slot-based presenter, or invokes the
custom view's accessibility press. A plain button sends its target/action
directly: AppKit's NSStatusBarButton accessibility press refuses a windowless
button. Neither path synthesizes a pointer gesture. Panel delivery is
asynchronous: success means the control-port send succeeded, not that an
owner action completed. Removed or replaced runtimes refuse stale requests.

`make test-tray-accessibility` checks hidden, detached and disabled slots,
unavailable delivery followed by recovery, and owner exceptions followed by
recovery. `make test-status-drawing` checks a real converted status button's
action, disabled rejection, malformed identity rejection, and hide/show
recovery. Rich custom accessibility descendants, explicit keyboard traversal,
and VoiceOver acceptance remain. Hosted sources retain their native path.

### System icons from state

A converted view that answers `mak4TrayApplet` (`@16@0:8`) with an applet name
is drawn by the panel, as Plasma's applets draw themselves. The owner runtime
adds the name as `applet` to the item's slot metadata, with `icon` and `label`
when the view answers `mak4TrayAppletIcon` and `mak4TrayAppletLabel`
(`@16@0:8`). The host draws the item when it tracks the applet's state itself
(`tray_applets_known`) or the metadata carries an icon. It then shows its own
cell in the slot instead of the owner's pixels and returns `drawn` true in the
item's slot layout, also for a hidden slot. The runtime calls `mak4PanelDraws:`
(`v20@0:8B16`) on the view and renders and publishes no pixels for the item.
`drawn` false, or unhosting, makes the view draw again. Input, menus and module
placement go to the owner unchanged.

Two sources of state:

- Panel-tracked: battery, sound, nowplaying and keyboard. The view stops
  tracking while the panel draws it; the host's C modules follow the system.
  TextInputMenuAgent's item is a plain button of AppKit's class, so icons.cpp
  names its applet with an associated object (`mak4TrayApplet`) while its
  keyboard icon is on; the runtime reads one where the view has no such
  selector, asking the button rather than its wrapper.
- Owner-tracked: wifi, bluetooth and controlcenter. Wi-Fi and Bluetooth state
  needs Control Center's privacy entitlements (CoreWLAN, IOBluetooth); the
  expander's is whether Control Center's module is open. The view keeps
  tracking it and reports only icon and label. A changed icon marks the item; its next layout
  publishes the metadata, which the runtime sends only when it differs.

The panel side is C:

- tray-applets.c holds the panel-tracked applets' icons and labels, notifies
  the host once per change and draws cells. A slot's TrayCell remembers the cell
  it drew; tray_cell_draw renders only when the icon, label, size, scale, hover
  or colour differ, so layouts and notifications for unchanged slots cost a
  comparison. A cell is the 22 pt Oxygen icon with its label before it, centred
  in the slot, system font at 13 pt, 3 pt gap; hover uses the Icon.active
  variant.
- tray-art.c loads the Oxygen tray artwork (assets/oxygen-tray NAME/22.png and
  44.png), caches it and makes Kirigami's Icon.active variant.
- tray-battery.c: the internal battery, named by battery-icon.c as Plasma's
  BatteryIcon.qml names it. notify(3) posts on a percentage, power-source or
  battery-set change; a burst is read once on a later main-queue turn. Control
  Center's BatteryShowPercentage adds the percentage label.
- tray-sound.c: the default output's volume and mute, by plasma-pa's thresholds
  (muted or 0, up to 25 %, up to 75 %, the rest). CoreAudio listeners and reads
  run on a private serial queue and read only the property that changed; the
  main queue hears only an icon change.
- tray-keyboard.c: the selected input source, read on HIToolbox's change
  notification (distributed center, main run loop): the first language's code
  without its region as the label, or the input-keyboard icon without one. A
  label-only cell draws no artwork.
- tray-playing.c: MediaRemote's playing state, read on its change notification
  through the local notification center. At most one request to mediaremoted is
  in flight; a burst costs one more read. The registration is never undone,
  since in Control Center that would switch off its own.

- tray-expander.m (Objective-C, for Core Animation): ExpanderArrow.qml's two
  arrows, which turn half a turn and cross-fade linearly over 100 ms when the
  reported icon flips between arrow-down and arrow-up, at a constant rate from
  wherever a reversal stands. The animation runs in the panel window, so
  neither process draws its frames.

icons.cpp uses tray-battery.c, tray-sound.c and tray-playing.c for the same
items when it draws them itself (menu-bar extras without the panel).

`make test-tray-battery`, `test-tray-sound`, `test-tray-playing`,
`test-tray-keyboard`, `test-tray-applets` and `test-tray-expander` check
artwork, thresholds, one report per change, stopping, that a cell draws only on
a change, and the expander's turn. In the host status each applet slot ends in
the icon it shows (`tray/PID/WINDOW={...}=audio-volume-low`); the
owner's `rasterItems` mark panel-drawn items `=panel`.

Live: every panel window draws all six Control Center items; Control Center
renders none after the first frame. Volume and mute changes
reach the slot icon (medium at 50 %, muted, low at 12 %).

## STAGES

Each stage builds, passes `make test AUTO_INSTALL=0`, is installed and checked
live, and is committed on its own. Until a stage covers an owner, that owner
keeps the current path; no stage adds a hidden or duplicate component.

1. Complete: REA of the contracts above (AppKit, Control Center and the own-process
   baseline fixture verified, full suite passed, installed); record addresses,
   instruction words and type encodings in this document. Own-process fixture:
   an app with one status item
   whose creation, button, menu and popover are observed without changes.
2. Complete: transport probe: two own processes hand an IOSurface over, the receiver shows
   it as layer contents, an unchanged rendering sends nothing; a sandboxed
   sender's reachability is recorded.
3. Complete: panel drawing for mak4's owned Oxygen views (status.mm owned views): the owner
   renders on change and publishes; the panel draws the item. The owner's source
   window for those items is no longer created.
4. Complete: input for converted items: press, release, hover and scroll with timestamps;
   native actions and menus; popUpStatusItemMenu: at the slot.
5. In progress: third-party items: custom views and plain buttons are
   windowless (fixtures, Caffeine, TextInputMenuAgent); SwiftUI views remain.
6. Complete: Control Center modules: placement from the slot frame; switching
   between modules as today (research/TRAY.md#panel-placement-and-switching).
   Modules use popup_place from the slot; a switch re-places the old module where
   it stands and places the new one once (traced live).
7. In progress: registration replacement: owners create no AppKit status window and register
   nothing with WindowServer. Owners started after `panel on` and restarted owners
   announce themselves to the host instead of WindowServer's 0x335 notification.
   `panel off` re-creates the native items exactly (order, visibility, autosave).
8. Accessibility, drag removal, ordering and visibility from the panel.
   Ordering from saved positions is in place ([ordering](#ordering)); drag
   reordering, which saves new positions, is not. Converted slots expose
   labelled accessibility buttons and forward presses ([accessibility](#accessibility));
   rich custom accessibility and explicit keyboard traversal remain.
9. Global Menu model windows replaced by the same slot answer; accessibility of
   the panel-drawn titles.
10. Complete: system icons from state in the panel, in C: Control Center's six
    items and the keyboard layout.
11. Removal of the interim paths: owner source windows (status.mm hostedInput,
    entry->host), DesktopCopies (space-windows.hpp), layer-context publication
    (remoteSurface::context) and MAK4RemoteSurfaceView slot geometry for the tray.

## VERIFICATION

Failure recovery, close handling, method-wrapper ownership and receive-port
lifetime are specified in [runtime failures](RUNTIME_FAILURES.md).

- Idle: quiet measurement as in the reasons above; WindowServer, the panel and
  every owner at or below Apple's bar; kawase-status blur renders 0 per second.
- Window list: no owner window on screen, ordered out or off screen for a
  converted item (build/top-windows, CGWindowListCopyWindowInfo per owner).
- Behaviour: animation, fullscreen reveal, Space switches, Mission Control fade,
  popup anchoring, owner restart and exact `panel off` restoration.
- Visual acceptance is the user's; measurements and fixtures cover the rest.

## SEE ALSO

[Tray](TRAY.md), [native ownership](MENU_BAR_RETIREMENT.md),
[Space lifecycle](NATIVE_BAR_SPACES.md), [native analysis](REA.md),
[checklist](../PANEL_CHECKLIST.md).
