Remaining status-item retirement stages and verification gates.

**mak4** hosts system tray icons in the Plasma panel while retiring Apple's
native status windows one owner class at a time.
Each stage moves more items onto direct capability transport while keeping app
menus, popovers and native restoration working.

Retire native production and lifecycle while keeping WindowServer and system
services running.
Transparency, off-screen placement, empty windows and covering output do not
establish retirement.
Keep required app actions and protected system-state boundaries until an
equivalent replacement preserves behavior and access rights.

### Stages

Unfinished work follows implementation order.

### Transport and capability handoff

1. [ ] **Sandboxed pixel and control transport.** Establish direct capability
   transport for pixels, layout, input and control. Pixel-service access alone
   is insufficient: the owner needs a working return path. Admit the smallest
   own-process sandbox fixture first.

   Keep each hosted item working until a
   windowless replacement can publish and receive required layout and input. Cover
   publisher restart, failed delivery and later recovery.

   A windowless owner retains its app actions and must receive layout and input.
   Pixel messages carry the owner's control send right without named
   registration. The host retains that right for the session. Frames with and without the right use one C packet API.

   `mak4_status_publish_pixels_to` publishes through a supplied host capability
   and includes the owner's optional control receiver. The publisher retains successful
   frames, suppresses unchanged frames and preserves the current frame after
   failed delivery. Each host and control session owns its frame cache; discard that
   cache when either endpoint changes so the new session receives a first frame.

   `make probe-status-capability AUTO_INSTALL=0` admits task-inserted host send
   rights and pixel-carried return capabilities, with
   lookup and registration denied. The probe checks pixels, control payloads, dead
   endpoints, endpoint replacement and a fresh owner process.

   The status controller inserts a host-control send right into each target
   task before configuration. `status-transport.c` binds an unnamed owner
   receiver, authenticates the handshake, and receives the pixel capability in
   return. Layout, pointer and accessibility commands use that receiver. The
   first layout routes by authenticated owner PID before metadata names its
   runtime port, breaking the initial layout and publication dependency. A
   replacement handshake commits before the old endpoint is retired; failed
   handshakes preserve the existing session.

   The host rejects pixel return
   capabilities belonging to a different session or process lifetime. Host
   restart requests a controller rebind from published owner metadata, including
   owners without native status windows.

### Owner stream and transport verification

Width, surface metadata and withdrawal messages share the authenticated
owner-to-host stream. Bound owners' legacy publications are ignored, so an
old notification cannot remove the replacement's current content.

Failed queue delivery retains unpublished metadata and coalesces a delayed retry;
a dead host permits legacy announcements to initiate rebinding.
A live capability admits layout and input only through the owner receiver.
Queued legacy commands cannot change replacement slots.

A frame received before its metadata is rejected with an authenticated retry
command. The owner invalidates that frame's publication cache and republishes
metadata and width, so an enqueued but rejected frame cannot remain suppressed.
A full owner control queue leaves host layouts uncommitted. One delayed retry
per current endpoint requests fresh geometry; input actions are never replayed.

Pixel-rejection commands deferred by that queue coalesce into an owner-wide
frame invalidation. Endpoint replacement and host cancellation suppress
delayed callbacks without retaining pointers to retired endpoint records.

`make test-status-transport AUTO_INSTALL=0` covers authenticated layout and
input, failed handshakes, endpoint and publisher replacement, queue pressure,
rejected frames and cleanup. Both sandbox profiles deny named lookup and
registration; graphics initialize before sandboxing.

`make test-status-transport-app AUTO_INSTALL=0` loads the AppKit runtime
after sandboxing. Existing and newly windowless buttons publish cell pixels
and retain actions, event masks, accessibility and menu cancellation.
Activation restores the prior currentEvent; off restores both native buttons.
Queued legacy layouts cannot alter a bound session.

An absent receiver preserves native construction; later configuration checks
availability again. Installed host replacement preserves records and seven
tray slots. Sound accessibility opens one popup; Escape restores focus.
Broader live interaction acceptance remains required. Hosted items remain
the fallback when the capability handshake fails.

### Model-window and third-party retirement

2. [ ] **Status model-window retirement.** Remove pre-existing native model
   windows and cover subclass initialization, window readers, replication,
   assignment, visibility, wake and recreation and restoration. Make discovery and
   inventory independent of native layer-25 windows and registration events.
   Preserve stable logical identity, saved order, visibility preferences and
   actions.

   Failed restoration must preserve working state for retry; partial
   attachment must roll back. Keep native window IDs distinct from logical
   item identities.

   Covered base buttons, including KVO subclasses of the base item, release
   their pre-existing native model windows. The AppKit fixture checks deallocation, retired WindowServer IDs,
   logical identities, pixels, actions and native button restoration. Inherited subclass constructors also create no native window;
   runtime tests cover their pixels, actions and restoration. Subclasses with
   declared initializers retain native construction until their window reads
   are replaced. Remaining window readers and uncovered owners still require
   retirement.

   Existing owned views declaring `mak4WindowlessTrayView` also release their
   native model windows. A subclass fixture checks deallocation, view identity and constraints.
   The raster fixture checks pixels, input, menus, retries and logical identity. Non-opted-in custom owners retain their existing path.

   `_approximatedWindowFrame` reads the host's current slot for lifecycle-owned
   items rather than deriving a zero-size screen-edge frame from a nil native
   window. Base and inherited-subclass runtime fixtures verify the accepted
   layout reaches that getter. Other native-window readers remain uncovered.
   The native `screen` reader also uses the published slot for these items;
   unplaced items return nil and other items retain native behavior.

   Restoration rollback covers allocation failure and an exception after
   multiple native attachments. The fixture rejects surviving temporary windows and registrations.
   Both buttons return to windowless roots; length changes and restoration retries work.
