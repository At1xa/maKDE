Native status-item registration, windows and wake.

When the Plasma panel hosts tray items, this patch retires native
`NSStatusItem` windows and replicants while keeping menus and popovers working.
Drawn and hidden items leave native registration, placement and cloning without
changing visibility; discovery rejects stale models.
See [Status Items](../Overviews/Status-Items.md) for retirement stages.

The admitted native inventory supplies logical models without server windows,
retaining their item and registration until retirement clears both native
fields.
Items on the hosted path keep their original status window, clipped to 0x0.

`mak4_status_dispose_backings()` releases backing resources of closed, detached
base status-button models and earlier orphan models after clearing both native
fields and verifying the disposal instruction hash.
Initialized button subclasses retain their button and actions during retirement
and restore a native window without rerunning subclass initializers.

### Custom window models

`status-model.c` retains custom status-window models without server backing:

- **Backing gate**: `_commonAwake` blocks backing recreation for retired models
  while other windows use the native method.
  Automatic termination stays disabled so removing an owner's last server
  window never terminates that owner.
- **Custom views**: Views declaring `mak4WindowlessTrayView` stay windowless;
  `NSHostingView` trees retain their unbacked window model as a layout and
  event context with public layout anchors.
- **Layout gate**: Native constraint-driven window resizing stays inactive
  while a retired model has an attached context; child-view layout continues.
  Hidden slots reject input and visible slots translate cell coordinates to
  model window coordinates.
- **Disposal and restoration**: `mak4_status_model_dispose()` terminates orphan
  backings for the same item and keeps failed disposals pending for retry.
  Restoration removes the container, restores geometry, rebuilds backing on the
  same model, attaches the original custom view and wakes the item.

### Inert items

`mak4_status_lifecycle_inert()` retires inert items such as the native clock:
clears both native fields, detaches the view, closes the window and calls
`mak4_status_window_term()` via `_termWindowIfOwner`.
Detaching the view avoids Control Centre locking focus on a resized dead
window; `src/menubar/status-render.c` focuses windowless views on a scratch pixel.

`mak4_status_lifecycle_active()` restores the clock with a fresh status window
holding the same view, registered on wake.
Failed restoration keeps the item inert and keeps hooks installed for retry.
`src/menubar/status-lifecycle.c` retries failed disposals on state reads and blocks
reentrant disposal.

### Controller capabilities

The controller injects capability offers using the original borrowed task.
Cleanup owns one offered reference through worker exit, including rejection.
See [Reclaim](../Tools/Reclaim.md).

- **AppKit UUID**: `61f710be91323cc2883d066365fba1ad`.
- **SkyLight UUID**: `995bcbdd56563d16bfa10ab357c2a13e`.

## Native Interfaces

- **`PKGSystemStatusBarUpdateSpaceAssignmentAndPositioning` (`0x185e9ce40`)**:
  Places, removes and clones native status windows (stays active).
- **Transactional system-status registration (`0x185ca983c`, `0x185e9d894`)**:
  Registers a native status window and schedules a rebuild.
- **`NSStatusItem._uninstall` (`0x1845712f8`)**: Invalidates navigation, closes
  the original window and removes replicants.
- **`NSStatusItem._wakeStatusItem` (`0x184570110`)**: Registers the item and
  recreates the window.
- **`NSStatusItem._updateItemForMetrics:`**: Creates per-display replicants via
  `_NSStatusItemMetricsEnumerateDisplays` and
  `NSStatusItemReplicant _initWithStatusBar:parent:`.
  `src/menubar/status-lifecycle.c` skips this method for retired and inert items.

### Window models

- **`NSWindow._termWindowIfOwner` (`0x183f7e518`)**: Clears window number and
  backing during deallocation (268-byte SHA-256
  `013562d2e3c61db3f58413a03c52f60b3d71bd5057fe93a78fb00ed74a192b22`).
  Temporary backing references must drain before the server window disappears.
  `NSWindow._destroyRealWindow:` is a no-op on this build.
- **`NSWindow._commonAwake` (`0x183e7777c`)**: Recreates backing on a
  terminated retained model (1784-byte SHA-256
  `9224ec5d8248fc3513fd2a2a42ca0ae4673605b072b88f90bbd67385ccbf51c0`).
- **`NSWindow._changeWindowFrameFromConstraintsIfNecessary` (`0x184ad1f4c`)**:
  Computes constraint-driven window frames (424-byte SHA-256
  `4191786a6f3a18238d275e248dca32fcd0b5a47d4337f58e47b2d99e1226f2ee`).
  `src/menubar/status-model.c` admits the hash and encoding before
  installing the scoped gate.

See [Status Accessibility](../Library/Status-Accessibility.md) for the public accessibility
action selector.

## Verification

- **make test-status-lifecycle**: Tests retained and orphan backing disposal,
  reentrant exceptions, retries and native restoration (`tests/status-lifecycle.m`).
- **make test-suite AUTO_INSTALL=0**: Runs `tests/status-bitmap.m`, checking flipped
  and unflipped bitmap capture at 1x, 1.5x and 2x, cache reuse and exception cleanup.
- **make test-status-order-runtime**: Checks metadata ordering and restored native views (`tests/status-order-runtime.m`).
- **make test-status-drawing**: Checks windowless tray rendering and input (`tests/menubar-status.m`).

## See Also

- [Status Items](../Overviews/Status-Items.md)
- [Menu Ownership](../Overviews/Menu-Ownership.md)
- [Tray](../Overviews/Tray.md)
- [Menu Outputs](Menu-Outputs.md)

## Caveats

Own-process status-lifecycle fixtures verify teardown and restoration on
isolated items rather than all live owner transitions.
