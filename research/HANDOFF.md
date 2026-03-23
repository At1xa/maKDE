# Menu-bar replacement and reverse-engineering handoff

## Latest continuation: 2026-10-17

The desktop uses the native menu bar with injected Oxygen icons. Replacement
previews are off after checks; ControlCenter retained PID 43895, and T3 was never
closed. Work remains on `menubar-replacement`. This section supersedes older
status/limitation statements below. Full 1:1 compatibility and whole-system
performance parity have **not** been achieved.

Claude CLI actually used `claude-opus-5-5` in three scoped runs; OpenCode used
`opencode/big-pickle` for a bounded independent review. Reports and complete
streams are ignored local artifacts:

- `research/local/opus-compatibility-2026-10-17.{md,jsonl}`: native Cmd-drag.
- `research/local/big-pickle-compatibility-2026-10-17.{md,jsonl}`: review;
  cross-owner packing reproduced, other AX/keyboard claims remain unverified.
- `research/local/opus-popup-bounds-pass2.{md,jsonl}`: native module bounds.
- `research/local/opus-status-adoption-pass2.{md,jsonl}`: new-item adoption.
- `research/local/big-pickle-final-pass2.{md,jsonl}`: final lifecycle review.

REA completed another eight-query session, decompiling seven of seven placement
functions: `research/local/rea-compatibility-pass2/`, evidence bundle
`research/local/rea-compatibility-evidence.json`. Function-start validation
established `0x100252038` as the caller's real entry and seeded `0x1000e1d00`.
The native coordinator obtains a source rectangle from the real status view,
then calls public `setFrameTopLeftPoint:`. Reproduce through the tracked
`research/tools/rea-control-center --placement NEW_DIRECTORY`; details in
[REA.md](REA.md). No guessed Swift calling convention is used in the runtime.

Implemented continuation:

- A shared CFMessagePort command channel in `src/menubar/control-port.hpp`:
  subsequent menu title/bar/status commands go to the owner's main loop without
  another loader worker. Initial loading remains native. A loader verification
  error can coexist with a valid endpoint; uncertain command deliveries are never
  replayed. **Raw injector worker-exit/mapping retention is still unresolved.**
- Native status Cmd-drag works when the host overlaps the real native bar.
  Bottom/floating drag is refused because native WindowServer tracking follows
  the physical cursor and can remove an item outside its real bar.
- Fitting native slots retain gaps/interleaving across owners. Two signed real
  AppKit processes reproduced the old overlap and now pass. `packedGroups`
  exposes local compaction for narrow/unknown slots; cross-owner compression is
  still unfinished.
- Custom views remain opt-in with `customViews:true`. Control Center's eight
  real SwiftUI status items were hosted successfully. Its 490×822 module opened
  at y−414 from a y400 host before the fix; the scoped public setter now bounds
  or flips it while preserving native content, size and the ten-point shadow
  margin. Wi-Fi-specific checking then exposed a horizontal overflow to x1555
  on the 1440-point display; the bounds now correct that overflow too.
  A second fix records the native requested top/source displacement
  so an open module returns vertically to its native anchor during restore.
- New status windows are adopted automatically from public occlusion/move/resize
  notifications, deferred out of AppKit setup with a generation guard. Closed
  retained windows are rejected. Unsupported windows await explicit refresh.
- Public and native Wi-Fi callbacks share a fresh read. Regression reproduced
  an old-session callback splitting a newer session's burst; validation/CAS fixes
  it. ThreadSanitizer passes. Prior Claude's battery-burst coalescing and asset
  composite invalidation are retained. Latest icons were hot-applied.

Reproducible checks:

```bash
make test
make test-menubar-bar test-menubar-events test-menubar-control-port
make test-menubar-status test-menubar-multi-owner test-menubar-status-native
make test-menubar-titles-native
research/tools/controlcenter-check CONTROL_CENTER_PID NEW_OUTPUT_DIRECTORY
```

