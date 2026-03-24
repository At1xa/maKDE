# Current project handoff

## Checkout and requirements

Workspace: `/Users/a1/Documents/Source/downloaded/mak4`; branch:
`menubar-replacement`. Tested platform: macOS 14.5, Apple silicon. Preserve the
working tree and inspect `git status` and recent commits before editing. Keep T3
running. Work is local; no PR exists.

The existing injected Dock and menu bar are the accepted visual reference.
Replacement surfaces use KDE 6 Oxygen artwork and Plasma rules, without new
visual designs. Default: attached thin top panel, one desktop-facing separator.
Configurable thickness must support Dock applications/items, excluding Trash.
Thickness does not imply more borders. Floating is an optional later integrated
mode. Widgets and the Apple-logo menu are excluded. Native-or-better latency and
total resource use remain acceptance gates. Full replacement must disable native
Dock/menu UI creation, rendering and updates, rather than hiding surfaces. Required
system interfaces must continue to work; native shutdown is not implemented.

## Current implementation

- `surface-config.hpp`: shared validation and conversion of Plasma panel options
  (`location`, `thickness`, length/alignment/offset, `floating`) to display geometry.
- `panel-geometry.hpp`: Plasma 6.4.6 geometry, screen-contact borders, applet insets
  and shadow quads. Reference checkouts: ignored `research/local/kde/`.
- `panel-image.cpp`: bounded immutable image/mask/artwork caches over the shared
  Dock FrameSvg port. Exported assets include translucent and solid Oxygen frames,
  fixed margins and shadow tiles. Exact whole-frame KSvg/compositor equivalence
  against a real Plasma session remains unproven.
- `panel-background.hpp`: native-height attached status previews reuse the native/
  injected background. Thick/detached status previews have one click-through
  background per display below the native menu window, only where native slots
  are visible. Complete app-menu previews retain their own background.
  Default owner: `com.apple.controlcenter`.
  Oxygen shadows, masked backdrop filters and cached frame layers are composed
  once. Gaussian blur approximates the measured KWin dual-Kawase spread; it is
  not a demonstrated pixel-identical KWin compositor.
- Adaptive opacity follows `Panel.qml`'s state targets and 200 ms OutCubic curve.
  Translucent artwork remains visible during the fade, disappears at full opacity,
  and returns immediately when fading back. Core Animation handles endpoint
  visibility without completion timers. Unchanged targets keep the current fade.
- Coverage uses one WindowServer snapshot per adaptive update across displays.
  Fixed-opacity modes and pinned `panelCovered` skip the scan. Ordinary layer-0
  windows count even when owned by the background process. App/Space/display
  notifications trigger updates; standalone window movement/resizing and Plasma's
  10 ms touching-window debounce are not yet implemented.
- `bar.mm`: original NSMenu models/actions/submenus, cached CoreText titles,
  event-driven mutations, mouse/arrow root switching and tested AX press/cancel.
  Global Menu item margins follow the cited KDE delegate metrics. The Apple menu
  is absent. Disabled menu titles do not alter the clock's drawing alpha.
- `clock.hpp` and `bar.mm`: KDE Digital Clock compact layout, locale time/date,
  cached lines and one timer to the next minute. The clock is currently drawn by
  each app-menu preview. Shared clock/status allocation, native clock substitution,
  clock interaction/accessibility and locale/time-zone/wake events remain pending.
- `status.mm`: intact native content-tree hosting; native actions/custom views,
  coalesced layout, adoption inside instrumented owners, fitting native slots and
  exact restoration. Narrow layouts use local packing, reported as `packedGroups`.
  Native slot visibility controls host visibility, including fullscreen auto-hide;
  top hosts follow reveal displacement and use each display’s resolved height.
  Cross-owner compressed layout is not implemented. Cmd-drag uses native tracking
  only within the real native bar's vertical span.
- Removed status-item identity is stored weakly on native windows across runtime
  builds. Retained removed items stay removed; a new item can reuse a window.
- `icons.cpp`: hosted system items reuse the existing Oxygen artwork/live state
  trackers. Third-party status trees remain native. Privacy indicators stay native.
- Control Center placement wraps a validated public window setter on its native
  module class. Native dimensions/shadows and restore anchors are preserved.
  This is native hosting, not a complete independent Control Center recreation.
