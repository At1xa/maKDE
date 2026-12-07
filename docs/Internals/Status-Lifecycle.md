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
window; `status-views.c` focuses windowless views on a scratch pixel.

`mak4_status_lifecycle_active()` restores the clock with a fresh status window
holding the same view, registered on wake.
Failed restoration keeps the item inert and keeps hooks installed for retry.
`status-lifecycle.c` retries failed disposals on state reads and blocks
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
  `status-lifecycle.c` skips this method for retired and inert items;
  `scripts/status-replicant-probe.c` logs replica stacks.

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
  `src/menubar/status-model-layout.c` admits the hash and encoding before
  installing the scoped gate.

See [Status Accessibility](../Library/Status-Accessibility.md) for the public accessibility
action selector.

## Probes

- **make probe-status-lifecycle**: Checks AppKit UUID, selector encoding and
  16-byte SHA-256 of `_uninstall` and `_wakeStatusItem`; writes
  `build/probe/status-lifecycle/result.json`.
- **make probe-status-window**: Removes the probe window, constructs a new
  `NSStatusBarWindow` with the retained button and wakes registration.
- **make probe-status-owner-census**: Validates the C census;
  **make build/status-owner-census.dylib** builds the read-only owner probe
  writing `build/probe/status-owner-census/`.
- **make probe-status-window-dispose**: Checks disposal hash, unregisters and
  disposes the retained model, drains backing references and reconstructs a
  fresh native model with identical geometry.
- **make test-status-lifecycle**: Tests retained and orphan backing disposal,
  reentrant exceptions, retries and native restoration.
- **make probe-status-custom-model**: Verifies `_termWindowIfOwner` and
  `_commonAwake` hashes, KVO observation and same-model restoration; writes
  `build/probe/status-model-rebuild/custom-kvo.txt`.
- **make probe-status-custom-cycles**: Runs eight backing teardown and
  restoration cycles with orphan disposal and stable constraints (requires
  native placement active); writes
  `build/probe/status-model-rebuild/custom-cycles.txt`.
- **make test-status-bitmap**: Checks flipped and unflipped bitmap capture at
  1x, 1.5x and 2x, cache reuse and exception cleanup.

## See Also

- [Status Items](../Overviews/Status-Items.md)
- [Menu Ownership](../Overviews/Menu-Ownership.md)
- [Tray](../Overviews/Tray.md)
- [Menu Outputs](Menu-Outputs.md)

## Caveats

**probe-status-lifecycle** tests an unnamed item without saved order.
**probe-status-window-dispose** covers base-item teardown and restoration.
**probe-status-custom-model** covers same-model KVO restoration; repeated
cycles require **probe-status-custom-cycles**.