The last command is opt-in and opens/closes only the native module without
changing settings. It saves/restores shared preview configuration and checks
native content size, on-screen placement, original status-root ownership and
the still-open module's native anchor. Do not run foreground AppKit tests
concurrently with it. The probe accepts an explicit Control Center PID and
records geometry/classes only. Live files are under
`research/local/controlcenter-*-pass2/`; final verified paths are recorded in
the tracked compatibility evidence JSON.
The final live run is `research/local/controlcenter-final-pass2/`; its three
restored-open snapshots all match stock `{{960,54},{490,822}}`. The final native
status integrations are `research/local/status-final-verified-pass2.log`.
The post-reload icon capture `research/local/icons-final-pass2.log` records an
actual native delegate event and an RSSI refresh, while the public quality
counter remains zero. That demonstrates delivery, not measured RF latency.
The later module matrix with the horizontal fix is
`research/local/controlcenter-modules-final-pass2/`. Now Playing is currently
inactive and opens no stock module, so its check is explicitly marked
`--expect-no-popup`; this does not establish active media controls parity.
An AppKit fixture run overlapped live tests and failed with unavailable native
WindowServer slots and cascading cleanup failures. Its isolated rerun passes:
`research/local/status-bounds-isolated-pass2.log`. Keep foreground tests serial.

Remaining gates, in implementation order:

1. AX/keyboard-opened native modules and right-click/Option-click, module size
   changes and source movement while open; current placement association starts
   on ordinary left press. Physical Cmd-drag/ghosts and restore mid-drag need
   interactive validation. Off-bar reordering requires a separate design.
2. Global cross-owner layout under compression and newly launched status owners.
   Current automatic discovery is inside an already instrumented owner only.
3. Multi-display/scale/RTL, hotplug, Spaces/fullscreen, native keyboard status
   navigation and actual VoiceOver, then native-bar suppression/reservation.
4. Full native-versus-replacement latency and CPU/GPU/memory/wakeup gates with
   REA/model helpers stopped. Idle layout and warm-title tests do not establish
   complete replacement performance parity. Retire superseded render paths only
   after those gates pass and restoration is proven.

## Earlier pass: 2026-10-17

The desktop still uses the native bar with injected Oxygen icons. No persistent
injector process is needed after loading; the complete replacement previews
remain off. T3 was never closed. Changes stay on `menubar-replacement`.
Signal/surface changes and their tests are committed in `0f2d9bc`.

The Wi-Fi handoff now keeps the newest pending report, rejects callbacks from
stopped sessions/other interfaces, and clears queued quality reports when a
fresh power/link read supersedes them. The old comparison against the displayed
level could leave an out-and-back burst on its middle level. Regression and
real-thread tests reproduce that failure in the old algorithm and pass with
the channel; ThreadSanitizer also passed. Monitoring registration failures and
RSSI/callback diagnostics appear in `menubar-icons list`. The new runtime was
hot-applied while preserving all previously enabled icons.

Physical signal-update latency is **not yet established**: captured direct
CoreWLAN readings around -69 to -72 dBm agreed with the old KDE quarter scale,
and the live public-event client still reported zero quality callbacks during the
observation. Native CoreWLANKit's verified int-returning `CWNetwork` methods
report a maximum of three bars, with observed transitions at -84 and -69 dBm.
Thus native full bars and KDE half bars can describe the same -69 dBm signal.
That helper's mapping alone does not prove Control Center's status glyph uses
it. Existing KDE thresholds are preserved pending the actual producer trace.
Evidence: `research/local/wifi-{live-comparison,native-scale,final-list}-2026-10-17.log`.

The independent status surface now keeps fitting owner groups inside a narrow
floating width. Its lifecycle suite has 21 passing checks. Oxygen overlays
survive moving an intact host tree to `mak4.status-preview`; the regression
uses real AppKit windows and exercises the normal reattach path. Privacy
indicators retain their live glyphless host. Signed ordinary/sandboxed owner
integration and `make test` pass.

