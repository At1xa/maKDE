Dock production and service compatibility.

**mak4 -p 1** retires Apple's Dock strip; the panel supplies the task strip.
Apple's Dock still serves Spaces, Mission Control, Launchpad and wallpaper.
**mak4 -p 0** restores the strip.
`src/dock/compat-daemon.c` implements a partial service without bootstrap registrations.

## Service contract

Dock checks in `com.apple.dock.server` and serves MIG IDs `0x178f4–0x17927` through `MSHCreateMIGServerSource`.
The queue limit is 1024; startup broadcasts notification `0x4b0`.
Synchronous replies use request ID+100.

While the panel runs, the Dock moves the server receive right to
`mak4-dockd` through `src/dock/server-handoff.c`.
The daemon handles registration and labels directly, and forwards other requests
to a private Dock source for the same subsystem.
Synchronous requests use a separate reply port because guarded client reply
rights cannot move between tasks.

On orderly shutdown, the daemon sends the receive right back to the Dock.
The Dock restores every original port-set membership and broadcasts `0x4b0`
so clients register again.
The runtime remains loaded until the right returns.
An unexpected daemon exit destroys the receive right; the panel restarts the
Dock and daemon, up to three attempts per panel run.
`dock-call PORT server-status` reports the current holder.

Orientation, workspace and corner getters use a 24-byte header.
Typed getters add NDR and an int32 key, for 36 bytes.
Replies contain header, NDR, RetCode and values.

Typed replies are 44 bytes; orientation 48; workspaces 44; corners 56.
`CoreDockGetOrientationAndPinning` uses request `0x1790e` and reply `0x17972`.
`CoreDockGetTileSize` uses `0x1790a`.
Per-connection subsystem `0xa8750–0xa875a` and Swift subsystem `0x41–0x48` are separate from the bootstrap service.

## Implementation coverage

- **Labels, badges and initial client registration**: `src/dock/label-protocol.c` and `src/dock/registration-protocol.c`.

- **Workspace count, orientation, enum and hot corners**: `src/dock/compat-daemon.c`, `src/dock/native-spaces.c` and `src/dock/native-geometry.c`.

- **Spring preferences and native notification**: `src/dock/spring-preferences.c`.

- **Preference wire decoding**: `src/dock/preference-protocol.c`.

- **App Dock menus and Mission Control fade**: `src/dock/app-menu.c` and `src/dock/menubar-fade.c`.

- **Task targets, opening and revealing**: `src/panel/dock-items.c`.

- **Task item views and artwork**: `src/panel/task-applet.c`.

- **Wallpaper**: Native Dock desktop-picture services.

Preference support excludes drag-hover spring loading.

## App Dock menus

### Wire contract

Apps register as Dock clients from AppKit `_NSDoOneTimeDockRegistration` through HIToolbox `_RegisterSharedDockClientWithRunLoop` and HIServices `CoreDockRegisterClientWithRunLoop`.
HIServices serves the callback port with MIG subsystem `DCXDockClientDefs`, IDs `0x17ae8–0x17af7`.
Message `0x17907` sends that port to `com.apple.dock.server`.
The Dock asks the app for its menu on the callback port.

- `CopyAppMenu`, ID `0x17aed` — The request is a 24-byte header.
  The complex reply is 64 bytes, with an out-of-line descriptor at `+0x1c`.
  Field `+0x34` is 1; `+0x38` is the payload length; `+0x3c` is the status.

- `DoMenuCommandWithDisplay`, ID `0x17af6` — The request is 56 bytes.
  NDR starts at `+0x18`; command u32 at `+0x20`; tag u64 at `+0x24`.
  Two u32 fields start at `+0x2c`; display i32 at `+0x34`.
  Reply status is at `+0x20`.

The payload uses HIServices AX serialization: `SerializeCFType`, magic `alea`.
The exported `UnserializeCFType(data, length, &object)` reads that payload.
AppKit `-[NSApplication _createDockMenu:]` flattens the `AppleDockMenu` nib or `applicationDockMenu:` result, followed by the window list.

Each item is a dictionary.
`name` holds the label; `command` is 2 for an app item.
`tag` holds AppKit's flattened-menu index, which differs from `NSMenuItem.tag`.
`mark` is 2 when checked; `enabled` is 0 when disabled; `separator` is 1; `sub` holds a nested array.

The command reaches `_sendDockMenuCommand:withTag:modifierFlags:originatingDisplay:` with modifier flags 0, which runs the item.
A modal app answers -50.
**make probe-dock-menu** sends both messages through HIServices' stubs in the probe's own process.
The probe admits the AppKit UUID, method encodings and subsystem ID range, then checks reply layouts, decoded items and the action.

### Panel access

The panel sends both messages through `src/dock/app-menu.h`.
`CoreDockRegisterClientWithRunLoop` stores the client port in a global written after `MSHGetMachPortFromSource`: `bl; adrp; str w0`.
That global has the same shared-cache address in every process.

The panel host has the debugger entitlement and reads the global through the app's task port.
The host checks for a receive right and extracts a send right; sandboxed apps use the same path.
The client's MIG source accepts any sender.
A right click asks the app with a 300 ms timeout and builds the task context menu from the reply.

Choosing an item sends its command and tag back.
Window items carry command 1 and mark 2 for the key window, or 3 for a diamond.
Window items use `system-icon` value `gwin`.
App items carry command 2 and may carry Carbon `modifiers`.

### Closed apps

The native Dock owns recent documents for apps without menus or windows.
For closed apps, the panel loads the `NSDockTilePlugIn` in `Contents/PlugIns`
on the first right click and retains its menu actions.
System Settings uses `~/Library/Caches/com.apple.systemsettings.menucache`.

## Dock production

