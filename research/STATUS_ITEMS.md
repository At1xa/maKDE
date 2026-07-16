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
- Performance must at least match Apple's bar; the panel does less work than the
  native path wherever it can.
- C first, Objective-C where Cocoa is required, C++ only with a stated concrete
  advantage. Private contracts are recovered by exact-build REA and validated by
  the smallest own-process probe before use.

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

- One layer per item in the panel window, its contents the owner's IOSurface,
  placed by the KDE tray geometry (tray-geometry.hpp).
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

Stage 6 must answer windowDidResize: observation and the module placement from
the slot; stage 8 must deliver userRemovedStatusItem: and
userReturnedStatusItemToBar: to these delegates.

## STAGES

Each stage builds, passes `make test AUTO_INSTALL=0`, is installed and checked
live, and is committed on its own. Until a stage covers an owner, that owner
keeps the current path; no stage adds a hidden or duplicate component.

1. REA of the contracts above (AppKit and Control Center recorded; the own-
   process fixture remains); record addresses, instruction words and type
   encodings in this document. Own-process fixture: an app with one status item
   whose creation, button, menu and popover are observed without changes.
2. Transport probe: two own processes hand an IOSurface over, the receiver shows
   it as layer contents, an unchanged rendering sends nothing; a sandboxed
   sender's reachability is recorded.
3. Panel drawing for mak4's owned Oxygen views (status.mm owned views): the owner
   renders on change and publishes; the panel draws the item. The owner's source
   window for those items is no longer created.
4. Input for converted items: press, release, hover and scroll with timestamps;
   native actions and menus; popUpStatusItemMenu: at the slot.
5. Third-party items: custom views and SwiftUI (fixtures first, then Caffeine and
   Control Center's own items).
6. Control Center modules: placement from the slot frame; switching between
   modules as today (research/TRAY.md#panel-placement-and-switching).
7. Registration replacement: owners create no AppKit status window and register
   nothing with WindowServer. Owners started after `panel on` and restarted owners
   announce themselves to the host instead of WindowServer's 0x335 notification.
   `panel off` re-creates the native items exactly (order, visibility, autosave).
8. Accessibility, drag removal, ordering and visibility from the panel.
9. Global Menu model windows replaced by the same slot answer; accessibility of
   the panel-drawn titles.
10. System icons from state in the panel (icons.cpp logic moved to the host).
11. Removal of the interim paths: owner source windows (status.mm hostedInput,
    entry->host), DesktopCopies (space-windows.hpp), layer-context publication
    (remoteSurface::context) and MAK4RemoteSurfaceView slot geometry for the tray.

## VERIFICATION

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