A disposable SwiftUI custom-status probe demonstrates model-driven width
updates, popovers anchored before/after rehosting and movement, and restoration.
Run `research/tools/custom-status-probe`; tracked results are
`research/custom-status-probe-2026-10-17.json`. This does not establish native
Control Center anchoring or enable custom system views in the replacement.
Restore while a popover is already open remains a separate lifecycle check.

[REA setup and usage](REA.md) now provide an actual pinned local CLI/MCP
workflow, not only a plan. Its temporary Ghidra project leaves saved projects
untouched. Initial metadata is `research/local/rea-controlcenter-dispatch.json`;
initial decompilation and survey responses are in
`research/local/rea-controlcenter-fixed/`. That first survey disabled the
message analyzer and encountered the unsupported `b` type metadata encoding.
The wrapper was corrected to disable only the **type metadata** analyzer;
the follow-up uses explicit method seeds recovered from the exact binary.
Do not describe the first survey as having this corrected profile.
The corrected follow-up completed 13 calls, decompiled all eight selected
functions, saved `research/local/rea-controlcenter-followup-evidence.json` and
closed its temporary project. Expanded metadata with a 20,000-record budget
recovers 1,222 Swift dispatch slots (still partial/unsupported for some forms).
The RSSI converter at `0x1003d0bb8` uses a smooth formula rounded upward, agreeing
with the measured native thresholds. `CWWiFiUIProxyClient` has a verified
unsigned-state ABI, but its query crashed a disposable unsigned probe at the
XPC boundary. No private UI proxy client was instantiated in Control Center.
Full findings and remaining validation points are in [REA.md](REA.md).
The complete tracked `research/tools/rea-control-center` recipe also passed;
its manifest, expanded metadata, seeds, seven responses and snapshot are in
`research/local/rea-controlcenter-recipe-20261017/`.

REA's callback findings now feed the actual tracker: reversible wrappers on the
existing native delegate's `didUpdateUIState:previous:` and `didFindScanResults:`
forward every original argument, then coalesce a fresh main-thread RSSI read.
Both methods must exist directly on the expected class with exact encodings;
otherwise they are skipped with a diagnostic. Existing public monitoring stays
as fallback. There is no added timer, private client, scan request or delegate
replacement. Original IMPs remain available for callbacks in flight; off/restart
reject old work, restore owned hooks and preserve foreign wrapper chains.
The fixture covers forwarding, burst coalescing, off/restart including an
in-flight original call, incompatible/inherited methods and foreign wrappers.
It and ThreadSanitizer pass. The new runtime was applied successfully and both
actual native methods passed the encoding gate. Initial live diagnostics:
`research/local/native-wifi-live-list-2026-10-17.log`; event-delivery latency is
still an observation to complete, not established by the fixture.
The subsequent quiet live capture still counted zero public quality and native
delegate events (`research/local/native-wifi-observed-list-2026-10-17.log`).
Do not claim physical RF update latency has been demonstrated from installation
or synthetic callback forwarding alone.

Claude's response metadata confirms `claude-opus-5-5`. Its reviews are
`research/local/opus-wifi-fix-2026-10-17.md` and
`research/local/opus-rea-2026-10-17.md`; OpenCode Big Pickle's replacement
review is `research/local/big-pickle-replacement-2026-10-17.md`.
Native-event implementation/review: `research/local/opus-native-wifi-events-2026-10-17.md`;
Big Pickle's REA summary: `research/local/big-pickle-rea-2026-10-17.md`.
Full JSONL logs retain each helper's intermediate work.

