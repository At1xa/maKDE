WindowServer menu-bar output production and its gate.

## Synopsis

**scripts/windowserver** **outputs-retire** *R G B*

**scripts/windowserver** **outputs-restore**

**scripts/windowserver** **outputs-status**

**scripts/windowserver** **outputs-trace**

## Description

While the Plasma panel runs, `server-outputs.c` stops WindowServer from
creating native menu-bar output windows on every Space.
Stopping the panel or restarting WindowServer restores normal output creation.

The gate marks every menu Space for recreation and rebuilds every menu Space,
retiring existing outputs and blocking recreation in one pass.
All addresses belong to SkyLight UUID `995bcbdd56563d16bfa10ab357c2a13e`.

## Production

### Creation

- **`rebuild_one_menu_bar()` (`0x185cf6a30`)**: Creates the output through
  `WSWindowCreate()` and stores the pointer at Space `+0x60`.
  The only other `0x1814` creator (`0x185c7b498`) is the privacy indicator.
- **Output decision (`0x185cf6b60..0x185cf6b78`)**: Runs on bounds change or
  Space `+0xb2`, reading session byte `+0x150` at `+0x20 -> +0x90` (written
  only by `session_will_destroy()` at `0x185dd905c`).
  When set, the routine stores a null output, releases the old output,
  invalidates capture and clears `+0xb2`; reveal and status visibility continue.
- **Source-ID decoder gate (`0x185d5737c`)**: Inside
  `_PKGGetPerMenuBarDataFromDictionary()` (`0x185d5727c`), patches
  `0x185d5737c` (`0x91001276`) to `b 0x185d573e8` (`0x1400001b`).
  All four `kSLMenuBarImageWindow*` IDs stay zero while `FirstMenuMaxX`,
  reveal, duration and policy remain intact.
  Check with **make probe-menu-source-gate**.
- **Space flags**: `+0xb2` is the recreate flag (set at `0x185c5c424`); `+0xb3`
  is the rebuild guard (set by `PKGManagedSpaceSetFrontConnection()` at
  `0x185e02334`).

### Rebuild and teardown

- **Rebuild reveal (`0x185cf76a8`)**: `effective_reveal()` supplies target
  `+0x88`; `managed_menu_space_synchronized_set_menu_bar_reveal` (`0x185e07918`)
  animates `+0x80` and posts `0x524` (start) and `0x525` (end).
- **`rebuild_menu_bars_passing_test()` (`0x185cf6614`)**: Walks Spaces via
  `PKGForEachManagedMenuSpace()` (`0x185df9bf4`), skipping `+0x2b`.
  `CGXSetProcessListWantsToHideMenuBar()` (`0x185cff7ec`) calls this with type 0.
- **Rebuild flush (`0x185cf921c`, `0x185ddd6e0`)**: Requires context `+0xc8`;
  null Space, context or output returns zero and skips region-array reads.
- **Context teardown**: `menu-context` destroys and frees each outputless,
  non-busy Space's `+0xc8` via `PKGMenuBarContext::~PKGMenuBarContext`
  (`0x185cfdd70`, 14 fields), preserving reveal and companions.
  `managed_menu_space_clear_menu_data` (`0x185e03e80`) resets reveal too.
  `rebuild_one_menu_bar` skips context allocation at `0x185cf6bb4` without an
  output; `_CGXSpaceResetMenuBar` (`0x185f75714`) updates native packages.

## Gate

`server-outputs.c` patches the byte load at `0x185cf6b6c` on a remapped
SkyLight code page.
The output decision then stores a null output without touching the session
object.

- **outputs-retire** *R G B*: Installs companion placement, visibility answer
  and the gate, then rebuilds every menu Space (*R G B* is panel sRGB 0–255).
  Rolls back and errors if any output remains.
- **outputs-restore**: Removes the gate, rebuilds outputs, then removes
  visibility answer and companion placement.
- **outputs-status**: Reports gate state, remaining outputs, remaining and
  released contexts, stub placements and visibility answers.
- **outputs-trace**: Appends per-placement details to **outputs-status**.

## Retired Behavior

With the installed panel running, WindowServer stays up, no `Menubar` window
returns across Space or Mission Control transitions, and Control Center modules
keep opening.

- **`reposition_one_menu_bar()` (`0x185cf94cc`)**: Returns early on null
  output; replaced by [Menu Companions](Menu-Companions.md).
- **`_XIsMenuBarVisibleOnSpace()` (`0x185fdc740`)**: Answers false without an
  output; replaced by [Menu Visibility](Menu-Visibility.md).
- **`update_menu_bar_alpha_on_space()` (`0x185cfa954`)**: Returns early when
  `+0x60` is null.
- **System-status placement**: Clips original status windows to 0x0 at the
  right edge; restore returns those windows to their slots.
- **Reveal**: Physical HID pointer motion at the top edge still drives
  `effective_reveal()` (`0x185cf9330`) and posts `0x515` and `0x516`
  (synthetic `CGEvent` and `CGWarp` do not).
  `track-status` shows `{0,0,1440,900}` and `managedDisplay +0x190/+0x198/+0x1a8`
  stay clear.

## Probes

Each probe runs in-process and checks the SkyLight UUID first:

- **make probe-menu-null**: Checks instruction bytes, null-output branches,
  flush and `+0xb3` guard.
- **make probe-menu-creation**: Checks `WSWindowCreate()` call site and code
  page remapping.
- **make probe-menu-context**: Verifies SHA-256 of destructor
  (`0x185cfdd70..0x185cfde04`), clear (`0x185e03e80..0x185e04028`) and flush
  (`0x185cf921c..0x185cf9330`) and tests isolated `+0xc8` teardown.
- **make probe-menu-gate**: Runs `serverOutputs::write()`, remaps the gate
  page, runs the guarded return and verifies page restoration.

## Examples

Retire outputs behind `#1d2021`, inspect and restore:

```sh
scripts/windowserver "outputs-retire 29 32 33"
scripts/windowserver outputs-status
scripts/windowserver outputs-restore
```

Run the in-process gate probe:

```sh
make probe-menu-gate AUTO_INSTALL=0
```

## See Also

- [Menu Ownership](../Overviews/Menu-Ownership.md)
- [Spaces](../Overviews/Spaces.md)
- [Status Lifecycle](Status-Lifecycle.md)

## Caveats

In-process probes do not rebuild live WindowServer Spaces.
Display transitions, other flush consumers and hosted-source wake after context
release remain unverified beyond single-display desktop and fullscreen cycles.
