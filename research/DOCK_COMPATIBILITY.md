# Dock service compatibility

The panel task applet supplies the task strip. Apple's Dock owns system services,
Spaces and Mission Control. src/dock/compat-daemon.mm implements a partial service;
it does not own production bootstrap registrations. Rendering and service
ownership are separate responsibilities.

## Service contract

Dock checks in `com.apple.dock.server`, serves MIG IDs 0x178f4–0x17927 through
MSHCreateMIGServerSource, sets queue limit 1024 and broadcasts notification 0x4b0.
The 42 implemented native routines are listed in [dock-server-routines.tsv](dock-server-routines.tsv).
Synchronous replies use request ID+100. Getters must answer before native shutdown
because clients otherwise stall until timeout.

Orientation, workspace and corner getters use a 24-byte header. Typed getters add
NDR and int32 key, for 36 bytes. Replies contain header, NDR, RetCode and values.
Typed replies are 44 bytes; orientation 48; workspaces 44; corners 56.
CoreDockGetOrientationAndPinning uses request 0x1790e/reply 0x17972;
CoreDockGetTileSize uses 0x1790a. Per-connection subsystem 0xa8750–0xa875a and Swift
subsystem 0x41–0x48 are separate from the bootstrap service. Getter state is not
necessarily a direct read of a similarly named preference.

## Implementation coverage

| Contract | Source |
| --- | --- |
| Labels/badges and initial client registration | src/dock/label-protocol.hpp, registration-protocol.hpp |
| Workspace count and orientation | src/dock/compat-daemon.mm, native-spaces.hpp, native-geometry.hpp |
| Spring enabled/time preferences and native notification | src/dock/spring-preferences.hpp |
| Preference wire decoding | src/dock/preference-protocol.hpp |
| Task targets and open/reveal | src/panel/dock-items.mm |
| Task item views and artwork | src/panel/task-applet.mm |
| Wallpaper | src/panel/wallpaper.mm |

Admitted constant boolean getters and native no-op setters are also implemented.
Source dispatch and fixtures define exact coverage. Preference support does not
implement drag-hover spring loading. Unimplemented messages remain compatibility
work; successful task-strip drawing does not establish service coverage.

## App Dock menus

Apps register as Dock clients from AppKit `_NSDoOneTimeDockRegistration` through
HIToolbox `_RegisterSharedDockClientWithRunLoop` and HIServices
`CoreDockRegisterClientWithRunLoop`, which serves the callback port with MIG
subsystem `DCXDockClientDefs` (IDs 0x17ae8–0x17af7) and sends that port to
`com.apple.dock.server` in message 0x17907. The Dock asks the app for its menu
on the callback port:

| ID | Routine | Layout |
| --- | --- | --- |
| 0x17aed | CopyAppMenu | Request: 24-byte header. Reply: 64 bytes, complex; one out-of-line descriptor at +0x1c; +0x34 is 1, +0x38 the payload length, +0x3c the status |
| 0x17af6 | DoMenuCommandWithDisplay | Request: 56 bytes; NDR at +0x18, command u32 at +0x20, tag u64 at +0x24, two u32 at +0x2c, display i32 at +0x34. Reply: status at +0x20 |

The payload is HIServices AX serialization (`SerializeCFType`, magic `alea`),
read with the exported `UnserializeCFType(data, length, &object)`. It holds the
array AppKit `-[NSApplication _createDockMenu:]` flattens from the
`AppleDockMenu` nib or `applicationDockMenu:`, followed by the window list.
Each item is a dictionary: `name`; `command` 2 for an app item; `tag`, AppKit's
index into the flattened menu (not `NSMenuItem.tag`); `mark` 2 when checked;
`enabled` 0 when disabled; `separator` 1; `sub`, a nested array. The command
reaches `_sendDockMenuCommand:withTag:modifierFlags:originatingDisplay:` with
modifier flags 0, which runs the item. A modal app answers -50.

`make probe-dock-menu` sends both messages through HIServices' own stubs in its
own process, after admitting the AppKit UUID and method encodings and the
subsystem's ID range, and checks the reply layout, the decoded items and the
action.