Custom-view rehosting (follow-up pass, same day): `"customViews": true` in
bar.json now also hosts `item.view` owners, the category Control Center's
SwiftUI items belong to. The whole `NSStatusBarContentView` root moves, so the
view and any overlays inside it (Oxygen icons) keep their own event handling; no
proxy class is installed. An app-local event monitor, installed only while a
custom view is hosted, refuses Cmd-press/drag in hosts (`unsupported`). The
disposable suite (23 checks) shows the view's own click opening an NSPopover
anchored to the panel. Two lifecycle facts were measured, not assumed: the open
popover is an `_NSPopoverWindow` child of the host, and restoring left it
floating at the closed panel's position. `unhost` now moves visible children to
the native window, offset by the root's WindowServer displacement, so they stay
open and attached. In the other direction, AppKit itself closes a popover whose
view leaves its window (`shown` becomes 0 after the window is ordered out);
re-showing that window would leave an unmanaged zombie, so hosting deliberately
does nothing there. Native status windows consume Cmd-press for their own drag.
Default remains off; live Control Center was **not** rehosted, and its module
windows' MenuPositionCoordinator placement while hosted is still unverified.

Icon runtime optimizations from OpenCode Big Pickle's read-only review
(`research/local/big-pickle-icons-perf-2026-10-17.md`), each checked against the
code before acceptance: CoreWLAN's public power/link/SSID/mode callbacks now
share the native hooks' single queued main-thread read (previously one blocking
CoreWLAN read per callback); the three battery notify(3) keys a single change
posts are read once together (one IOKit/prefs read instead of three); changing
the assets directory drops cached composites and redraws attached overlays.
A mixed public/native burst test asserts one read; Wi-Fi tests pass under
ThreadSanitizer. Rejected as incorrect or negligible: the claimed
`alternateImage` forwarding bug (the off path already calls Apple's alternate
IMP), caching failed decodes (deliberate), per-layout hash lookups and key
strings (only after explicit redraws). These changes are not yet hot-applied.

Remaining replacement gates: actual Control Center custom-view/popup lifecycle,
cross-owner placement/order and drag behavior, native screen reservation and
full-screen/multiple-display transitions, then whole-bar CPU/GPU/memory/input
latency comparison. No whole-bar performance-parity claim is made.

## Earlier implementation

Work lives on `menubar-replacement`. Main already has the KDE cleanup in
`bf416d3`; the title renderer and event-driven background are in `996ac65`.
The configurable menu surface and reverse-engineering workflow are committed
in `3f89c6a`. The status-surface implementation and native integration tests are
in `a93f6bd`; subsequent live-labeling/injector fixes are on the same branch.
This pass adds a separate configurable menu surface and a native open-source
Ghidra/OpenCode workflow. Do not describe the complete replacement as finished.

## Installed tools and reproducible commands

Homebrew tap: `/opt/homebrew/Library/Taps/mak4/homebrew-research`.
The tracked formula sources are in `research/tools/homebrew`.
They pin official Ghidra 12.1.4 and Temurin Java 25.0.4.1 archives by SHA-256.
Ghidra's macOS arm64 decompiler is built from its included source with clang.
The regular Ghidra formula attempted to rebuild a much larger Java/Gradle stack
on macOS 14; the small tap avoids that work. Existing system Java selection is
preserved; headless research invokes the Homebrew JDK explicitly.
The GUI wrapper also selects that JDK explicitly while retaining upstream GUI
VM flags. Its startup was verified (`research/local/Ghidra-ui.log`); no
verification GUI process remains running.

```bash
research/tools/reverse setup
research/tools/reverse extract
research/tools/reverse analyze SkyLight MenuBar SetMenuBars ReservedRect
research/tools/reverse analyze AppKit MenuBar
research/tools/reverse label AppKit NSMenuTrackingSession MenuBarImpl StatusItem StatusBarButton
research/tools/reverse analyze HIToolbox MenuBar
research/tools/reverse symbols ControlCenter StatusItem Popover
research/tools/reverse decompile ControlCenter StatusItem popoverWillShow
# Substitute the running ControlCenter PID; runtime labeling never chooses an owner implicitly.
research/tools/reverse label ControlCenter StatusItem --pid PID
research/tools/reverse ask SkyLight 'Explain menu visibility, geometry and screen reservation; identify exact arguments and reversible experiments.'
research/tools/reverse ui
```

