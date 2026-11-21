native menu-Space ownership, publication, reveal and fade contracts

## SYNOPSIS

`make test-native-reveal AUTO_INSTALL=0`

`make probe-menu-companions AUTO_INSTALL=0`

`make test-remote-surface AUTO_INSTALL=0`

## DESCRIPTION

These contracts target SkyLight UUID `995bcbdd56563d16bfa10ab357c2a13e` and
AppKit UUID `61f710be91323cc2883d066365fba1ad`. Private calls require exact
image, selector and instruction admission.

### Native content and publication

Menu content sources are distinct from on-screen bar outputs.
`NSMenuBarDisplayWindow::_ensureReplicantWindows` (`0x184b6b204`) requests
display backing views. Its callback (`0x184b6b304`) creates up to four
`NSMenuBarReplicantWindow` variants: light and dark, active and inactive. These are
appearance variants, not desktop Spaces.

`NSMenuBarReplicantWindow::initWithView:` (`0x184b6ae08`) uses Managed
collection behaviour, prevents activation, sets window-manager type 4 and
excludes the source from the visible-window list.

The `NSCGSTransaction` callback at `0x184402330` publishes per-bar and global
settings through `SLSTransactionSetMenuBars`, then clears those settings.
The per-bar builder at `0x184a7c188` calls
`_replicantWindows:forHostingWindow:` (`0x184a7bf7c`) with four uninitialized
ID slots. The getter writes only existing replicants.
While titles are retired, `src/menubar/native-titles.c` initializes all four
slots to zero before forwarding to the native getter.
AppKit still generates per-bar metadata and global policy.

The companion replacement uses canonical Space reveal for placement and wake-ups,
so temporary rebuild arguments cannot leave a partially revealed panel.
**make test-panel-source-reveal** checks zero source IDs, policy preservation,
native restoration and fullscreen reveal, toolbar hold and hide.

SkyLight's encoder (`0x185f64c90`) emits command `0x60`; its decoder
(`0x185d5727c`) accepts source window IDs, reveal and geometry data.

### Server outputs and reveal

