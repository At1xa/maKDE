# Menu-bar replacement and reverse-engineering handoff

Work lives on `menubar-replacement`. Main already has the KDE cleanup in
`bf416d3`; the title renderer and event-driven background are in `996ac65`.
The configurable menu surface and reverse-engineering workflow are committed
in `3f89c6a`. The subsequent status-surface implementation is on the same branch.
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
bridges have unresolved inferred signatures (for example the event argument
was inferred as a bool); do not call them from that inferred C prototype.
`reverse symbols` searches a matching imported project without modifying it,
exporting addresses, symbol kinds and names before choosing decompilation queries.
The wrapper rejects explicit analysis-timeout reports even if headless exits zero.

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