OpenCode's installed `opencode/big-pickle` model is the AI assistant. Its plan
agent reads local decompilation output; the native Ghidra scripts do extraction
and decompilation. DecompAI was evaluated but is not part of this working path:
its default runner assumes privileged Linux amd64 Docker. No model credentials
were copied or added, and no Docker service was started.

Claude CLI is authenticated and its response metadata confirms `opus` resolves
to `claude-opus-5-5`. Opus reviews and implements bar correctness/performance
fixes; its local review is `research/local/opus-bar-review.md` and the copied
plan is `research/local/opus-bar-plan.md`. Coding follow-ups use explicit
`--allowedTools Read,Edit,Write,Glob,Grep,Bash` so the helper can run authorized
builds instead of leaving them behind a CLI permission prompt. JSONL logs retain
intermediate progress if a turn or helper process is interrupted.

Apple frameworks and Ghidra projects remain ignored under `research/local`:

| Artifact | Path relative to this checkout |
| --- | --- |
| Extracted frameworks | `research/local/binaries/{SkyLight,AppKit,HIToolbox}` |
| Source OS and binary hashes | `research/local/binaries/manifest.json` |
| SkyLight project | `research/local/projects/SkyLight.gpr` and `SkyLight.rep/` |
| AppKit / HIToolbox projects | `research/local/projects/{AppKit,HIToolbox}.gpr` |
| Control Center partial project | `research/local/projects/ControlCenter.gpr` and `ControlCenter.rep/` |
| Control Center status/popover symbols | `research/local/ControlCenter-symbols.tsv` |
| Live Control Center method encodings | `research/local/ControlCenter-runtime-methods.tsv` |
| Runtime method encodings | `research/local/AppKit-runtime-methods.tsv` |
| Script context project | `research/local/projects/cache-export.gpr` |
| Selected function C, addresses, callers | `research/local/decompiled/SkyLight/` |
| Symbol index and success flags | `research/local/decompiled/SkyLight/functions.tsv` |
| Ghidra diagnostics | `research/local/SkyLight-analysis.log` |
| Big Pickle architecture review | `research/local/big-pickle-analysis.md` |
| Big Pickle decompilation review | `research/local/SkyLight-big-pickle.md` |

`AppKit.gpr` and `HIToolbox.gpr` are created only by their respective analyze
commands. Extraction was verified on this Mac's split arm64e dyld cache.
It needs an 8 GB maximum heap; ordinary analysis uses 4 GB and two workers.
Exported components must use `MachoLoader`: the default extracted-cache loader
requires filesystem provenance unavailable after writing a standalone file.
External framework dependencies are not imported; decompiler signatures and
external types need manual validation before any private API call.

AppKit's broad analysis exceeded its first 300-second limit. The workflow saves
an `.imported` fingerprint and resumes existing analysis rather than reimporting
and discarding it; `--analysis-seconds 900` increases that limit. Partial analysis
is not a ready marker. `reverse label AppKit` additionally reads method addresses
and exact Objective-C encodings from this Mac without activating an app. It
imports 3,614 runtime method labels, filling gaps in stripped symbols, and then
decompiles only selected menu/status methods. Runtime encodings are printed in
each method's decompilation comment; 3,241 basic prototypes are applied to Ghidra.
Aggregate/vector encodings are not guessed. Runtime/extracted AppKit UUIDs must
match before applying labels. C-like inferred signatures can still be
wrong; use the runtime encoding and assembly to validate calling conventions.

