# Native menu ownership

## Implementation boundary

The replacement retires native application title windows on the admitted AppKit
build and restores them on off. WindowServer menu outputs and original status
registrations remain native-owned. Their hidden or covered appearance does not
establish retirement. Native reveal callbacks also remain a dependency.

src/menubar/server-height.hpp publishes panel thickness through the admitted
server display object. Display+0xd8 holds the server menu height. Updating it
invalidates the CA state seed and invokes PKGDisplay's configuration rebuild;
shared display state publishes the metric consumed by drag clamps and AppKit.
The integrated panel reserves its thickness, 48 pt by default, and docks on touch.

Display IDs come from the client request. Server-side code checks object vtables,
SkyLight UUID and instruction signatures before accessing fields. Never call
CGGetActiveDisplayList or SLS client display APIs inside WindowServer.

## Native contracts

| Function | Contract |
| --- | --- |
| WSDisplayGetMenubarHeight, 0x185e97a7c | Reads Display+0xd8 |
| SLSGetDisplayMenubarHeight, 0x185eac5bc | Reads shared display state+0xe0 |
| evaluate_sarlacc_paths, 0x185e9632c | Produces hardware/notch-derived height |
| revealedHeightFromServerForDisplay:, 0x184a7a398 | Reads revealed height; zero falls back to notch+5, minimum 24 |
| _CGXSpaceResetMenuBar, 0x185f75714 | Updates a Space's menu packages; does not retire them |
| rebuild_app_menu_bars, 0x185d00458 | Reaches rebuild after app bar-info removal |
| NSStatusItem _uninstall, 0x1845712f8 | Can clear saved state, close native windows and remove replicants |
| NSStatusItem _wakeStatusItem, 0x184570110 | Recreates native registrations and windows |

These static addresses identify the admitted analysis image; runtime code owns
UUID/signature admission. Source comments retain the detailed height call chain.

## Retirement requirements

Recover a persistent creation policy and teardown lifecycle covering existing
and newly created menu Spaces. A Space flag with native clearers is not a durable
producer gate. Session destruction is not a retirement mechanism.

Retire status registration and replication while preserving ordering, visibility,
clock lifecycle, actions and exact restoration. Coordinate all owners with the
replacement before stopping production. Test new desktops, fullscreen transitions,
notifications, crash recovery and off restoration. Space lifecycle is defined in
[NATIVE_BAR_SPACES.md](NATIVE_BAR_SPACES.md).
