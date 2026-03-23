# Control Center analysis with REA

[REA](https://github.com/morluto/rea) is installed from source at
`research/local/rea`, pinned to `e5ee3ac658cd10ba23700e1757c86ce0a4520406`
(package 6.5.0). Dependencies and Apple binaries remain ignored. No agent
configuration, credentials or global MCP registration are changed.

```bash
# Existing Ghidra and Java prerequisites: research/tools/reverse setup
research/tools/rea setup
research/tools/rea doctor --provider ghidra --json
research/tools/rea-control-center
# After the survey has made the thin copy:
research/tools/rea inspect-native-dispatch-metadata research/local/binaries/ControlCenter-arm64e --json
```

`rea setup` above is mak4's wrapper: it builds the pinned checkout locally,
using `npm ci` and `npm run build:cached`. It does not invoke upstream's
interactive client-registration setup. The wrapper selects Homebrew Ghidra
12.1.4, Temurin 25.0.4.1 and an isolated official Node 24.18.0 binary installed
through the research tap. The ordinary Homebrew Node currently fails because
it references simdjson ABI 33 while ABI 34 is installed. Research Node is
keg-only; existing programs' runtime selection is preserved.

REA's macOS ownership check compiles a Swift helper. This CLT installation has
two module maps defining SwiftBridging. `research/tools/rea-swiftc` supplies a
local VFS overlay omitting the duplicate auto-discovered map, with an explicit
macOS SDK. System files are untouched.

The survey thins the saved universal ControlCenter to arm64e, verifies the
binary UUID, and saves SHA-256 provenance. REA rejects universal Mach-O inputs.
Its own Ghidra database is temporary; existing `research/local/projects` are
never opened. File offsets refer to the thin file. The survey's known method
address is admitted only for UUID `222bb8872e443d95bed581f8c80d8805`.

The wrapper permits a 4 GB Java heap and a 900-second startup deadline.
The Control Center recipe selects Apple's AArch64 language and disables
**Objective-C Type Metadata Analyzer**, whose unsupported `b`
encoding fails on this binary, while preserving the message analyzer.
REA records this omission in the analysis profile. The general CLI keeps
header-based language selection and default analyzers for other targets.
Static dispatch metadata
can still be read independently of Ghidra. Environment overrides are supported
for deliberate alternative profiles.

`research/tools/rea-session PLAN.json NEW_OUTPUT_DIRECTORY` runs an array of
`{"name":"tool_name","arguments":{...}}` calls through one persistent MCP
server. It admits static analysis tools, saves discovered schemas and complete
responses, and closes the server at the end. An empty plan discovers schemas.
This avoids reimporting for every query. Upstream snapshots cache exact results,
not a reusable Ghidra database: new queries in a new session still need analysis.
Use `research/tools/rea mcp` for another session-scoped MCP client.
The complete `rea-control-center` recipe was also run successfully; its seven
responses, target manifest, expanded metadata, seeds and snapshot are at
`research/local/rea-controlcenter-recipe-20261017/`.

The initial metadata extraction is
`research/local/rea-controlcenter-dispatch.json`. It reports 472 class records
(including metaclasses), 238 Objective-C implementations, 1,036 ivar records,
58 Swift conformance records and 48 static Swift dispatch slots before reaching
the default record budget. The expanded read
`research/local/rea-controlcenter-dispatch-expanded.json` uses `--maxRecords 20000`
and recovers 150 conformance records and 1,222 dispatch slots, including
`MenuPositionCoordinator` and `StatusItem` vtable candidates. The survey wrapper
uses this larger budget. Coverage remains
partial: generic/resilient Swift layouts, some external superclass bindings
and dynamic ivar offsets are unresolved. In particular, zero or unresolved
Swift ivar offsets must not become hard-coded runtime offsets.

Useful recovered declarations include `MenuPositionCoordinator` with
`statusItem`, `window`, `windowNumber`, `displayId`, `shadowInsets`,
`_anchorAlignment`, `_idealWidth` and `observers`, plus `WiFiController` with
`signalBars`, `interfaceDetails`, `_connectedNetwork` and `sink`.
These establish investigation targets, not the behavior of those fields.
Next follow references to those fields and the popover/window selectors, then
decompile their actual callers. Validate native ABI and live behavior before
using any private method in the replacement.

The corrected persistent session completed all 13 requests:
`research/local/rea-controlcenter-followup/`, with an evidence bundle at
`research/local/rea-controlcenter-followup-evidence.json`. Its cold Ghidra
overview took 165.8 seconds; the following batch decompiled eight functions
successfully in 47.9 ms. These are tool timings for this run, not a controlled
comparison. The session closed and deleted its temporary project. Scoped
`doctor --provider ghidra` reports healthy; other optional providers are not
required or installed.

Control Center's `WiFiClientDelegate::didUpdateUIState:previous:` at
`0x1003e8518` forwards to `0x1003e82a0`, whose code formats both values as
hexadecimal integers, then dispatches through `0x1003e64b0`. It is not safe to
interpret the callback values as Objective-C objects from the selector name.
The live encoding probe did not confirm loader worker exit and retained its
mappings; no guessed private callback was installed. Details are in
`research/local/ControlCenter-wifi-labels-2026-10-17.log`.

The `showRelativeToRect:ofView:preferredEdge:` reference found by REA belongs
to the video-reaction tip path (`0x10007c370`), not a demonstrated main module
popup path. `StatusItem::windowDidResize:` calls `0x10034f048`; following its
callee stubs identifies native status-background drawing. Neither finding
proves main Control Center popup anchoring. Follow the recovered coordinator
vtable targets instead.

REA's string xrefs also identify functions containing RSSI reads, including
`0x1003dcc04` (network result conversion) and `0x1003d94e4` (interface details).
The result converter's `signalStrength` read is for a tether device, so it must
not be mistaken for the current Wi-Fi status glyph. Selected exports live under
`research/local/decompiled/ControlCenter/`. The existing exporter now accepts
`0x` addresses inside a function, resolving the containing entry before export:

```bash
research/tools/reverse decompile ControlCenter 0x1003dcec4 0x1000e0f54
research/tools/wifi-scale
```

The read-only scale probe verifies native method encodings before invocation;
its reproducible sample results are in `research/wifi-scale-2026-10-17.json`.

Following those RSSI xrefs reaches `0x1003d0bb8`. The constants in this exact
thin image are 77.5 and 450.0; assembly uses `frintp` (ceiling), which the
pseudocode alone obscures. For nonzero RSSI the recovered conversion is:

```text
x = RSSI + 77.5
bars = clamp(ceil(3 * (0.5 + x / (2 * sqrt(x*x + 450)))), 0, 3)
```

Its observed integer thresholds agree with the CoreWLANKit probe. RSSI zero
returns three in this helper; connection/power state must be handled separately.
This establishes native network conversion code, not the complete status model.

Local runtime metadata identifies `CWWiFiUIProxyClient` with
`queryWiFiUIState` encoding `Q16@0:8` and
`didUpdateUIState:previous:` encoding `v32@0:8Q16Q24`.
An isolated unsigned probe's query crashed its own process with an unrecognized
`queryWiFiUIStateAndReply:` selector on an XPC interface named
`CWWiFiUIProxyKeychainRequest`. This demonstrates that an ABI match is
insufficient to use the private API outside its intended client context.
It was not added to the production tracker; no Control Center restart or
network-setting change occurred. Local diagnostics:
`research/local/wifi-ui-{methods.log,events-2026-10-17.log}`.

The partial saved Ghidra project does not contain every recovered vtable target
as an analyzed function, and sometimes folds a candidate into an earlier body.
For example, `0x1000e1d00` is not an analyzed entry there. Keep those targets as
candidates requiring boundary/assembly validation, rather than deriving callable
Swift signatures from a slot number.

The coordinator candidate at `0x1000e189c` does have an analyzed body. Its
assembly/pseudocode contains horizontal placement constrained by rectangle
edges, native/SwiftUI layout-direction checks and shadow insets, with a caller
at `0x100252168`. `0x1000e177c` cancels an observer indexed by window number.
These provide the next concrete positioning/lifecycle targets. Their full
Swift calling convention and the origin of the input rectangles remain unknown.

## Placement follow-up

The next session completed all eight requests and decompiled all seven selected
functions. Local evidence is `research/local/rea-compatibility-pass2/` and
`research/local/rea-compatibility-evidence.json`. Reproduce its query recipe with:

```bash
research/tools/rea-control-center --placement research/local/rea-placement-new
```

This recipe admits placement addresses only for the known image UUID and checks
the two missing function seeds against Mach-O `LC_FUNCTION_STARTS`. The call at
`0x100252168` belongs to entry `0x100252038`; it is not itself an entry. The
coordinator at `0x1000e1d00` reads the status item's screen, native-window height
and source rectangle, then calls the public `setFrameTopLeftPoint:` on its
module window. Source helper `0x10034f438` uses the actual status view's bounds
and `_NSAccessibilityFrameInView`. The placement path includes layout direction,
screen bounds, shadow insets and a six-point margin. Its Swift calling convention
remains incomplete; no recovered Swift signature or ivar offset is used at runtime.

The live probe confirms the source rectangle follows the rehosted SwiftUI view.
On this 1440×900 screen the native 490×822 module opens at y54; from a floating
host at y400 it instead opened at y−414. The replacement therefore wraps the
verified public setter on `ControlCenterApp.ModuleWindow` only, associates its
placement with a press in a hosted custom item, and bounds its position.
It preserves native content/actions, dimensions and the measured ten-point
horizontal shadow margin. A subsequent Wi-Fi-specific live check exposed a
horizontal overflow too: its 510-point frame reached x1555 on a 1440-point screen
from the floating host. Horizontal placement is now clamped at the shadow margin
when native placement goes farther outside it; normal native positions are kept.
`moduleHook=unavailable` leaves native behavior when class/encoding checks fail.

`research/tools/controlcenter-probe PID inspect|click|dismiss [MODULE]` records
only selected status-item and visible-window geometry/classes. It does not read
network names or content, change settings, swap Swift object classes, or call
unknown Swift functions. `research/tools/controlcenter-check PID NEW_DIRECTORY`
checks all three positions and restores the prior configuration and native roots.
These are opt-in live interaction tools, separate from the static REA recipe.
