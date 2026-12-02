# status-lifecycle(9)

Native status-item registration, windows and wake.

Drawn and hidden items leave native registration, placement and
cloning without changing visibility. Discovery rejects stale models.

The admitted native item inventory also supplies logical models that have no
server window and therefore do not appear in the application window list.
Those models retain their original item and registration until retirement
clears both native fields.
An item on the hosted path keeps its original status window, clipped to 0×0.
The stages of status-item retirement are in [status-items(7)](status-items.7).

`mak4_status_dispose_backings()` releases backing resources of closed,
detached base status-button models after both native item fields have been cleared.
The function also finds earlier orphan models belonging to the same item.
The disposal contract and instruction hash are checked before calling native code.

Initialized button subclasses retain their button and actions during retirement.
Restoration creates a native window without rerunning subclass initializers.
Constructor interception still requires inherited initializers.

### Custom window models

`status-model.c` retains custom status-window models without server backing.
The admitted `_commonAwake` gate blocks backing recreation for retired models.
Other windows continue through the native method.
Automatic termination stays disabled while the custom-model lifecycle runs,
so removing an owner's last server window does not end that owner.
Restoration rebuilds backing on the same model, attaches the original custom
view, then adjusts and wakes the item to restore registration and placement.

Custom views require no windowless opt-in method. A view declaring the
existing `mak4WindowlessTrayView` contract remains windowless even when the
view overrides window-change callbacks.
Views containing an `NSHostingView` retain their original unbacked window
model as a layout and event context.
The C model adapter gives the view a container with public layout anchors,
keeps its live constraints, and reports logical visibility only for marked
models.

Other windows retain native visibility behavior.
The renderer updates model geometry and pixel-aligned content placement only
when geometry or placement changes.
Hidden slots reject input; visible slots translate cell
coordinates to the model's window coordinates.
No server backing or native item registration is retained.

The C layout gate keeps native constraint-driven window resizing inactive
while a retired model has an attached context. The panel owns that model
frame; child-view layout continues. Detaching the context restores native
frame computation before backing restoration.

Restoration removes the container and restores model geometry before waking
native backing.
Removed items release their retained model while the recreation gate remains
active until lifecycle shutdown.

`mak4_status_model_dispose()` also terminates orphan backings belonging to
the same item after both native fields have been cleared.
The routine snapshots the owner's windows during disposal, gates each orphan's
backing recreation and preserves unrelated windows.
Disposal retries keep their model pending; completed items do not enumerate
windows during drawing or layout.

### Inert items

`mak4_status_lifecycle_inert()` also retires the window of an inert item, the
clock the panel draws itself. Both native fields are cleared, the view is
taken out and the window closed; `mak4_status_window_term()` ends its
WindowServer window with the admitted `_termWindowIfOwner`.

The view detaches because a width change would resize the dead window.
Control Centre's frame-change handler then locks focus on the view, which
raises. Automatic termination stays disabled while a window is detached.

Restoring a hosted item runs that handler before its subviews have a window,
so `status-views.c` focuses windowless views on a scratch pixel.
The same rule covers views attached to models with window number -1;
those models have no native drawing surface.

`mak4_status_lifecycle_active()` restores the clock with a fresh status window
holding the same view, registered on wake and placed by the status bar.
A woken terminated window is neither placed nor recognised.

A failed restoration leaves the item inert and detached for a retry, and
`mak4_status_lifecycle_unhook()` then fails with its hooks kept. Removing an
inert item drops its detached window.

`status-lifecycle.c` keeps a failed disposal pending and retries when reading
the item state. Reentrant callbacks cannot start a second disposal.
Restoration rollback also disposes its detached temporary models.

### Controller capabilities

The controller injects capability offers using the original borrowed task.
Cleanup owns one offered reference through worker exit, including rejection.
An unconfirmed call waits for worker exit before propagating its exception.
See [reclaim(8)](reclaim.8).

- AppKit UUID: `61f710be91323cc2883d066365fba1ad`

- SkyLight UUID: `995bcbdd56563d16bfa10ab357c2a13e`

## Native Interfaces

- `PKGSystemStatusBarUpdateSpaceAssignmentAndPositioning`, `0x185e9ce40`: Places, removes and clones the native status windows.
  Stays active.

- Transactional system-status registration, `0x185ca983c` and `0x185e9d894` — Registers a native status window and schedules a rebuild.
  The creation of a general client window is not an equal registration.

- `NSStatusItem._uninstall`, `0x1845712f8`: Invalidates navigation and can clear the autosaved state.
  Closes the original window and removes the replicants.
  The method is not a safe detach operation.

- `NSStatusItem._wakeStatusItem`, `0x184570110`: Registers the item again and creates the window again.

- `NSStatusItem._updateItemForMetrics:`: Runs on each metrics notification from WindowServer, such as a Space change or a fullscreen transition.
  Creates a replica per display through `_NSStatusItemMetricsEnumerateDisplays` and `NSStatusItemReplicant _initWithStatusBar:parent:`.
  `status-lifecycle.c` skips the method for retired and inert items; an inert item also loses its replicas.
  `scripts/status-replicant-probe.m` logs each replica with its creating stack.

