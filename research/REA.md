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
geometry and classes. The inventory also includes batched WindowServer bounds
and on-screen flags keyed by window number; native AppKit frame fields can differ
from the actual revealed position. Inspect the foreground app before fullscreen
checks and reuse an existing fullscreen app. Probes open native modules without changing settings. The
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

## Dock screen reservation and native-bar hiding

Current findings: [dock-reservation.json](dock-reservation.json). Dock image UUID:
`485b91459ff03738b6fddc9d9eb50e6c`. The seeded REA session in
`research/local/continuation-pass/dock-reservation/` completes four requests and
six decompilations; every entry is verified against `LC_FUNCTION_STARTS`.

- `0x100018d1c` computes an integral rectangle from current Dock dimensions and
  orientation. Size-change paths at `0x100065610`/`0x1000656e0` update it with
  reason 1; display-change handling at `0x100067810` uses reason 4. The animation
  thread at `0x100018364` refreshes it when relevant dimensions change.
- Wrapper `0x10003572c` passes rectangle components in d0–d3, connection in w0,
  reason in x1 and orientation in x2. Orientation codes are 2/3/4 for the
  corresponding Dock orientation branches. The reason is not a display ID.
- SkyLight `_SLSSetDockRectWithOrientation` (`0x185d567b4`) serializes four floats,
  a 32-bit reason and 32-bit orientation into one-way Mach message `0x7306`.
  `_SLSSetDockRectWithReason` (`0x185d566d8`) uses the same wire format with zero
  orientation. The server handler stores these fields in session data; this alone
  does not demonstrate screen-reservation effects.
- `_SLSGetDockRectWithOrientation` (`0x185d56548`) takes a connection ID and output
  pointers for CGRect, reason and orientation. The last two are 32-bit values.
  `research/tools/dock-reservation-probe.mm` admits only the analyzed SkyLight
  UUID `995bcbdd56563d16bfa10ab357c2a13e`. Its live getter returns rectangle
  `(471,900,498,0)`, reason 5, orientation 2; public display/visible frames are
  unchanged across the query. Reason values' full meanings remain unknown.
- `_SLSSetMenuBarBounds` (`0x185d56b98`) validates revealAmount in [0,1] unless
  its reset flag is set, serializes bounds/reveal/reset into message `0x7331`,
  and reports invalid connection/reveal as error 1002. Dock's reset caller at
  `0x10014c30c` uses zero bounds, reveal −2 and reset enabled.
- Dock's `0x10010e894` builds per-Space menu-bar override-alpha transactions and
  clears overrides for restoration. Transaction alpha ABI remains unvalidated.

Selective framework exports use the existing Ghidra project with read-only
access; copies for this investigation are in
`research/local/continuation-pass/skylight-reservation/`. The extracted shared-cache
SkyLight file is not a standalone loadable Mach-O; use its existing project.
Raw Apple pseudocode remains ignored.

```bash
make build/dock-reservation-probe
./build/dock-reservation-probe  # getter only; no injection, setters or windows
```

Next: validate setter authorization, server-side menu-bar bounds handling,
per-display effects, original-state capture and restoration before implementing
native-bar suppression/reservation. No reservation or hiding setter has been
called by this continuation. Dock applications/items in the panel exclude Trash.

## Menu-bar visibility evidence

`research/local/bar-recovery/controlcenter-dispatch.json` records REA’s 238
Objective-C implementations for the thin Control Center image (SHA-256
`32af71d6a5132ffeeeaa1923f86f4ee3f79e2c4d3d7a9055cc757128cdb1e36c`).
AppKit’s saved Ghidra project exports visibility symbols, including native
menu-bar presentation-instance queries and Space reveal notification labels.
Production status hosting uses native window notifications and WindowServer slot
visibility; no recovered Swift signature or guessed private visibility ABI is called.
Live hide/reveal/click coverage is recorded in
[bar-visibility-compatibility.json](bar-visibility-compatibility.json).

Selective AppKit exports identify `+[NSMenu menuBarVisible]` at `0x183efd2dc`
as an AppKit-presentation query (with a Carbon fallback). The presentation path
asks the active/user menu-bar instance for visibility. Separate front/Space
queries are at `0x184a82334` and `0x184a822fc`. These are distinct code paths;
the exports do not establish that `menuBarVisible` tracks transient fullscreen
reveal. Raw exports are in `research/local/decompiled/AppKit/`; no private calls
from them are added to the runtime.

## Dock system services and application messages