- Wi-Fi events coalesce fresh reads and reject stale sessions/interfaces. Typed
  native hooks forward original arguments. RF-to-icon latency is unmeasured.
- `title-controller.mm`: content-addressed artwork copied into the owner's scoped
  sandbox-readable runtime directory. Loaded commands reuse a main-loop CFMessagePort;
  drawing/input do not use command IPC. Initial load still uses the native injector.

The live desktop uses the injected Oxygen Dock and native bar; replacement
previews are off. WindowServer PID 162 runs
`runtime-907101c5b0cb47f6.dylib`. Native layer rebuilds repair removed/reordered
Oxygen children and rebind replacement backdrops, preserving cached artwork,
foreground ordering and restoration. No WindowServer restart is required.
Native File-menu mouse clicks and Escape dismissal pass in the existing
fullscreen LibreWolf session. Complete app-menu-preview fullscreen visibility
and full-width input ownership remain pending; keep that preview opt-in.

## Independent Dock integration

`src/panel/dock-items.hpp` / `.mm` provide the task model without injection or
native tile pointers. `./mak4 panel-items list|watch|open ITEM_ID` uses real Dock
preferences and public Workspace/LaunchServices interfaces. Tests cover ordering,
recents, identity, multiple processes, event coalescing, restoration of observer
lifecycle and unchanged-snapshot suppression. Native URL fields and all four folder
stack settings are covered by REA-derived fixtures. Existing-app activation
preserves fullscreen. A three-second idle watch emitted no extra updates. Raw logs:
`research/local/panel-combo/`. The reusable task applet is implemented in
`src/panel/task-applet.mm`; shared
allocation and live combined-panel placement remain pending. `./mak4 panel-items
render OUTPUT [HEIGHT]` renders the live model offscreen over Oxygen artwork.
No experimental desktop surface is enabled by that command.

[Dock services](dock-services.json) inventories the native launch agent’s Mach
services and REA’s badge/custom-icon/progress/transaction findings. App updates
include XPC messages, not only application lifecycle changes. Endpoint registration,
sender validation, native Dock menus, drag/drop, minimized windows, stacks and
Dock-owned system service compatibility remain pending. Native services are intact.

## Task applet verification

`research/local/task-applet/` contains the full test/build logs, offscreen 24/48 pt
PNGs, and the completed `rea-actions/` session (four native action entries).
Component checks cover directional fallback, all task-frame states at 1x/2x,
cache reuse, hover restoration, primary/AX activation, stable identity after
reordering, stale removed buttons, thin/thick geometry and shared model lifecycle.
Multiple display views share model reads, immutable snapshots and decoded artwork.
Task applet tests/renders use offscreen windows; no task surface remains running.
The 23 component checks and full `make test` suite pass.
Current evidence: [task-applet.json](task-applet.json).

The native view uses actual Oxygen `widgets/tasks.svg` through QtSvg-exported
pieces; runtime code has no Qt dependency. The unmasked FrameSvg path preserves
fractional task borders and KSvg composition order. The masked injected panel
path and `Assets` structure layout are preserved. Real Plasma pixel/compositor
comparison, KIconEffect hover processing, task menus, drag/drop, minimized-window
semantics and native message/service receivers remain gates.

## Configuration and verification

`config/menubar.json`: attached top, thickness 24, fill, centred, floating false,
adaptive opacity, clock and custom status views enabled. `opacityMode` accepts
`adaptive`, `opaque`, `translucent`. `panelCovered` pins coverage for testing.
`backgroundOwner` chooses the single background owner. Legacy `edge/height/x/y/
width/panelStyle` keys are rejected. Fit/custom use their longest allowed length
until content length is shared across owners.

```bash
make test        # fast component checks
make test-live   # serial foreground/native-owner checks; native bar must be visible
```

Current recovery evidence: [bar-visibility-compatibility.json](bar-visibility-compatibility.json).
Ignored logs under `research/local/bar-recovery/`:

- `all-tests.log`: `make test` and both replacement libraries pass.
- `status.log`: native window hide/show retains the item preference and host identity.
- `background2.log`: status background level, click-through behavior and native-strip reuse.
- `injected-layers.log`: removal/reordering, native backdrop replacement and restoration.
- `existing-fullscreen-result.json`: seven Control Center hosts follow native
  hidden → revealed → hidden slots; no duplicate background; physical File click
  and Escape pass in the user’s existing fullscreen LibreWolf session.
- `deploy.log`, `deployed-click.json`: updated injected runtime hot-applied;
  physical native File click and Escape pass afterward.
- `controlcenter-dispatch.json`, `appkit-visibility-symbols.log`: REA dispatch
  metadata and selective saved-project Ghidra visibility export.

Dock reservation static/getter evidence remains under
`research/local/continuation-pass/`; see `REA.md` and `dock-reservation.json`.

Earlier live Control Center coverage is recorded in
`controlcenter-compatibility-2026-10-17.json`: five active module types and inactive
Now Playing, three positions, restoration. It is not a new full `make test-live`
run at current source. Before fullscreen checks, inspect the current foreground
app and reuse it when already fullscreen. Do not launch another fullscreen fixture in that case.
Foreground suites need serial execution; multi-owner tests
need room in the native bar. The status fixture uses a disposable signed app and
restores focus/cursor. Background captures do not establish real Plasma fidelity.
Full replacement performance parity remains unproven; stop analysis/helpers
before measuring input latency, CPU/GPU/memory and wakeups.

## REA and helpers

See `REA.md` for pinned REA/Ghidra/Java/Node versions, commands and evidence.
REA runs static sessions with ephemeral projects; snapshots preserve results.
Persistent framework projects are separate in `research/local/projects/` and
selective `research/tools/reverse decompile` exports use read-only project access.
Apple binaries and raw pseudocode remain ignored.

Dock ownership evidence: `dock-items.json`. Reservation evidence:
`dock-reservation.json`. The Dock reservation integer is a reason field, confirmed against SkyLight's
reason/orientation exports; it is not a display identifier. The UUID-guarded
`build/dock-reservation-probe` validates the read-only getter's rectangle and
32-bit reason/orientation outputs with unchanged public visible frames. Setter
authorization, reservation semantics, multiple-screen ownership and restoration
remain unvalidated. No reservation/hiding mutation is implemented or exercised.

Claude CLI `--model opus` is currently quota-limited. OpenCode Big Pickle is used
for bounded read-only source review; verify its findings. Keep helper reports in
ignored `research/local/`. No helper may reset/stash the checkout or mutate the
live desktop without a specific bounded task. Preserve the user's OpenCode server.

Administrator access can share one authentication through the existing broker:

```bash
research/tools/admin-pass start
MAK4_ADMIN_PASS=1 ./mak4 menubar status
research/tools/admin-pass stop
```

Reuse an active broker for all allowed privileged commands during a pass. It
expires after one hour or ten idle minutes and stores no password. The current
bar update used that broker; no packages changed.

## Next work

1. Integrate the KDE clock with status layout and replace the native clock's visual
   slot, preserving native interaction/AX. Currently both surfaces can occupy the
   same right-hand region. Share allocation before extending bar contents.
2. Finish event-driven coverage for move/resize and source-derived floatingness
   geometry animation. Fixed floating geometry exists; transition math is tested,
   but geometry is not driven by `floatingnessTarget`.
3. Validate screen-reservation/hiding primitives from Dock and SkyLight evidence,
   then build reversible reservation/suppression. Native placeholders remain.
4. Add shared compressed layout/new-owner instrumentation and fit-content sizing.
5. Cover keyboard/AX module opening, right/Option-click, active media, live module
   movement/resize, physical dragging and restore during tracking.
6. Validate multi-display/DPR, hotplug, Spaces/fullscreen and real VoiceOver.
   Status host heights use each display’s resolved geometry; audit the remaining
   app-menu content metrics. Coordinate complete app-menu visibility/input with
   native reveal before enabling it as the live default. Do not add emoji or RTL
   fixtures (current user scope).
7. Allocate the implemented Oxygen task applet alongside menus/status/clock; add
   native message/service receivers and validate native UI shutdown. Then integrate
   optional floating placement,
   actual Plasma visual comparison and whole-system performance gates. Remove
   superseded paths only after their replacements pass those gates.