### Window models

- `NSWindow._termWindowIfOwner`, `0x183f7e518`: Clears the window number and the backing association during deallocation.
  The 268-byte instruction range has SHA-256
  `013562d2e3c61db3f58413a03c52f60b3d71bd5057fe93a78fb00ed74a192b22`.
  REA assembly and the saved AppKit project identify the same routine.
  Temporary backing references must drain before the server window disappears.
  `NSWindow._destroyRealWindow:` is a no-op on this build.

- `NSWindow._commonAwake`, `0x183e7777c`: Recreates backing on a terminated retained window model.
  Status registration and placement still require `_wakeStatusItem`.
  The 1784-byte instruction range has SHA-256
  `9224ec5d8248fc3513fd2a2a42ca0ae4673605b072b88f90bbd67385ccbf51c0`.

- `NSWindow._changeWindowFrameFromConstraintsIfNecessary`, `0x184ad1f4c`: Reads native window resize constraints, optimizes the border-view layout
  engine and changes the window frame to its computed size.
  The 424-byte range has SHA-256
  `4191786a6f3a18238d275e248dca32fcd0b5a47d4337f58e47b2d99e1226f2ee`.
  `src/menubar/status-model-layout.c` admits the complete hash and encoding
  before installing the scoped gate. Ordinary windows retain native behavior.

The public accessibility action selector is documented in
[status-accessibility(3)](status-accessibility.3).

## Probes

- **make probe-status-lifecycle**: Creates and removes an item in a process that cannot activate.
  Checks the AppKit UUID and the selector encoding.
  Checks the SHA-256 of the first 16 instruction bytes of `_uninstall` and `_wakeStatusItem`.
  Writes `build/probe/status-lifecycle/result.json`.

- **make probe-status-window**: Removes the window of the probe from the AppKit window list and requests the release.
  Constructs a new `NSStatusBarWindow` and attaches the retained button.
  Wakes the registration with a new window ID.

- **make probe-status-owner-census**: Validates the C census on an own-process status item.
  **make build/status-owner-census.dylib** builds the read-only owner probe.
  The census records status-window classes, logical autosave names, native
  model and registration fields, and view classes without reading app content.
  Output files are in `build/probe/status-owner-census/`.

- **make probe-status-window-dispose**: Checks the AppKit contract and complete disposal instruction hash before
  touching an own-process item. Detaches and unregisters that item, closes and
  disposes the retained old model, and drains temporary backing references.
  Checks removal of the original server ID and repeated disposal.
  Reconstructs a fresh native model and registration with the original button.
  Initializes the native length before wake and checks identical server geometry.

- **make test-status-lifecycle**: Checks retained model backing and earlier orphan models with the production
  C function. Covers unsupported methods, a reentrant disposal exception,
  retry, repeated disposal and native restoration with the original button.
  Checks nonzero native window geometry after layout.
  Native placement must be active for the geometry checks.

### Custom view probes

- **make probe-status-custom-model**: Checks the complete instruction hashes of `_termWindowIfOwner` and
  `_commonAwake` before touching an own-process custom status item.
  Observes the item length and custom-view frame through KVO.
  Disposes the server backing, then restores a new server ID on the same
  native window model through `_commonAwake` and `_wakeStatusItem`.
  Checks identical server geometry, the original view and window identities,
  the KVO classes and delivery of length changes after restoration.
  Writes `build/probe/status-model-rebuild/custom-kvo.txt`.

- **make probe-status-custom-cycles**: Checks eight backing teardown and restoration cycles on a retained custom
  window model with a drawing view and KVO observation.
  Uses the production `status-model.c` backing gate and restoration call.
  Creates another model for the item and checks orphan disposal.

  Retired phases require no own-process layer-25 window, no native item window
  field and no registration after wake, metrics, replication and frame pressure.
  Drawing, direct mouse callbacks and window-resize notifications stay active.
  Restoration preserves the view, window and KVO classes and exact server bounds.
  Autorelease pools drain between phases so temporary backing references do not
  cross a cycle boundary.

  The probe requires native placement to be active; stop the installed panel
  before running and restore its prior state afterward.
  Output is `build/probe/status-model-rebuild/custom-cycles.txt`.
  Restore-call timing excludes the separate event-drain timing.
  The attached constraint count must remain stable across cycles.

SwiftUI backing, state and restoration probes are documented in
[status-swiftui-probe(8)](status-swiftui-probe.8).

## See Also

- [menu-ownership(7)](menu-ownership.7)
- [tray(7)](tray.7)
- [menu-outputs(9)](menu-outputs.9)

## Caveats

**probe-status-lifecycle** uses no autosave name.
The probe does not show that the saved order and the saved settings survive.

**probe-status-window-dispose** covers base-item teardown and restoration.

**probe-status-custom-model** covers same-model restoration with KVO.
Drawing and repeated cycles require **probe-status-custom-cycles**.

**probe-status-custom-cycles** covers those operations for its own drawing view.
Neither custom probe admits arbitrary application view behavior or SwiftUI.

SwiftUI probe limits are in
[status-swiftui-probe(8)](status-swiftui-probe.8).
