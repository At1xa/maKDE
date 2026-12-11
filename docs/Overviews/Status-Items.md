Remaining status-item retirement stages and verification gates.

**mak4** hosts system tray icons in the Plasma panel while retiring Apple's
native status windows one owner class at a time.
Retire native production and lifecycle while keeping WindowServer and system
services running.
Transparency, off-screen placement, empty windows and covering output do not
count as retirement.

### Stages

Unfinished work follows implementation order.

### Transport and capability handoff

1. [ ] **Sandboxed pixel and control transport.** Establish direct capability
   transport for pixels, layout, input and control.
   Keep hosted items working until windowless replacement covers restart and
   recovery.

   `mak4_status_publish_pixels_to` publishes through a supplied host capability
   and carries the owner's optional control send right without named
   registration.
   The publisher caches successful frames, suppresses unchanged frames,
   preserves the current frame on failure and discards caches when endpoints
   change.

   The status controller inserts a host-control send right into each target
   task before configuration.
   `status-transport.c` binds an unnamed owner receiver, authenticates the
   handshake and receives the pixel capability.
   First layout routes by authenticated owner PID before metadata names the
   runtime port; replacement handshakes commit before retiring old endpoints.
   Host restart rebinds from published owner metadata, including windowless
   owners.

   Run **make test-status-transport-app AUTO_INSTALL=0** to test task-inserted
   rights, pixel-carried return capabilities, dead endpoints and fresh owners
   without named registration.

### Owner stream and transport verification

Width, surface metadata and withdrawal messages share the authenticated
owner-to-host stream; legacy publications from bound owners are ignored.
Failed queue delivery retains unpublished metadata and coalesces a delayed
retry, while a dead host allows legacy announcements to trigger rebinding.

A frame arriving before metadata triggers an authenticated retry command that
invalidates the owner's publication cache and republishes metadata and width.
A full owner control queue leaves host layouts uncommitted and schedules one
delayed retry per endpoint; input actions are never replayed.
Deferred pixel rejections coalesce into an owner-wide invalidation.

- **make test-suite AUTO_INSTALL=0**: Runs `tests/status-transport.c` for sandboxed transport checks.
  The test suite verifies authenticated layout, input, handshakes, endpoint replacement, queue pressure and rejected frames.
- **make test-status-transport-app AUTO_INSTALL=0**: Loads the AppKit runtime
  after sandboxing; checks windowless pixel publication, actions, event masks,
  accessibility, menu cancellation and native restoration.

An absent receiver preserves native construction; hosted items remain the
fallback when capability handshakes fail.
Installed host replacement preserves records and seven tray slots, and Sound
accessibility opens one popup.

### Model-window and third-party retirement

2. [ ] **Status model-window retirement.** Remove pre-existing native model
   windows and decouple discovery from layer-25 windows.
   Preserve logical identity, saved order, visibility preferences and actions.
   Failed restoration must preserve working state for retry; partial attachment
   must roll back.

   Covered base buttons (including KVO subclasses), inherited subclass
   constructors and views declaring `mak4WindowlessTrayView` release their
   native model windows.
   Subclasses with declared initializers retain native construction until their
   window reads are replaced.
   `_approximatedWindowFrame` and `screen` read the host's current slot for
   lifecycle-owned items.
   Restoration rollback covers allocation failure and exceptions after multiple
   native attachments.

3. [ ] **Remaining third-party content.** Cover SwiftUI and NSHostingView
   content with windowless rendering, input and lifecycle.
   Keep custom views, actions, event masks, menus and popovers working.

### Containment, state and menu anchors

4. [ ] **Tray containment geometry.** Port Plasma 6.8.2 panel containment
   `getMargins`, margin-area selection and `CanFillArea` before changing tray
   thickness.
   See [tray geometry](Tray.md#kde-geometry).
5. [ ] **Owner messages and system-state work.** Separate content, cell size,
   popup anchors and visibility so panel movement skips unnecessary owner
   layout.
   Consolidate Wi-Fi, Bluetooth and expander state in the panel where admitted.
6. [ ] **Global Menu model and anchor windows.** Answer frame, conversion and
   popup queries from host slots and retire native model and anchor windows.

### Interim paths and acceptance

7. [ ] **Interim paths and C migration.** Delete hosted windows and obsolete
   layout protocols once all owners are covered, keeping native Mission Control
   fade transactions.
   Move touched logic from `src/menubar/status.c`, `src/panel/panel-host.c`
   and `src/icons.c` into C modules with plain headers.
   Eliminate the separate overview blur producer through
   [overview work](../../todo/overview.md).
8. [ ] **Compatibility acceptance.** Complete drag reordering, drag removal,
   custom accessibility, keyboard traversal and VoiceOver acceptance after
   producer retirement and performance work.
9. [ ] **Integrated retirement and restoration acceptance.** Verify owner
   lifetimes, PID reuse, runtime replacement, Space and display changes and
   fullscreen reveal live.
   Confirm Mission Control, popups and installed off and on transitions.

### Validation requirements

Admit new private contracts with exact-build analysis (Ghidra and `ipsw`) and a minimal probe first.
KDE geometry must come from `$MAK4_RESEARCH/local/plasma-6.8.2`.
Never call CG or SLS client display APIs from WindowServer.

Before live changes, run `pgrep -fl 'panel-items panel'` and clear inherited
`MAK4_PEAK`, `MAK4_MENU_CONFIG`, `MAK4_MENUBAR_RC`, `MAK4_ICONS_RC` and
`MAK4_NO_RELAUNCH`.
For each runtime change run focused regressions, `make test AUTO_INSTALL=0`,
`make install`, installed `mak4 -p 0` and `mak4 -p 1`, and
`/opt/homebrew/libexec/mak4/build/panel-items status`.
See [runtime failure contracts](Runtime-Failures.md).

## See Also

- [Getting Started](Getting-Started.md)
- [Panel checklist](../../todo/README.md)
- [architecture](Implementation.md)
- [native ownership](Menu-Ownership.md)
- [Space lifecycle](Spaces.md)
- [native analysis](Research.md)