Control Center was imported and selected status-item methods exported, including
`_startStatusItemDrag:` and `windowDidResize:`. Ghidra's Objective-C analyzer
reported an unsupported `b` encoding; the project is recorded as imported,
not ready. Selective read-only exports can use it. These Swift/Objective-C
bridges initially had unresolved inferred signatures; do not call methods from
inferred C prototypes alone.
`reverse symbols` searches a matching imported project without modifying it,
exporting addresses, symbol kinds and names before choosing decompilation queries.
The wrapper rejects explicit analysis-timeout reports even if headless exits zero.

Live labeling now also supports Control Center with an explicit `--pid`.
The native research exporter reads class/method metadata and implementation
addresses without touching instances, moving views or installing hooks. It
matches the loaded image UUID to the Apple-silicon slice of the extracted
universal binary, strips IMP authentication and subtracts the image slide before
importing labels/basic prototypes. Symbol-only Ghidra names can differ from
runtime names: the status view is actually `ControlCenterApp.StatusItem`.
The verified `StatusItem` query imported 11 method labels/prototypes. In
particular `_startStatusItemDrag:` is **BOOL**, encoding `v20@0:8B16`, rather
than an event object; `windowDidResize:` is an object, `v24@0:8@16`. This is why
private method names alone are insufficient to choose argument types.
Results and diagnostics are in `research/local/ControlCenter-labels.log`.
One initial research request could not confirm worker exit and retained its
mappings; the subsequent labeled export passed. No runtime hooks were installed.
The exporter refuses oversized responses rather than truncating method records;
use narrower class filters when needed. It builds hashed local research tools
under `research/local/tools`, using the same injector and scoped read extension.
The default filter uses the verified runtime name `ControlCenterApp.StatusItem`;
the broader `StatusItem` query also includes clock/delegate classes.