**mak4 -p 1** retires the native Dock strip through `dock_frames_retire()`.
**mak4 -p 0** restores the strip through `dock_frames_restore()`.
The Dock process continues serving Spaces, Mission Control, Launchpad and wallpaper.

`src/panel/dock-session.c` reapplies retirement and the Mission Control fade when the Dock launches.
The panel host observes the workspace running-application registry and process-exit events.
Helpers advance on child-exit events without polling or fixed delays.
Startup readiness is published after both hooks are installed.

Matching runtimes are pinged before reuse; failures trigger injection.

The admitted image is Dock arm64e `485B9145-9FF0-3738-B6FD-DC9D9EB50E6C`.
The gate checks method signatures, implementation addresses and instruction bytes before changing production.

### Animation

AnimationThreadProc at `0x100018364` waits on condition variable `0x1003d3668`.
StartAnimation at `0x100030608` sets flag `0x1003e2c78` and signals that variable.
`src/dock/frame-gate.c` intercepts the Dock's `pthread_cond_signal` import and holds only that signal.

The mutex import gate parks the animation thread before the update at `0x10005a33c`.
Retirement wakes an idle thread and waits for acknowledgement at that gate before emptying the strip.
Restoration refills the strip, resumes the parked thread and calls native StartAnimation.

On quit, StopAnimation at `0x10005a2fc` clears running flag `0x1003d3698`, calls StartAnimation and joins the animation thread.
The gate passes a signal sent while that flag is clear and releases the parked thread.

### App tiles

`src/dock/lifecycle.c` refuses these initializers before tile construction:

- `DOCKProcessTile initWithPSN:url:bookmark:name:useProcessName:`: `0x10005d6b4`; a new running app.

- `DOCKProcessTile initWithTile:psn:`: `0x10005dae8`; conversion from an existing tile.

- `DOCKFileTile initWithPSN:url:bookmark:`: `0x10005bac0`; a running app shown among recent apps.

Restoration enumerates foreground apps through `_LSCopyMatchingApplicationsWithItems`.
The Dock's startup helper at `0x1000174d8` adds a tile for each app passed to the helper.
Restoration passes only apps without a tile in `0x1003ec0d0`, so each app has one tile.

### Minimized windows

`DSMinimizeWindowWithTitle` at `0x1000633c0` completes a minimize into an app tile on a separate timer.
Other minimizes create a `DOCKWindowTile` and wait for its animation to finish.
The gate refuses `DOCKWindowTile initWithWindow:psn:tid:parentTile:`.
The Dock then completes the minimize without an animation.
Unminimizing uses the native path.

### Strip windows

Global `0x1003ec258` owns the strip's `Dock.WALayerKitWindow`.
Global `0x1003ec260` owns a display-transition `Dock.DockWindowCopy`.
Retirement detaches the floor layer, releases the copy window and orders the strip window out.
The gate refuses `Dock.DockWindowCopy init` at `0x10019b85c` to prevent recreation during display transitions.

The strip window object stays because the Space transition at `0x1001dc6cc` traps on a nil strip.
While retired, two imports refuse to order the strip in:

- `CGSOrderWindow`: the Dock's reorder of an ordered-out strip.

- `SLSTransactionOrderWindowGroup`: the show path at `0x100071c40`, which a fullscreen exit reaches.

Restoration attaches the floor layer and orders the strip in.
An autohide change made while retired can hide the restored strip.
System-service windows remain owned by the Dock.

### Edge input

The active strip edge comes from the background event region, set at `0x1000181c8`.
The gate clears the strip connection's event mask and shape through `CGSSetBackgroundEventMaskAndShape`.
Subsequent writes from the Dock's import are refused for that connection.
The separate connection used to drag between Spaces remains active.

The `CGSAddTrackingRegion` wrapper at `0x1002ce8b0` has no code callers in the admitted image.
The wrapper is not the active strip-edge producer.

### Published geometry

The publisher at `0x10003572c` updates the cached rectangle, broadcasts `0x4b1` and calls `SLSSetDockRectWithOrientation`.
Retirement publishes a zero rectangle and verifies the result through `SLSGetDockRectWithOrientation`.
The import gates suppress subsequent strip-rectangle broadcasts and writes.
The native cached rectangle is also zero, so newly registered clients receive zero geometry.
The gate retains the latest native rectangle, reason and orientation for restoration.

Autohide preferences are not changed by retirement.

### Checks

**make test-dock-retirement-live AUTO_INSTALL=0** checks the installed runtime with the panel already on.
The check disables autohide while the strip is restored.
The check verifies the ordered-out strip, zero rectangle, tile refusal and minimize completion.
The strip must stay out through a fullscreen round trip, and each app has one tile after restoration.

The fixture restores autohide, its windows and the retired strip state.
Outputs are under `build/probe/dock-retirement/`.

**make build/dock-lifecycle-probe.dylib AUTO_INSTALL=0** builds a read-only method, ivar and window census.
Loading that probe with the installed injector writes `build/probe/dock-retirement/census.txt`.

**make build/dock-order-probe.dylib AUTO_INSTALL=0** builds a probe logging the calls that order the strip in or out.
The probe is injected while the strip is restored and writes `build/probe/dock-retirement/order.txt`.

## Geometry and ownership

The Dock also owns fullscreen transitions, Launchpad, wallpaper, downloads,
Control Center and notification services.
Window-work-area reservations use `SLSSetDockRectWithOrientation` and
`SLSGetDockRectWithOrientation`.
Fullscreen parent, wall and content Spaces differ; see [Space contracts](Spaces).

Stopping the Dock requires bootstrap and WindowServer ownership transfer with
AMFI enabled, including registration, reservations and crash recovery.

## See Also

- [Getting Started](Getting-Started)
- [Mak4](Mak4)
- [Panel](Panel)
