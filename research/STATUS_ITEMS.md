# MAK4-STATUS-ITEMS(7)

## NAME

mak4-status-items - remaining status-item retirement work

## DESCRIPTION

Complete panel ownership of composition, rendering, layout, animation, input
routing and accessibility while preserving existing features, app actions,
settings and native restoration. Retire native production and lifecycle;
transparency, off-screen placement, empty windows and covering output do not
establish retirement. Keep WindowServer and general system services running.

Required app-specific actions and protected system-state boundaries remain until
an equivalent implementation preserves behavior and access rights. Do not move
arbitrary app code into the panel or add features during this migration.

### Stages

Only unfinished work is listed, in implementation order.

1. [ ] **Sandboxed pixel and control transport.** Establish direct capability
   transport for pixels, layout, input and control. Pixel-service access alone
   is insufficient: the owner needs a working return path. Admit the smallest
   own-process sandbox fixture first. Keep each hosted item working until its
   windowless replacement can publish and receive required layout/input. Cover
   publisher restart, failed delivery and later recovery.

   A windowless owner retains its app actions and must receive layout and input.
   Pixel messages can carry a send right to its control receiver without
   registering a named owner service. A host can retain the right for its
   session, so subsequent pixel frames need not resend it. Frames with and
   without the right use one C packet API; current production owners still
   require migration to this control path.

   `make probe-status-capability AUTO_INSTALL=0` admits task-inserted host send
   rights and pixel-carried return capabilities on macOS 14.5 (23F79), with
   lookup and registration denied. It checks pixels, control payloads, dead
   endpoints, endpoint replacement and a fresh owner process. The fixture
   acquires its enrollment endpoint and initializes graphics before restriction;
   it supplies the task right that the injector would already hold. Production
   injector/host wiring, real layout/input commands and additional sandbox
   profiles remain unimplemented. Hosted items remain required.
2. [ ] **Status model-window retirement.** Remove pre-existing native model
   windows and cover subclass initialization, window readers, replication,
   assignment, visibility, wake/recreation and restoration. Make discovery and
   inventory independent of native layer-25 windows and registration events.
   Preserve stable logical identity, saved order, visibility preferences and
   actions. Failed restoration must preserve working state for retry; partial
   attachment must roll back. Keep native window IDs distinct from logical
   item identities.
3. [ ] **Remaining third-party content.** Cover SwiftUI/NSHostingView-dependent
   content with equivalent windowless rendering, input and lifecycle. Preserve
   custom views, target/action, event masks, disabled state, menu tracking,
   popovers and cancellation. Retain the hosted fallback until replacement
   succeeds.
4. [ ] **Tray containment geometry.** Port Plasma 6.8.2 panel containment
   getMargins, margin-area selection and CanFillArea handling before changing
   tray thickness. Resolve fixed margins from the selected panel SVG, bounded
   by spacingAtMinSize where applicable. Preserve whole-device-pixel alignment,
   input offsets and popup anchoring. Source and rounding contracts are in
   [tray geometry](TRAY.md#kde-geometry).
5. [ ] **Owner messages and system-state work.** Remove redundant rendering,
   metadata publication, subscriptions and queries from owners. Separate content,
   cell size, popup anchors and visibility so panel movement cannot trigger
   unnecessary owner layout or rendering. Consolidate Wi-Fi, Bluetooth and
   expander state in the panel where access and equivalent behavior are admitted.
   Keep necessary app actions and protected service boundaries. Preserve event
   semantics, burst coalescing, restart and failed-read recovery.
6. [ ] **Global Menu model and anchor windows.** Serve frame, conversion and
   popup queries from host slots without native model/anchor windows or another
   compositor producer. Remove redundant layout IPC while retaining native menu
   models, tracking, actions, cancellation and popup behavior.
7. [ ] **Interim paths and C migration.** After all required owners are covered,
   delete hosted input/source windows, layer-context publication, distributed
   layout notifications and source geometry protocols. Remove hosted-source
   Mission Control membership once all tray pixels belong to the panel
   composition; preserve the native fade transaction. Eliminate the separate
   overview blur producer through the [panel work](../PANEL_CHECKLIST.md#kwin-blur).
   Move touched logic from status.mm, panel-host.mm, remote-view.hpp and icons.cpp
   into C modules with plain headers, using Objective-C where Cocoa requires it.
8. [ ] **Compatibility acceptance.** Complete drag reordering with saved
   positions, drag removal, richer custom accessibility, explicit keyboard
   traversal and VoiceOver acceptance. Preserve existing preferences, labels,
   disabled actions, stale-request rejection and asynchronous delivery behavior.
   Schedule this compatibility work after producer retirement and performance
   work; do not add unrelated features.
9. [ ] **Integrated retirement and restoration acceptance.** Verify owner
   launch/restart/removal, PID reuse, runtime replacement, display/Space changes,
   fullscreen reveal, Mission Control, popup placement and installed off/on.
   Confirm no native producer recreation and exact restoration of settings,
   ordering, visibility and actions. Verify visual fidelity and accessibility
   live; fixtures alone do not establish acceptance. Compare equivalent installed
   configurations when evaluating the complete performance result.

### Hot-path worklist

Use the numbered [remaining optimization work](../PANEL_CHECKLIST.md#optimization)
for metrics, retained state, window snapshots, raster artwork, WindowServer
roots/hooks, status rendering, runtime orchestration, blur and independent
fullscreen reveal notifications. Take straightforward reductions first; do not
benchmark every change or gate useful reductions on significant measured uplift.

### Validation requirements

Admit new private contracts with exact-build REA and a minimal own-process/live
probe before implementation. KDE geometry must come from the installed Plasma
6.8.2 sources under research/local/plasma-6.8.2; acquire missing sources there.
Never call CG/SLS client display APIs from WindowServer.

Before changing live state, run `pgrep -fl 'panel-items panel'`. Clear inherited
MMAK4_PEAK, MAK4_MENU_CONFIG, MAK4_MENUBAR_RC, MAK4_ICONS_RC and MAK4_NO_RELAUNCH
for tests. Each runtime change requires focused behavioral regressions,
`make test AUTO_INSTALL=0`, `make install`, installed `mak4 panel off/on`,
`/opt/homebrew/libexec/mak4/build/panel-items status`, a separate adversarial diff
review and a focused commit. Preserve user windows/settings and restore test
state. Use local validation, not GitHub Actions.

Cover failure followed by recovery, partial success, reentrancy, cancellation,
repeated calls, removal, restart, PID reuse and runtime replacement. Preserve
working state until replacement succeeds, keep dirty state separate from
scheduling state and give every resource one cleanup owner. See
[runtime failure contracts](RUNTIME_FAILURES.md).

## SEE ALSO

[Panel checklist](../PANEL_CHECKLIST.md), [architecture](NOTES.md),
[tray](TRAY.md), [native ownership](MENU_BAR_RETIREMENT.md),
[Space lifecycle](NATIVE_BAR_SPACES.md), [native analysis](REA.md).