[Dock service findings](dock-services.json) records six verified Dock entries from
`research/local/panel-combo/rea-dock-services/`. REA completed four requests and six
decompilations; seeds match `LC_FUNCTION_STARTS` for the admitted image. The extra
server reads badge text from XPC `string`, and custom images from `icon_data`,
`width`, `height`; image rows are aligned to 64 bytes and the data provider retains
the XPC storage. Tile labels have three priority slots and a disabled state.
Progress removal uses -1. These are static findings, not a validated receiver ABI.

The installed Dock launch-agent manifest declares server, Spaces, fullscreen,
Control Center, downloads and other Mach services. Replacement shutdown must
preserve the required interfaces and disable native UI work; it cannot be inferred
from successfully hiding native windows. No launch-agent state changed.
The independent item model uses public lifecycle/activation and preference APIs;
it does not yet receive native badge/progress/custom-icon messages.

Dock serialization evidence is in
`research/local/panel-combo/rea-dock-serialization/` (four requests, six
successful decompilations). `DOCKURLTile` reads/writes `url` and `label`, distinct
from file tiles’ `file-data`/`file-label`. Folder serialization adds `showas`,
`displayas`, `arrangement`, `preferreditemsize`. The independent model implements
those fields and tests them. Extra-server connection setup chooses in-process or
architecture-specific helper names, creates an XPC queue/connection and sends a
setup request. Sender validation, endpoint transfer and complete application Dock
messaging remain unvalidated; these exports alone do not enable native shutdown.

## Dock primary action paths

`research/local/task-applet/rea-actions/` is a completed four-request session with
four successful decompilations, seeded against the admitted Dock image’s function
starts. `Tile::open` at `0x1000570c4` forwards to `0x10003f43c`.
`DOCKFileTile::doAction:fromKeyboard:` at `0x100039f24` branches on native tile
state/type and schedules blocks through a coordinator; URL action at
`0x100067ee4` schedules a block carrying the URL. Process-tile action at
`0x10005dcc0` forwards to an unresolved Objective-C stub. Coordinator helper
signatures and complete launch flags remain unvalidated; the opening-worker
evidence below covers primary reopen and Command-click reveal.
The task applet uses public activation/LaunchServices for primary presses; it does
not call these recovered entries or claim complete Dock action compatibility.

## Native opening workers and current public adapter

Two completed sessions under `research/local/panel-layout/` decompile four verified
entries: tile-open helper `0x10003f43c`, URL action block `0x100067f94`, tile worker
`0x10003f5cc` and URL worker `0x100068058`. Each seed matches `LC_FUNCTION_STARTS`.
The tile helper captures its bookmark under the native mutex, then dispatches a
worker. That worker resolves bookmark/resource information, builds Apple-event
parameters and calls `LSOpenFromURLSpec`. Native modifier branches also include
Finder reveal and process-hide behavior. The worker masks flags with `0x180000`
and routes `0x100000` (Command without Option) to the Finder-reveal branch.
The adapter maps that case to `activateFileViewerSelectingURLs:` for file targets.
Shift/Control are outside that recovered mask. Option and Command+Option behavior,
including preference-dependent hiding, remain unimplemented. No recovered private
entry is called by the replacement.

The public adapter uses `NSWorkspace openApplicationAtURL:configuration:` for
applications, reuses the selected installation and permits native open/reopen
delivery. Files/URLs use `openURL:configuration:` with default handler policy.
`make test-panel-reopen` verifies the callback/window behavior against a dedicated
running windowless app, with the same PID and restored original fullscreen state.
The model resolves bookmarks before serialized paths, caches prepared preference
rows for focus/hide/show updates and resolves the selected bookmark again for an
explicit open/reveal. Filesystem fixtures cover moves and invalid-bookmark fallback.
The 35 model and 27 task checks cover reveal routing, actual offscreen mouse
tracking and modifier isolation for AX/programmatic presses. Current evidence:
[dock-actions.json](dock-actions.json). Full Dock action/service compatibility
remains unvalidated.

## Interactive validation of the public action adapter

`panel-items preview [HEIGHT] [SECONDS]` hosts the real Oxygen task/clock view
with the REA-derived primary/open and Command-reveal mapping. It calls public
Workspace APIs and leaves native Dock/menu services intact. The live test finds
the signed windowless fixture’s task through AX, then verifies both AX press and
a physical first click reopen its existing PID and create its window. The fixture
exits and the original foreground app/state is restored. Exit tests cover timed
expiry, SIGINT, SIGTERM and SIGHUP. Evidence: [panel-preview.json](panel-preview.json).
No new private ABI or native UI suppression is exercised by these tests.

Current user acceptance failures and REA priorities are recorded in
[Claude execution handoff](CLAUDE_HANDOFF.md). Global application menu visuals
already exist in KDE appmenu; native menu ownership belongs to AppKit/WindowServer.
The task/clock host has no overview/fullscreen lifecycle or native UI suppression.
