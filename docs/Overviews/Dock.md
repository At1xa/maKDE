Dock production and service compatibility.

**mak4 -p 1** retires Apple's Dock strip; the panel supplies the task strip.
Apple's Dock still serves Spaces, Mission Control, Launchpad and wallpaper.
**mak4 -p 0** restores the strip.
`src/dock/compat-daemon.c` implements a partial service without bootstrap
registrations.

## Service contract

Dock checks in `com.apple.dock.server` and serves MIG IDs `0x178f4–0x17927`
through `MSHCreateMIGServerSource` (queue limit 1024, startup notification
`0x4b0`, synchronous replies use request ID+100).

While the panel runs, `src/dock/server-handoff.c` moves the server receive
right to `mak4-dockd`.
The daemon handles registration and labels directly and forwards other requests
to a private Dock source.
Synchronous requests use a separate reply port for guarded client reply rights.

On shutdown, the daemon returns the receive right, Dock restores port-set
membership and broadcasts `0x4b0`, and the runtime stays loaded until return.
An unexpected daemon exit destroys the receive right; the panel restarts Dock
and daemon up to three times per run.
Run `dock-call PORT server-status` to inspect the current holder.

Wire sizes:
- **Orientation, workspace and corner getters**: 24-byte header.
- **Typed getters**: 36 bytes (header, NDR, int32 key).
- **Replies**: Header, NDR, RetCode and values (typed 44 bytes, orientation 48,
  workspaces 44, corners 56).
- **Key IDs**: `CoreDockGetOrientationAndPinning` uses `0x1790e` (reply
  `0x17972`); `CoreDockGetTileSize` uses `0x1790a`.
- **Separate subsystems**: Per-connection `0xa8750–0xa875a` and Swift
  `0x41–0x48`.

## Implementation coverage

- **Labels, badges and client registration**: `src/dock/protocol.c`.
- **Workspace count, orientation, enum and hot corners**:
  `src/dock/compat-daemon.c` and `src/dock/native-state.c`.
- **Spring preferences and wire decoding**: `src/dock/native-state.c` and
  `src/dock/protocol.c` (excludes drag-hover spring loading).
- **App Dock menus and Mission Control fade**: `src/dock/app-menu.c` and
  `src/dock/menubar-fade.c`.
- **Task targets, views and artwork**: `src/panel/dock-items.c` and
  `src/panel/task-applet.c`.
- **Wallpaper**: Native Dock desktop-picture services.

## App Dock menus

### Wire contract

Apps register through `CoreDockRegisterClientWithRunLoop`, which serves
callback MIG subsystem `DCXDockClientDefs` (`0x17ae8–0x17af7`) and sends the
port via `0x17907` to `com.apple.dock.server`.

- **`CopyAppMenu` (`0x17aed`)**: 24-byte request; 64-byte complex reply with
  out-of-line descriptor at `+0x1c`, flag `1` at `+0x34`, length at `+0x38` and
  status at `+0x3c`.
- **`DoMenuCommandWithDisplay` (`0x17af6`)**: 56-byte request (NDR `+0x18`,
  command u32 `+0x20`, tag u64 `+0x24`, two u32 `+0x2c`, display i32 `+0x34`);
  reply status at `+0x20`.

Payloads use HIServices AX serialization (`SerializeCFType`, magic `alea`,
decoded by `UnserializeCFType`).
AppKit `-[NSApplication _createDockMenu:]` flattens `AppleDockMenu` or
`applicationDockMenu:` and the window list into item dictionaries.
Fields are `name`, `command` (2 app, 1 window), `tag` (flattened index), `mark`
(2 checked, 3 diamond), `enabled` (0 disabled), `separator` (1), `sub` and
`system-icon` (`gwin`).

Commands reach `_sendDockMenuCommand:withTag:modifierFlags:originatingDisplay:`
with modifier flags 0; modal apps answer `-50`.
Run **make test-dock-menu AUTO_INSTALL=0** to test Dock menu decoding in-process.

### Panel access and closed apps

`src/dock/app-menu.h` reads the client port stored after
`MSHGetMachPortFromSource` (`bl; adrp; str w0`) via the app's task port using
the panel host's debugger entitlement.
Right-clicking a task queries the app with a 300 ms timeout and sends the
chosen command and tag back.
For closed apps, the panel loads `Contents/PlugIns` `NSDockTilePlugIn` on first
right click; System Settings uses
`~/Library/Caches/com.apple.systemsettings.menucache`.

## Dock production

**mak4 -p 1** calls `dock_frames_retire()`; **mak4 -p 0** calls
`dock_frames_restore()`.
`src/panel/dock-session.h` (`src/panel/panel-host.c`) reapplies retirement and Mission Control fade when
Dock restarts, advancing on process-exit events without polling.