3. [ ] **Remaining third-party content.** Cover SwiftUI/NSHostingView-dependent
   content with equivalent windowless rendering, input and lifecycle. Preserve
   custom views, target and action, event masks, disabled state, menu tracking,
   popovers and cancellation. Retain the hosted fallback until replacement
   succeeds.

### Containment, state and menu anchors

4. [ ] **Tray containment geometry.** Port Plasma 6.8.2 panel containment
   getMargins, margin-area selection and CanFillArea handling before changing
   tray thickness. Resolve fixed margins from the selected panel SVG, bounded
   by spacingAtMinSize where applicable. Preserve whole-device-pixel alignment,
   input offsets and popup anchoring. Source and rounding contracts are in
   [tray geometry](Tray#kde-geometry).
5. [ ] **Owner messages and system-state work.** Remove redundant rendering,
   metadata publication, subscriptions and queries from owners. Separate content,
   cell size, popup anchors and visibility so panel movement cannot trigger
   unnecessary owner layout or rendering. Consolidate Wi-Fi, Bluetooth and
   expander state in the panel where access and equivalent behavior are admitted.

   Keep necessary app actions and protected service boundaries. Preserve event
   semantics, burst coalescing, restart and failed-read recovery.
6. [ ] **Global Menu model and anchor windows.** Answer frame, conversion and
   popup queries from host slots. Retire native model and anchor windows
   without creating another compositor producer. Remove redundant layout IPC while retaining native menu
   models, tracking, actions, cancellation and popup behavior.

### Interim paths and acceptance

7. [ ] **Interim paths and C migration.** Cover required owners, then delete hosted windows and obsolete layout protocols.
   Obsolete protocols include layer-context publication, distributed layout
   notifications and source geometry protocols. Remove hosted-source
   Mission Control membership once all tray pixels belong to the panel
   composition; preserve the native fade transaction.

   Eliminate the separate
   overview blur producer through the [overview work](../../todo/overview.md).
   Move touched logic from status.c, panel-host.m, remote-view.m and retired icons.c
   into C modules with plain headers, using Objective-C where Cocoa requires that language.
8. [ ] **Compatibility acceptance.** Complete drag reordering with saved
   positions, drag removal, richer custom accessibility, explicit keyboard
   traversal and VoiceOver acceptance. Preserve existing preferences, labels,
   disabled actions, stale-request rejection and asynchronous delivery behavior.
   Schedule this compatibility work after producer retirement and performance
   work; do not add unrelated features.
9. [ ] **Integrated retirement and restoration acceptance.** Check owner lifetimes, PID reuse and runtime replacement.
   Cover display and Space changes, fullscreen reveal, Mission Control,
   popup placement and installed off and on.

   Confirm no native producer recreation and exact restoration of settings,
   ordering, visibility and actions. Verify visual fidelity and accessibility
   live; fixtures alone do not establish acceptance. Compare equivalent installed
   configurations when evaluating the complete performance result.

### Validation requirements

Admit new private contracts with exact-build REA and a minimal own-process or live
probe before implementation. KDE geometry must come from the installed Plasma
6.8.2 sources under `$MAK4_RESEARCH/local/plasma-6.8.2`; acquire missing sources there.
Never call CG/SLS client display APIs from WindowServer.

Before changing live state, run `pgrep -fl 'panel-items panel'`. Clear inherited
MAK4_PEAK, MAK4_MENU_CONFIG, MAK4_MENUBAR_RC, MAK4_ICONS_RC and MAK4_NO_RELAUNCH
for tests. For each runtime change run focused behavioral regressions,
`make test AUTO_INSTALL=0`, `make install`, installed `mak4 -p 0/1`, and
`/opt/homebrew/libexec/mak4/build/panel-items status`; preserve user
windows and settings and restore test state. Use local validation.

Cover failure followed by recovery, partial success, reentrancy, cancellation,
repeated calls, removal, restart, PID reuse and runtime replacement. Preserve
working state until replacement succeeds, keep dirty state separate from
scheduling state and give every resource one cleanup owner. See
[runtime failure contracts](Runtime-Failures).

## See Also

- [Getting Started](Getting-Started)
- [Panel checklist](../../todo/README.md)
- [architecture](Implementation)
- [native ownership](Menu-Ownership)
- [Space lifecycle](Spaces)
- [native analysis](Research)
