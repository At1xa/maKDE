# MAK4-SPACES(7)

## NAME

mak4-spaces - native menu-Space ownership, publication, reveal and fade contracts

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
`NSMenuBarReplicantWindow` variants: light/dark and active/inactive. These are
appearance variants, not desktop Spaces.

`NSMenuBarReplicantWindow::initWithView:` (`0x184b6ae08`) uses Managed
collection behaviour, prevents activation, sets window-manager type 4 and
excludes the source from the visible-window list.

The `NSCGSTransaction` callback at `0x184402330` publishes per-bar and global
settings through `SLSTransactionSetMenuBars`, then clears those settings.
SkyLight's encoder (`0x185f64c90`) emits command `0x60`; its decoder
(`0x185d5727c`) accepts source window IDs, reveal and geometry data.

### Server outputs and reveal

`rebuild_one_menu_bar` (`0x185cf6a30`) creates a native Menubar output with
`WSWindowCreate` (`0x185cf6ba0`), configures its context, level and tags, and
attaches it through `managed_space_add_window` (`0x185dfc588`).
Fullscreen managed Spaces resolve through their `+0x140` menu-space member.
These are server objects, not numeric client Space IDs.

`reposition_one_menu_bar` (`0x185cf94cc`) reads the output at Space `+0x60`,
companion height, maximum offset and native stationary policy before moving
the output. Native stationary policy is distinct from a client's
`NSWindowCollectionBehaviorStationary`.

The reveal arithmetic in `reveal-state.hpp` implements float32 companion
conversion, NaN/tie selection and FRINTA half-away rounding from
`0x185cf9564..0x185cf95b8`. The differential test admits the UUID and
instruction fingerprint before executing the isolated arithmetic in its own
process. It does not certify producer retirement or live transition behaviour.

Fullscreen companions belong to tile Spaces (type 5) whose parent is a managed
fullscreen menu Space. Their transaction is
`PKGTransactionSetMenuBarCompanionWindow` (`0x185ca698c`).
Companions are not a desktop-panel assignment mechanism.
[Companion placement](MENU_BAR_RETIREMENT.md#fullscreen-companion-placement)
documents the output-independent server path and client offset contract.

### Status assignment and cloning

`PKGSystemStatusBarUpdateSpaceAssignmentAndPositioning` (`0x185e9ce40`)
assigns and cleans up windows, collects changed Spaces, then repositions,
clips and updates visibility for them (`0x185e9d044`).

`CreateCloneOfWindow` (`0x185e9d284`) creates a level-25
SystemStatusItemClone and installs a capture surface. The callback
(`0x185e9d130`) links the clone to its source and target Space.
`PKGTransactionSetSafeApertureSpaceReveal` (`0x185ca8e70`) gates this path
on reveal, clone, display and appearance state. This does not establish eager
cloning of every item on every desktop or a generic transition notification.

### Replacement windows

`space-windows.hpp` assigns owned windows through UUID-admitted
`SLSAddWindowsToSpaces` and `SLSRemoveWindowsFromSpaces`. Ordinary panels
target desktop Spaces; fullscreen panels target WallSpaces. The parent managed
Space, WallSpace and content tile are separate identities.

The integrated host owns one composed panel per target. Menu owners publish
their titles, which the host draws; tray items' own windows sit at the visible
slots and receive native input. The host pushes source frames to match the slots.

Persistent target keys retain panel identities across topology changes.
A transient empty topology does not destroy existing outputs. Fullscreen
panels begin hidden; getters seed native reveal state and callbacks supply
fractional progress with the relevant Space ID.

### Mission Control fade

The native override-alpha transaction uses commands `0x24` (set) and `0x25`
(clear). `_CGXSetMenuBarSystemOverrideAlpha` (`0x185d009d0`) stores alpha
on the session (`+0x19c`, Space 0) or managed menu Space (`+0x98`).
`update_menu_bar_alpha_on_space` (`0x185cfa954`) applies it to native
Menubar output and registered system-status windows.

The replacement's Dock runtime intercepts the Dock's set/clear import slots
and adds the same alpha to exact panel and hosted tray window/Space pairs in
the same transaction. Host endpoint message 3 publishes those pairs;
fade-sources.m validates hosted source IDs against their publishing PIDs.
Unchanged declarations reuse the accepted set. Window levels
are not an ownership test. The animation hooks perform no IPC, window
discovery or event-loop pumping while the native transaction is open.

The event source is the Dock's own Mission Control animation, a client-side
transaction that does not read WindowServer's menu-bar outputs. With
`outputs-retire` applied and no native output on any menu Space, opening and
closing Mission Control still produces the set and clear calls, and the panel
windows fade to alpha 0 and return to 1. `fade-status` reports set calls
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

`src/menubar/space-windows.hpp` - owned output assignment and target identities.

`src/menubar/native-presentation.hpp` - native topology and presentation queries.

`src/menubar/reveal-state.hpp` - native reveal arithmetic.

`src/dock/menubar-fade.hpp`, `src/dock/import-page.hpp` - Dock transaction integration.

## SEE ALSO

[Panel tasks](../PANEL_CHECKLIST.md), [ownership](MENU_BAR_RETIREMENT.md),
[tray](TRAY.md), [status items](STATUS_ITEMS.md), [analysis](REA.md).