The earlier intermittent worker-exit warnings led to an injector fix: the remote
worker now acquires its own `mach_thread_self` right instead of recording
`pthread_mach_thread_np`'s borrowed port name. The owned right prevents that name
from recycling before the controller checks termination, and is released after
the check. `MIG_SERVER_DIED` during the exit RPC is handled as server death, with
the same completed-request prerequisite. `test-inject` now exercises 64 rapid
loads into a disposable child; that stress check and signed sandboxed/ordinary
title/status owner integrations pass. Both default and broad live Control Center
label exports pass with the fixed injector. Old retained mappings from failed
requests are not reclaimed speculatively; they disappear when that owner exits.
The original borrowed-port accessor is visible in Apple's
[libpthread source](https://github.com/apple-oss-distributions/libpthread/blob/main/src/pthread.c).

`research/local/menu-event-probe.json` confirms native
`NSMenuTrackingSession` mouse and key handlers receive app-local posted events
(one each), with exact `B24@0:8@16` encodings; original methods are restored.
This supplies an event-driven path for horizontal menu tracking without an
idle timer, a global event tap or Input Monitoring permission.
The preview now installs these hooks only during popup tracking. Real mouse
and arrow events switch root menus in tests; hooks restore exactly afterward.

`research/local/geometry-probe.json` comes from a signed disposable foreground
app. Its active PID matches the frontmost PID. Public menu hiding removed all
level-24/25 native windows and changed visible screen height from 875 to 900;
restoring returned the windows and original reservation. A bare unregistered
binary was insufficient for the global-window part of that test.

`research/local/status-probe.json` demonstrates reversible native view rehosting
in a disposable status owner. Native menu presentation retained its top-bar
anchor, while an explicit screen-coordinate popup correctly followed the host.
The button is flipped; screen-coordinate anchoring avoids that trap. The original
button class/view and status ownership are restored at the end. A normal
container preserves the configured 40-point host while centering the original
24-point content. This was the initial probe; the standard-button lifecycle
work below extends it. Custom views and Cmd-drag remain unfinished.

The status preview now implements standard-button rehosting in
`src/menubar/status.mm`, sharing the native title controller and injection API.
It retains original NSMenu models and native menu-less actions, observes widths
without polling, coalesces layout events, rejects stale work after reapply, and
defers host teardown during nested popup tracking. Its tagged cancellation wake
event is removed after tracking so it cannot poison the next popup. Cmd-drag is
refused while hosted; arbitrary custom views are skipped. New items require
explicit `refresh`; removals restore immediately on native window-close events.
Entries weakly reference the app's status item, so releasing an item removes it.
Hide/show follows native events, including items created hidden. Geometry is
queried once per layout for visible items, and own frame changes do not trigger
a redundant pass. Proxy classes shared across builds can be repaired after KVO
leaves; while KVO is active, its `-class` still reports the proxy superclass.
Both menu/status command APIs keep response pointers independent per caller.

```bash
make test-menubar-status
make test-menubar-status-native
./mak4 menubar-status-preview inspect ControlCenter
./mak4 menubar-status-preview on APP
./mak4 menubar-status-preview refresh APP
./mak4 menubar-status-preview off APP
```

An explicit owner name or `--pid PID` is required. Accessory status owners are
eligible. `refresh` uses the existing-image-only injection path and does not load
an inactive preview. Tests cover standard and custom items, native left/right
clicks and actions, real popup geometry, width changes and unchanged idle layout
counts, restore/reapply during tracking, top/floating placement, new/removing
items, cross-build retirement and exact native restoration. Live Caffeine and
Control Center on/status/off passed by **skipping** their custom views: hosted=0,
skipped=1 and skipped=8 respectively. These are safe-skip checks, not evidence
that system items can already be rehosted. Both previews are left off.

The current status suite passes 20 checks, with two distinct runtime builds
required by the Makefile. It adds item release, hidden-at-creation/show,
visibility/native ordering, nested-popup attempts and outer cancellation, KVO repair and concurrent
response lifetime checks. Native-loader integration passes in signed ordinary
and sandboxed disposable apps, actually hosting one item in each and restoring
its native window, class, content view and view settings. Raw tracked results:
`research/menubar-status-native.json` and
`research/evidence/menu-replacement/status-preview.log`.
Opus's empirical findings and fixes are in
`research/local/opus-status-lifecycle-fixes.md`; its earlier visibility concern
was disproved by native tests, while item retention and nested tracking bugs
were reproduced before fixing. Notched-display content heights, alternate
mouse buttons, custom button menus and packing across owners remain unverified.

Read-only inspection confirmed Control Center uses custom SwiftUI NSHostingView
status views, with `hasMenu=false`; the original status-icon overlays are also
present inside the native hierarchy. Moving a generic NSStatusBarButton cannot
implement their behavior. Inventory is bounded to the injector's 4 KiB reply;
`omittedWindows` and tree `truncated` flags make missing data explicit. It does
not read app titles or accessibility content. Local output is
`research/local/controlcenter-status-inventory.log`. The first inspection load
could not confirm its worker exit and retained mappings; a subsequent rebuilt
inspection passed. Do not silently treat that earlier request as successful.

Fresh helper reports: `research/local/opus-status-audit-next.md` and
`research/local/big-pickle-status-custom-review.md`. The OpenCode report is a
code review, not verified native behavior: in particular its proposed need to
route through the old icons CFMessagePort is unnecessary for our existing
native injector. Use the observed SwiftUI hierarchy and decompiled methods to
design a disposable custom-view/popover experiment before moving real system
items. Existing icon overlay ownership and privacy-indicator updates also need
coexistence checks.

The wrapper rejects script errors even when headless exits zero. It verifies
nonempty output and per-function success flags. A project is reused only after
a successful run and when its extracted binary hash still matches. Decompiler
output is analysis material; implement observed behavior in our own code.

## One password per administrator pass

```bash
research/tools/admin-pass start
MAK4_ADMIN_PASS=1 ./mak4 menubar status
research/tools/admin-pass stop
```

Start presents one macOS password dialog. Subsequent allowed commands use a
short-lived UNIX socket with kernel peer-UID validation. No password, sudoers
entry or login service is saved. The broker permits the menu-bar injector,
native injector, xcrun diagnostics and a no-op verification command; it rejects
other executables. It expires after one hour or ten idle minutes. Explicit
`MAK4_ADMIN_PASS=1` causes an expired or refused session to fail instead of
opening another password prompt. Homebrew tool installation and app-owner menu
injection run as the user and do not need this broker.

## Current implementation and testing

`menubar-titles` changes the **top screen bar's app-menu title drawing**, not
window titles or traffic lights. Its native geometry explains why toggling it
can look identical. Its existing warm title-draw performance gate passes;
that measurement does not establish lower total machine resource use.

`menubar-preview` is the new independent surface (`src/menubar/bar.mm`). It
supports per-display top/bottom/floating geometry, font/size and three theme
colors from `config/menubar.json`. Active app notifications control visibility;
menu notifications/KVO rebuild cached CoreText lines. No idle timer or AX IPC
is used on the input path. Real NSMenu submenus supply their normal tracking
and real NSMenuItems retain actions and validation. Accessibility children
expose menu labels, state and an open action. Native application shortcuts
continue through the original main menu.

`appleMenu: true` (default JSON) includes AppKit's native Apple-menu item.
Live Finder exposed 22 real system entries without changing its app menu.
Prohibited background test processes have an empty Apple model; the test checks
identity and model preservation there, and actual contents in the live app.

Tracked views/windows survive nested menu loops; teardown waits for tracking
to end. AXPress is asynchronous and cancellable; observers detach immediately.
A shared selector-keyed retire slot handles three builds. Updates are coalesced
into one model shared by all displays. AX elements keep identity by menu item
across inserts/removals. Popup padding follows the native menu setting.

```bash
make test-menubar-bar
make test-menubar-events
make test-menubar-titles test-menubar-layers
make test-menubar-titles-native test-inject
./mak4 menubar-preview on Finder
# Activate Finder, open menus, edit the JSON and apply again.
./mak4 menubar-preview off Finder
```

The preview tests cover real submenu tracking/cancellation, original target
actions, disabled entries, Unicode titles, mainMenu replacement, 1x/2x pixels,
cache reuse, geometry, invalid configuration and removal. Native Finder
on/status/off also passed. T3 was kept running throughout. Preview is left off
after verification; the previously enabled Oxygen background remains enabled.

## Remaining replacement work and acceptance gates

1. Trace the decompiled visibility/inset/bounds/reservation functions and
   AppKit's public `+[NSMenu setMenuBarVisible:]` path. Validate each private
   signature against disassembly/register usage and a disposable process.
   Then test reversible native-bar suppression and reservation independently
   of artwork. Do not equate alpha zero with removed hit targets/reservation.
2. Extend the tested Apple model, root hover/arrow navigation and AXPress/Cancel
   to nested custom menu views, RTL bars and real VoiceOver use. Public popups
   alone were insufficient; scoped native hooks now provide root navigation.
3. Handle clock, system status items and third-party status items, including
   owner changes, dynamic widths, correct click/popup anchors and Cmd-drag
   rearrangement. Native status windows have separate owners and geometry.
4. Verify display hotplug, multiple scales, Spaces, fullscreen, app switching,
   dynamic menu ownership and sandboxed apps. Check reservation against
   maximized windows and Dock/reveal behavior at each configured edge.
5. Benchmark complete input/display paths and total CPU/GPU/memory/wakeups
   against stock with research tools stopped. Gate promotion on no regression
   in menu-open and app-switch latency or idle resource use. The title-only
   microbenchmark cannot satisfy this requirement.
6. Once replacement behavior and performance pass, retire superseded hooks and
   redundant rendering/cache/controller work. Share models and decoded assets;
   keep all updates event-driven and avoid drawing native pixels underneath.

Do not suppress the usable native menu bar until restoration and menu/status
parity pass. Keep all future work on this branch; main's KDE cleanup is complete.