The panel sends both messages itself (`src/dock/app-menu.hpp`).
`CoreDockRegisterClientWithRunLoop` stores the client port in a global written
right after `MSHGetMachPortFromSource` (`bl; adrp; str w0`). The global sits at
the same shared-cache address in every process, so the panel host, signed with
the debugger entitlement, reads it through the app's task port, checks that the
name is a receive right there and extracts a send right; sandboxed apps work the
same way. The client's MIG source takes requests from any sender. A right click
asks the app (300 ms timeout) and builds the task context menu from the reply;
choosing an item sends its command and tag back.

Replies seen on the admitted build: window items carry command 1, mark 2 for
the key window or 3 for a diamond, and `system-icon` `gwin`; app items carry
command 2 and may carry Carbon `modifiers`. An app without a Dock menu or
windows answers with no items; the documents the Dock lists for such apps are
the Dock's own.

A closed app's menu comes from its dock tile plug-in, the bundle named by the
app's `NSDockTilePlugIn` key in `Contents/PlugIns`; the Dock loads these in its
`com.apple.dock.extra` service. The plug-in reads its menu once
`setDockTile:` gives it a tile (System Settings reads
`~/Library/Caches/com.apple.systemsettings.menucache`); the first `dockMenu`
call then answers. The panel host loads a plug-in on the first right click of
its closed app, keeps it and adds copies of its items, whose actions target the
plug-in.

## Frame production

Dock arm64e 485B9145-9FF0-3738-B6FD-DC9D9EB50E6C draws itself from one
thread, AnimationThreadProc (DockAnimation.c, 0x100018364,
`com.apple.dock.animation`). It waits on condition variable 0x1003d3668 until
StartAnimation (0x100030608) sets flag 0x1003e2c78 and signals it; 99 call
sites wake it through that function, which holds the binary's only
pthread_cond_signal call. Each frame runs the Dock's update (0x100030660:
pointer position, magnification, tiles, window order) in one SkyLight and one
Core Animation transaction, and republishes geometry (0x10003572c) when it
changes. Idle, the thread sleeps: the Dock takes no wakeups and learns of the
cursor at its edge from a WindowServer tracking region (CGSAddTrackingRegion),
not by polling.

src/dock/frame-gate.c wraps the Dock's pthread_cond_signal import slot and holds
back only that wake; restoring delivers one held wake. `dock-background
frames-retire|frames-restore|frames-status` drive it. With frames retired, an
own-process fixture's tile, six badge changes and an attention request produced
11 held wakes and no Dock window transactions (161 sampled commit frames
before).

A minimize (DSMinimizeWindowWithTitle, 0x1000633c0) into the application's tile
completes on a Dock timer, independent of the thread: 0.26 s retired, 0.27 s
not. Otherwise the Dock makes a DOCKWindowTile, animates it on the thread and
the app waits for completion (0x17aec on its Dock client port, Dock 0x10011a5e8);
with only the wake held back that took 8.0 s, a timeout. When no tile can be
made, the Dock sends the completion at once without animating, so the gate
also refuses -[DOCKWindowTile initWithWindow:psn:tid:parentTile:]: such a
minimize then completes in 0.02 s and leaves no tile. Unminimizing is unchanged.

## Geometry and ownership

DOCKProcessTile::render updates one tile. The geometry publisher at 0x10003572c
compares rectangle/orientation, broadcasts 0x4b1 and calls
SLSSetDockRectWithOrientation; suppressing it can suppress reservations.
Fullscreen parent, wall and content Spaces differ. Reveal and window geometry
are independent inputs; see [NATIVE_BAR_SPACES.md](NATIVE_BAR_SPACES.md).

Transfer bootstrap and WindowServer ownership with AMFI enabled. Provide active
client registration, reservations, restoration and crash recovery before stopping
native services. Spaces, Mission Control, fullscreen, Launchpad and app switching
remain native-owned until their contracts are implemented and accepted.
Hot corners, widgets, clock actions and the Apple-logo menu are outside scope.