Before retiring Dock, `src/panel/dock-badges.c` records `dock-background.loaded` so teardown knows a runtime was loaded.
`src/runtime-ctl.c` falls back to a digest-derived port name when a stored port is unavailable.
`src/mak4.c` resolves the temporary state directory with a `confstr(_CS_DARWIN_USER_TEMP_DIR)` fallback and retains `restore.pending` when restore fails so a later run retries.
During `lc_restore()`, `src/dock/retire.c` checks `com.apple.dock` `autohide` before ordering bar windows back on screen.
The admitted image is Dock arm64e `485B9145-9FF0-3738-B6FD-DC9D9EB50E6C`.

### Animation and tiles

- **Animation gate (`src/dock/retire.c`)**: Intercepts
  `pthread_cond_signal` for condition variable `0x1003d3668` (signalled by
  `StartAnimation` at `0x100030608` with flag `0x1003e2c78`).
  Parks `AnimationThreadProc` (`0x100018364`) before `0x10005a33c` while
  retired, and passes signals when `StopAnimation` (`0x10005a2fc`) clears
  running flag `0x1003d3698`.
- **App tiles (`src/dock/retire.c`)**: Refuses
  `DOCKProcessTile initWithPSN:url:bookmark:name:useProcessName:` (`0x10005d6b4`),
  `DOCKProcessTile initWithTile:psn:` (`0x10005dae8`) and
  `DOCKFileTile initWithPSN:url:bookmark:` (`0x10005bac0`).
  Restoration enumerates foreground apps via
  `_LSCopyMatchingApplicationsWithItems` and passes missing apps to startup
  helper `0x1000174d8` against `0x1003ec0d0`.
- **Minimized windows**: `DSMinimizeWindowWithTitle` (`0x1000633c0`) completes
  minimizes into app tiles on a timer; refusing
  `DOCKWindowTile initWithWindow:psn:tid:parentTile:` finishes other minimizes
  without animation.
  Unminimizing uses the native path.
- **Background quiescing and DockHelper XPC (`src/dock/retire.c`)**:
  Returns true for `-[DockBar animationThreadDisabled]` and suppresses continuity, DockExtra, attention, and hover-enter callbacks while retired.
  Invalidates live `_TtC8DockCore20DockHelperConnection` XPC sessions, stubs `-init` via superclass `init`, and reinstates a fresh singleton on restoration.

### Strip windows, edge input and geometry

- **Strip windows**: `0x1003ec258` owns `Dock.WALayerKitWindow` and
  `0x1003ec260` owns `Dock.DockWindowCopy`.
  Retirement detaches the floor layer, releases the copy window, orders the
  strip out and refuses `Dock.DockWindowCopy init` (`0x10019b85c`),
  `CGSOrderWindow` and `SLSTransactionOrderWindowGroup` (`0x100071c40`).
  The strip object stays alive because Space transition `0x1001dc6cc` traps on
  nil.
- **Edge input**: Clears the strip connection's background event mask and shape
  (`0x1000181c8`) via `CGSSetBackgroundEventMaskAndShape` and refuses later
  writes, keeping the inter-Space drag connection active.
  (`CGSAddTrackingRegion` at `0x1002ce8b0` has no callers.)
- **Published geometry**: Publisher `0x10003572c` updates the cached rect,
  broadcasts `0x4b1` and calls `SLSSetDockRectWithOrientation`.
  Retirement publishes a zero rect (verified via `SLSGetDockRectWithOrientation`),
  zeroes `-[_TtC8DockCore8WVExpose setDockInfoWithDisplayID:currentInset:maximumInset:orientation:]`
  for [Window Tiling](../Internals/Window-Tiling.md), suppresses broadcasts and preserves native state for restoration without
  changing autohide.

### Verification

- **make test-dock-retirement-live AUTO_INSTALL=0**: Drives a dedicated
  TextEdit instance via Accessibility (`tests/dock-retirement-client.c`).
  Checks ordered-out strip, zero rect, tile refusal, minimize completion,
  fullscreen round trip and restoration; writes `build/probe/dock-retirement/`.
- **make test-dock-minimize-live AUTO_INSTALL=0**: Drives a dedicated
  TextEdit instance through Accessibility (`--minimize-only`) to check
  minimize and restore window state while Dock is retired.
- **make build/dock-lifecycle-probe.dylib AUTO_INSTALL=0**: Read-only census
  writing `build/probe/dock-retirement/census.txt`.
- **make build/dock-order-probe.dylib AUTO_INSTALL=0**: Logs strip ordering
  calls to `build/probe/dock-retirement/order.txt`.

## See Also

- [Getting Started](Getting-Started.md)
- [Mak4](../Commands/Mak4.md)
- [Panel](Panel.md)
- [Spaces](Spaces.md)
