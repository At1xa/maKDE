# Native analysis with REA

[REA](https://github.com/morluto/rea) is pinned to
`e5ee3ac658cd10ba23700e1757c86ce0a4520406` in `research/local/rea` (package 6.5.0).
The checkout-local CLI/MCP uses Homebrew Ghidra 12.1.4, Temurin 25.0.4.1 and
isolated Node 24.18.0. Dependencies, Apple binaries and raw analysis stay ignored.
Agent configuration and global MCP registration are unchanged.

```bash
research/tools/reverse setup
research/tools/rea setup
research/tools/rea doctor --provider ghidra --json
research/tools/rea-control-center NEW_OUTPUT_DIRECTORY
research/tools/rea-control-center --placement ANOTHER_NEW_DIRECTORY
```

`rea setup` builds the pinned source with `npm ci` and `npm run build:cached`.
`rea-swiftc` supplies the explicit SDK and a local module-map VFS overlay.
The Ghidra profile allows a 4 GB heap and 900-second startup deadline. Control
Center uses `AARCH64:LE:64:AppleSilicon`, Objective-C message analysis, and a
recorded type-metadata analyzer exclusion. General targets use their own profiles.

## Persistent static sessions

```bash
research/tools/rea-session PLAN.json NEW_OUTPUT_DIRECTORY
research/tools/rea mcp
```

Plans are arrays of `{"name":"TOOL","arguments":{...}}`. One persistent server
runs all calls and saves schemas, responses and errors. An empty plan discovers
schemas. Closing the server disposes its temporary Ghidra project. Snapshots
cache exact results; saved projects under `research/local/projects` are separate.
The workflow also accepts Dock and other selected binaries through `open_binary`.
Thinning universal Mach-O inputs and recording UUID/SHA-256 precede analysis.

## Validated Control Center findings

Thin image UUID: `222bb8872e443d95bed581f8c80d8805`.
Placement addresses are admitted only for this UUID; seeds are checked against
Mach-O `LC_FUNCTION_STARTS`. The verified recipe completes eight requests and
seven decompilations. Local evidence: `research/local/rea-placement-verified-pass2/`.

| Entry | Current finding |
| --- | --- |
| `0x100252038` | Native placement caller; includes call at `0x100252168` |
| `0x1000e1d00` | Coordinator reads source rect, screen and native-window height, then calls public `setFrameTopLeftPoint:` |
| `0x10034f438` | Source rectangle uses the real status view's bounds and accessibility frame |
| `0x1000e189c` | Horizontal placement uses screen bounds, layout direction and shadow insets |
| `0x1000e177c` | Observer cancellation indexed by window number |
| `0x1003e8518` | Wi-Fi delegate callback with unsigned state arguments |
| `0x1003d0bb8` | Native network RSSI-to-three-bar conversion |

For nonzero RSSI, the recovered network conversion is:

```text
x = RSSI + 77.5
bars = clamp(ceil(3 * (0.5 + x / (2 * sqrt(x*x + 450)))), 0, 3)
```

Integer thresholds agree with the scale probe (transitions at −84 and −69 dBm).
This is network conversion evidence; connection/power state and the complete
status glyph producer require separate validation. KDE uses a different scale.

The production tracker wraps the existing native delegate's
`didUpdateUIState:previous:` (`v32@0:8Q16Q24`) and `didFindScanResults:`
(`v24@0:8@16`), forwarding original arguments and coalescing fresh reads.
It uses the existing client context and public CoreWLAN monitoring.

## Live geometry and interaction checks

```bash
research/tools/controlcenter-probe PID inspect
research/tools/controlcenter-probe PID click BentoBox
research/tools/controlcenter-probe PID dismiss
research/tools/controlcenter-check PID NEW_OUTPUT_DIRECTORY --module WiFi
research/tools/wifi-scale
```

Probes accept an explicit Control Center PID and record status-item/window
geometry and classes. They open native modules without changing settings. The
check restores native roots, configuration and open-module vertical anchors.
Current live evidence covers five active module types and inactive Now Playing
at top, bottom and floating positions. Modules keep native dimensions and a
measured ten-point horizontal shadow margin. Full results are in
[controlcenter-compatibility-2026-10-17.json](controlcenter-compatibility-2026-10-17.json).

Objective-C private calls require verified runtime encodings. Recovered Swift
signatures, resilient layouts and unresolved ivar offsets are analysis material;
runtime code uses validated public setters and intact native view trees.
Continue with module keyboard/AX/resize behavior and Dock item ownership.
Widgets are excluded from analysis and implementation scope.

## Dock item ownership

The arm64e Dock metadata contains 4,004 Objective-C implementations. Five static
requests decompile all four selected ownership methods successfully; evidence is
`research/local/current-pass/rea-dock/` and [dock-items.json](dock-items.json).
`DOCKInstallTransaction dockContents` creates an array and associates numeric
identifiers with native tiles under a mutex. `tileForIdentifer:` uses `NSMapGet`
on the transaction map. `Tile fileURL` resolves URL resources/bookmarks. Base
`Tile bundleIdentifier` returns nil; desktop tiles provide an override.
Runtime ABI, generation handling and action routing remain integration gates.
The future thick panel consumes application/items; Trash stays separate.

## Dock screen reservation and native-bar hiding (2026-10-17)

Sessions: `research/local/rea-dock-reservation-{,callers-,decompile-}*` on the same Dock
image (UUID `485b91459ff03738b6fddc9d9eb50e6c`). Dock imports the primitives a replacement
panel needs; their only resolved call sites:

- `SLSSetDockRectWithOrientation` (stub `0x1002e7aa0`) is called only from
  `FUN_10003572c` (callers `0x100018364`, `0x100036274`, `0x100065610`, `0x1000656e0`,
  `0x100067810`). Arguments: x, y, w, h as doubles (x comes from `FUN_100018d1c`), the
  global connection `DAT_1003ebee0`, a caller-supplied 32-bit value (display), and an
  orientation code: 2 by default, 3 when `DAT_1003ec110 == 1`, 4 when it is 2. The last
  rect is cached and identical calls are skipped. Before the call Dock posts
  `CGSPostBroadcastNotification(0x4b1, {float x,y,w,h; display; orientation}, 0x18)`.
- `CGSSetMenuBarBounds` (stub `0x1002e6ac0`, four callers): `FUN_10014c30c` resets it with
  `(0,0,0,0, -2.0, connection, 1)`.
- `SLSTransactionSetMenuBarSystemOverrideAlpha` (stub `0x1002e7cb0`, five callers):
  `FUN_10010e894` sets an animated alpha per space id in a list on a transaction, or
  `SLSTransactionClearMenuBarSystemOverrideAlphas(transaction)` to restore.
- `SLSGetDisplayMenubarHeight` is read from `FUN_100229fcc`.

These are signatures recovered from call sites; the exact types (display id vs. other
32-bit value, float vs. double for alpha) still need validation against SkyLight before
any call. Next: decompile `FUN_100018d1c` and the five reservation callers, then
SkyLight's implementations.
