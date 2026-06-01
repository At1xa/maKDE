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