`rebuild_one_menu_bar` creates a native Menubar output attached to the
menu Space. `reposition_one_menu_bar` reads the output at Space `+0x60`,
companion height, maximum offset and native stationary policy. Fullscreen
managed Spaces resolve through their `+0x140` menu-space member. These are
server objects, not numeric client Space IDs. The admitted addresses and the
output decision are in the
[output production contract](menu-outputs.9.md#production).

`src/menubar/reveal-state.c` implements the native reveal arithmetic and is checked
bit-for-bit by `make test-native-reveal`; the admitted range and travel contract
are in [companion placement](menu-companions.9.md#inputs).
The test does not certify producer retirement or live transition behaviour.

Fullscreen companions belong to tile Spaces (type 5) whose parent is a managed
fullscreen menu Space. Their transaction is
`PKGTransactionSetMenuBarCompanionWindow` (`0x185ca698c`).
Companions are not a desktop-panel assignment mechanism.

### Status assignment and cloning

Native status placement and cloning remain active; the assignment routine is in
status-lifecycle(9).

`CreateCloneOfWindow` (`0x185e9d284`) creates a level-25
SystemStatusItemClone and installs a capture surface. The callback
(`0x185e9d130`) links the clone to its source and target Space.
`PKGTransactionSetSafeApertureSpaceReveal` (`0x185ca8e70`) gates this path
on reveal, clone, display and appearance state. This does not establish eager
cloning of every item on every desktop or a generic transition notification.

### Replacement windows

`src/menubar/spaces.c` assigns owned windows through UUID-admitted
`SLSAddWindowsToSpaces` and `SLSRemoveWindowsFromSpaces`. Ordinary panels
target desktop Spaces; fullscreen panels target WallSpaces. The parent managed
Space, WallSpace and content tile are separate identities.
Rebinding the same output refreshes its parent and fullscreen metadata.
A display change with the same Space ID preserves that assignment.

The integrated host owns one composed panel per target. Menu owners publish
their titles, which the host draws; tray items' own windows sit at the visible
slots and receive native input. The host pushes source frames to match the slots.

Persistent target keys retain panel identities across topology changes.
The host and compositor share the C target representation. Ordered display
and output-Space IDs determine topology equality; frame, parent and fullscreen
metadata refresh through the existing binding.

### Reveal

A transient empty topology does not destroy existing outputs. Fullscreen
panels begin hidden. WindowServer posts a Darwin notification on changed canonical reveal
amounts; the host reads each current fullscreen WallSpace and applies its amount.
Menu owners register no reveal observers and send no reveal wake-ups.

`src/panel/space-reveal.c` admits the SkyLight image before calling
`SLSGetSpaceMenuBarReveal` (`0x185d58ec8`). The server handler at
`0x185fcf204` returns the minimum of menu Space `+0x80` and the session reveal
limit, without reading an output window. The client performs a server request;
its native failure value is zero, indistinguishable from a hidden bar.

[Space state](space-state.3.md) caches each target's amount between
server wake-ups. App activation, hide, unhide and overview transitions invalidate
the cache; Space visits and panel rebuilds reset the amount to hidden.
Overview wake-ups refresh the cache without moving panel geometry.
The active Space query at AppKit `0x18429d844` calls `CGSGetActiveSpace`;
the host passes no display-output pointer.

**make test-panel-reveal** creates a disposable fullscreen window with a real
AppKit event loop. The test checks reveal, hide and server wake-ups both without
a menu runtime and with the installed runtime loaded. Discovery pauses during
the checks and resumes afterward. Each fixture closes its window and restores
the cursor and foreground. The bottom of the revealed toolbar keeps the panel
visible without changing the published native menu height.

**make test-panel-toolbar-hold AUTO_INSTALL=0** samples the panel throughout a
three-second hold over the revealed toolbar, then requires the panel to hide.
The report includes the native WallSpace reveal at hold entry and at the first
failed sample, distinguishing native hide progression from panel-only movement.
The test restores the pointer and foreground and resumes owner discovery.
The shorter reveal check retains its one-second hold for its existing timing budget.
A sustained hold on one fullscreen owner does not prove display or Space transitions.

### Mission Control fade

The native override-alpha transaction uses commands `0x24` (set) and `0x25`
(clear). `_CGXSetMenuBarSystemOverrideAlpha` (`0x185d009d0`) stores alpha
on the session (`+0x19c`, Space 0) or managed menu Space (`+0x98`).
`update_menu_bar_alpha_on_space` (`0x185cfa954`) applies the alpha to native
Menubar output and registered system-status windows.

The replacement's Dock runtime intercepts the Dock's set and clear import slots.
The hooks add the same alpha to exact panel and hosted tray window and Space pairs
in the same transaction.

Host endpoint message 3 publishes those pairs;
fade-sources.m validates hosted source IDs against their publishing PIDs.
Unchanged declarations reuse the accepted set. Window levels
are not an ownership test. 
The animation hooks perform no IPC, window
discovery or event-loop pumping while the native transaction is open.

The event source is the Dock's own Mission Control animation, a client-side
transaction that does not read WindowServer's menu-bar outputs. With `outputs-retire` applied, no menu Space has native output.
Opening and closing Mission Control still produces the set and clear calls.

Mission Control fades the whole replacement panel and tray windows with
the native animation. The backdrop retains its filters and WindowServer-aware
capture lifecycle throughout the fade. Native clear restores alpha 1.

`fade-status` reports set calls
(`fades`), clears, window alpha updates (`applied`), the last and minimum alpha
reaching panel windows since installation, and the registered windows.
`make test-panel-fade` checks this live with the installed panel.

For Dock UUID `485b91459ff03738b6fddc9d9eb50e6c`, the set-alpha import slot
is `__auth_got + 0x2318` (unslid `0x100376318`). The read-only data page
is replaced with an identical mapping containing the prepared slot.
Neighbouring slots retain their bytes and addresses, preserving pointer
authentication discriminators. `tests/dock-import-page.cpp` checks the
page's protection, neighbouring bytes and restoration in-process.

## FILES

`src/menubar/spaces.c` - owned output assignment and target identities.

`src/menubar/space-windows.hpp` - C++ caller adapter.

`src/menubar/spaces.h` - native topology and presentation queries.

`src/menubar/reveal-state.c` - native reveal arithmetic.

`src/dock/menubar-fade.c`, `src/dock/import-page.c` - Dock transaction integration.

## SEE ALSO

[Panel tasks](../work/README.md), [ownership](menu-ownership.7.md), tray(7),
[status items](status-items.7.md), [analysis](research.7.md).
