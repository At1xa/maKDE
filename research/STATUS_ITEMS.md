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
   registering a named owner service; a host can retain that right for its
   session. Frames with and without the right use one C packet API.

   `mak4_status_publish_pixels_to` publishes through a supplied host capability
   and includes the owner's optional control receiver. It retains successful
   frames, suppresses unchanged frames and preserves the current frame after
   failed delivery. Each host/control session owns its frame cache; discard that
   cache when either endpoint changes so the new session receives a first frame.

   `make probe-status-capability AUTO_INSTALL=0` admits task-inserted host send
   rights and pixel-carried return capabilities on macOS 14.5 (23F79), with
   lookup and registration denied. It checks pixels, control payloads, dead
   endpoints, endpoint replacement and a fresh owner process.

   The status controller inserts a host-control send right into each target
   task before configuration. `status-transport.c` binds an unnamed owner
   receiver, authenticates the handshake, and receives the pixel capability in
   return. Layout, pointer and accessibility commands use that receiver. The
   first layout routes by authenticated owner PID before metadata names its
   runtime port, breaking the initial layout/publication dependency. A
   replacement handshake commits before the old endpoint is retired; failed
   handshakes preserve the existing session. The host rejects pixel return
   capabilities belonging to a different session or process lifetime. Host
   restart requests a controller rebind from published owner metadata, including
   owners without native status windows.

   Width, surface metadata and withdrawal messages share the authenticated
   owner-to-host stream. Bound owners' legacy publications are ignored, so an
   old notification cannot remove the replacement's current content. Failed
   queue delivery retains unpublished metadata and coalesces a delayed retry;
   a dead host permits legacy announcements to initiate rebinding.
   While the host capability is live, layout and input are accepted only through
   the owner receiver; queued legacy commands and notifications cannot change a
   replacement session's slots.

   A frame received before its metadata is rejected with an authenticated retry
   command. The owner invalidates that frame's publication cache and republishes
   metadata and width, so an enqueued but rejected frame cannot remain suppressed.
   A full owner control queue leaves host layouts uncommitted. One delayed retry
   per current endpoint requests fresh geometry; input actions are never replayed.
   Pixel-rejection commands deferred by that queue coalesce into an owner-wide
   frame invalidation. Endpoint replacement and host cancellation suppress
   delayed callbacks without retaining pointers to retired endpoint records.

   `make test-status-transport AUTO_INSTALL=0` exercises the production offer,
   layout/input payloads, failed handshake, same-owner endpoint replacement,
   queue pressure in both directions, deferred frame rejection and cleanup.
   It replaces both host receivers on the same service name, verifies that
   unchanged pixels cannot suppress a dead-host failure, and restarts the
   publisher in a fresh process. Each owner has occupied low port names.

   The fixture uses explicit lookup/registration denial and a deny-default
   profile permitting file access. Both refuse owner registration and host
   lookup. Graphics initialize before sandboxing; these checks admit capability
   transport rather than post-sandbox Cocoa rendering.

   `make test-status-transport-app AUTO_INSTALL=0` loads the actual AppKit
   runtime after named lookup and registration are denied. An unbound item keeps
   native construction. After binding, both an existing button and a newly
   windowless button publish nonempty cell pixels, receive pointer input and
   invoke their original target/action exactly once per accepted action.
   Disabled controls reject pointer and accessibility activation; right-click
   masks reject left clicks. Accessibility activation and menu opening with
   cancellation use the capability without invoking an extra button action.
   Activation supplies a scoped mouse-down current event and restores the
   prior event afterward, preserving native actions that inspect currentEvent.
   The new item allocates no source window and both original buttons restore
   natively. Queued legacy
   layouts are refused while the capability is live. Graphics connections warm
   before sandboxing; the runtime performs the tested drawing afterward.

   A missing named receiver also keeps native construction enabled; receiver
   availability is checked again on later configuration. Installed host-only
   replacement preserves owner records and restores all seven tray slots,
   including the third-party raster, without rejected pixels on macOS 14.5
   (23F79). Installed sound accessibility activation opens one owner popup;
   Escape dismisses it and the previous application regains focus. Broader
   application interaction acceptance remains required.
   Hosted items remain the fallback when the capability handshake fails.
2. [ ] **Status model-window retirement.** Remove pre-existing native model
   windows and cover subclass initialization, window readers, replication,
   assignment, visibility, wake/recreation and restoration. Make discovery and
   inventory independent of native layer-25 windows and registration events.
   Preserve stable logical identity, saved order, visibility preferences and
   actions. Failed restoration must preserve working state for retry; partial
   attachment must roll back. Keep native window IDs distinct from logical
   item identities.

   Covered base buttons, including KVO subclasses of the base item, release
   their pre-existing native model windows. The sandboxed AppKit fixture checks
   deallocation, removal of the old WindowServer ID, opaque logical identity,
   pixels, actions and restoration of the original button in a new native
   window. Inherited subclass constructors also create no native window;
   runtime tests cover their pixels, actions and restoration. Subclasses with
   declared initializers retain native construction until their window reads
   are replaced. Remaining window readers and uncovered owners still require
   retirement.

   Existing owned views declaring `mak4WindowlessTrayView` also release their
   native model windows. A custom-initializer subclass fixture checks actual
   deallocation, view identity and self-size constraint restoration; the raster
   fixture checks pixels, input, menu presentation and retry behavior with an
   opaque item identity. Non-opted-in custom owners retain their existing path.

   `_approximatedWindowFrame` reads the host's current slot for lifecycle-owned
   items rather than deriving a zero-size screen-edge frame from a nil native
   window. Base and inherited-subclass runtime fixtures verify the accepted
   layout reaches that getter. Other native-window readers remain uncovered.
   The native `screen` reader also uses the published slot for these items;
   unplaced items return nil and other items retain native behavior.

   Restoration rollback covers allocation failure and an exception after
   multiple native attachments. The fixture checks that no temporary window
   or registration survives, both original buttons return to their windowless
   roots, length changes still work and native restoration can be retried.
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

Use the numbered [remaining optimization work](../PANEL_CHECKLIST.md#optimization).
Take straightforward reductions first; do not benchmark every change or gate
useful reductions on significant measured uplift.

### Validation requirements

Admit new private contracts with exact-build REA and a minimal own-process/live
probe before implementation. KDE geometry must come from the installed Plasma
6.8.2 sources under research/local/plasma-6.8.2; acquire missing sources there.
Never call CG/SLS client display APIs from WindowServer.

Before changing live state, run `pgrep -fl 'panel-items panel'`. Clear inherited
MAK4_PEAK, MAK4_MENU_CONFIG, MAK4_MENUBAR_RC, MAK4_ICONS_RC and MAK4_NO_RELAUNCH
for tests. For each runtime change run focused behavioral regressions,
`make test AUTO_INSTALL=0`, `make install`, installed `mak4 panel off/on`, and
`/opt/homebrew/libexec/mak4/build/panel-items status`; preserve user
windows/settings and restore test state. Use local validation, not GitHub Actions.

Cover failure followed by recovery, partial success, reentrancy, cancellation,
repeated calls, removal, restart, PID reuse and runtime replacement. Preserve
working state until replacement succeeds, keep dirty state separate from
scheduling state and give every resource one cleanup owner. See
[runtime failure contracts](RUNTIME_FAILURES.md).

## SEE ALSO

[Panel checklist](../PANEL_CHECKLIST.md), [architecture](NOTES.md),
[tray](TRAY.md), [native ownership](MENU_BAR_RETIREMENT.md),
[Space lifecycle](NATIVE_BAR_SPACES.md), [native analysis](REA.md).
