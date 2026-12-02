# menu-outputs(9)

WindowServer menu-bar output production and its gate.

## Synopsis

**scripts/windowserver** **outputs-retire** *R G B*

**scripts/windowserver** **outputs-restore**

**scripts/windowserver** **outputs-status**

**scripts/windowserver** **outputs-trace**

## Description

WindowServer creates one output for each menu Space.
`server-outputs.c` stops that creation while the panel runs.

- **panel on**: Installs the gate.

- **panel off**: Removes the gate.

- WindowServer restart: Starts without the gate.

A gate alone does not retire the existing outputs.
The destruction of the existing outputs alone does not prevent recreation.
The gate therefore marks every menu Space for recreation and rebuilds every menu Space.

The addresses belong to SkyLight UUID `995bcbdd56563d16bfa10ab357c2a13e`.

## Production

### Creation

- `rebuild_one_menu_bar()`, `0x185cf6a30`: Creates the output through `WSWindowCreate()`.
  The menu Space stores the output at `+0x60`.
  The only other `0x1814` creator, `0x185c7b498`, is the privacy indicator.

- Output decision, `0x185cf6b60..0x185cf6b78` — Runs when the bar bounds change or when Space `+0xb2` is set.
  Reads byte `+0x150` of the session object at `+0x20 → +0x90`.
  Only `session_will_destroy()`, at `0x185dd905c`, writes that byte.
  With the byte set, the routine stores a null output and releases the previous output.
  The routine then invalidates the menu capture and clears `+0xb2`.

After a null output, reveal and status visibility still run.
The later uses of the output in the function have null checks.

- Source-ID decoder gate, `0x185d5737c` — Inside `_PKGGetPerMenuBarDataFromDictionary()` (`0x185d5727c`),
  `0x185d5737c..0x185d573e4` reads the four `kSLMenuBarImageWindow*` source
  window IDs into the already-zeroed output buffer. While outputs are retired,
  `server-outputs.c` patches `0x185d5737c` (`0x91001276`) to `b 0x185d573e8`
  (`0x1400001b`), keeping all four source IDs zero even for owners unavailable
  to injection while preserving `FirstMenuMaxX`, reveal, duration and policy.
  **make probe-menu-source-gate** checks the gate in an isolated process.

- Space `+0xb2` — The recreate flag.
  Apple sets the flag when the appearance of a Space changes, at `0x185c5c424`.

- Space `+0xb3` — The rebuild guard.
  `PKGManagedSpaceSetFrontConnection()`, at `0x185e02334`, can set the guard to defer a rebuild.
  The explicit rebuild path and the divest path clear the guard and request a rebuild.
  A guarded rebuild returns early and keeps the output pointer.
  The guard is not a durable gate.

### Rebuild

- Rebuild reveal, `0x185cf76a8` — Runs after the `+0xb3` return.
  `effective_reveal()` gives the target, Space `+0x88`.
  `managed_menu_space_synchronized_set_menu_bar_reveal`, at `0x185e07918`, animates the current value, `+0x80`.
  The start posts `0x524` and the end posts `0x525`.

- Fullscreen tiled Space: Posts one coordinated notification to the tile connections.

- Other Space: Rebuilds on each step.

- `rebuild_menu_bars_passing_test()`, `0x185cf6614`: Takes `(type, BOOL(^)(space))`.
  Calls `PKGForEachManagedMenuSpace()`, at `0x185df9bf4`, and skips each Space with `+0x2b` set.
  Rebuilds and flushes the other Spaces.
  `CGXSetProcessListWantsToHideMenuBar()`, at `0x185cff7ec`, calls the routine with type 0 and a block that returns 1.

- Rebuild flush, `0x185cf921c` and `0x185ddd6e0` — The flush-region calculation first requires a context at Space `+0xc8`.
  A null Space or context returns a null region before dereferencing the output.

  With a context, the calculation asks for the canonical resolution of the output.
  A null output logs and returns zero.
  The batch flush skips null window entries. The C probe checks batches of
  1, 8 and 32 null windows with an inaccessible region array and guarded
  array boundaries. Null outputs cause no region-array read.

The native loop requires a positive count; zero-count caller behavior remains
outside this result.

### Teardown

The gate does not call the full clear routine.
After status assignment, C `menu-context` destroys and frees each outputless,
non-busy Space's context and clears only `+0xc8`, preserving reveal and companions.

- `managed_menu_space_clear_menu_data`, `0x185e03e80`: Releases the output and destroys the context at Space `+0xc8`.
  Also resets the reveal state, the other windows and the animation.
  The routine is not a selective teardown.

- `PKGMenuBarContext::~PKGMenuBarContext`, `0x185cfdd70`: Releases fourteen object fields.
  The caller disposes of the allocation.

- Context creation in `rebuild_one_menu_bar` — Requires a created output at `0x185cf6bb4` before allocating 120 bytes.
  The gate skips this allocation and the fourteen object initializations.
  The replacement at `0x185cf71c0..0x185cf71d8` destroys and frees the previous
  context before storing the replacement at Space `+0xc8`.
  The later consumer at `0x185cf737c` skips a null context.

- `_CGXSpaceResetMenuBar`, `0x185f75714`: Updates the native menu packages.
  The routine retires nothing.

## Gate

`server-outputs.c` replaces the byte load at `0x185cf6b6c` through a remapped SkyLight code page.
The output decision then stores a null output.
The gate does not touch the session object.

### Requests

- **outputs-retire** *R G B*: Applies the gate in WindowServer and rebuilds every menu Space.
  *R G B* is the panel background, 0 to 255, sRGB.
  With an output left, the request restores production and reports an error.

- **outputs-restore**: Removes the gate and rebuilds every menu Space.

- **outputs-status**: Reports the gate and the number of outputs.
  Reports remaining contexts and the number released since installation.
  With placement installed, the report adds stub entries, placements and moved companion windows.
  The report counts the visibility answers for Spaces without an output.

- **outputs-trace**: Adds the detail of each placement to the report of **outputs-status**.

**outputs-retire** installs three parts in order:

1. The companion placement.
2. The visibility answer.
3. The gate.

**outputs-restore** removes the visibility answer and the companion placement after the outputs return.

## Retired Behavior

Live results with the installed panel:

1. WindowServer keeps running.
2. No `Menubar` window returns after desktop, fullscreen and Mission Control changes.
3. The published 48 pt height, window placement, global menu and tasks continue.
4. Every Control Center item opens the module of the item.

### Consumers of a null output

- `reposition_one_menu_bar()`, `0x185cf94cc`: Returns at the null-output check, before travel and before companion placement.
  [menu-companions(9)](menu-companions.9) replaces the placement.

- `_XIsMenuBarVisibleOnSpace()`, `0x185fdc740`: Answers "not visible" for a Space without an output.
  [menu-visibility(9)](menu-visibility.9) replaces the answer.

- `update_menu_bar_alpha_on_space()`, `0x185cfa954`: Returns when Space `+0x60` is null, before the status items.
  Status alpha updates stop.

- System-status placement: Clips every original status window to 0×0 at the right edge of the display.
  Owners also create zero-size windows.
  Hosted items keep the actions of the items.
  A restore returns the windows to the slots of the windows.
  One zero-size ControlCenter window without a Space can stay.

### Reveal

The reveal trigger survives retirement.
HID input drives the menu-bar cursor tracking of WindowServer.
The output does not.

- `track-status`: Shows the tracking rect at the full display, `{0,0,1440,900}`, with and without outputs.

- Rebuild reveal gate: `managedDisplay +0x190`, `+0x198` and `+0x1a8` are clear with and without outputs.

- Gated rebuild: Reaches `effective_reveal()`, at `0x185cf9330`.

- Pointer at the top edge — Sets the reveal target of the front connection.

- Synthetic `CGEvent` and `CGWarp` motion — Does not drive the cursor tracking.

The host receives reveal progress from WindowServer companion-placement
notifications, independently of native output-window movement.
The notifications `0x515` and `0x516` drive the reveal of the panel host.
WindowServer posts the two notifications when a real reveal starts.

## Probes

Each probe runs in the process of the probe.
Each probe checks the SkyLight UUID first.

- **make probe-menu-null**: Checks the instruction bytes.
  Runs the two null-output branches, the null resolution, the flush and the `+0xb3` guard on fixtures.

- **make probe-menu-creation**: Checks the admitted `WSWindowCreate()` call site.
  Remaps a modified copy of the code page and keeps all other page bytes.

- **make probe-menu-context**: Checks the SHA-256 of the destructor at `0x185cfdd70..0x185cfde04`.
  Checks the SHA-256 of the clear routine at `0x185e03e80..0x185e04028`.
  Shows on synthetic objects that the destructor releases fourteen fields.
  Shows that the clear routine removes the output pointer and the context pointer.
  Shows that the clear routine resets reveal to one.

  Admits the full SHA-256 of the flush-region routine at
  `0x185cf921c..0x185cf9330`. A null context skips an inaccessible output
  without changing any synthetic Space byte, including after selective
  context destruction.
  Checks the allocation, replacement and later null-context guard instructions
  in the output rebuild. These instruction checks do not execute reconstruction.

- **make probe-menu-gate**: Runs `serverOutputs::write()`.
  Checks the decision bytes and the routine prefixes.
  Remaps the gate page with the changed word.
  Runs the guarded return of `rebuild_one_menu_bar()` from that page.
  Restores the page and compares the whole page with the original.

## Examples

Retire the outputs behind a panel with the background `#1d2021`, then inspect and restore:

```
scripts/windowserver "outputs-retire 29 32 33"
scripts/windowserver outputs-status
scripts/windowserver outputs-restore
```

Check the gate without WindowServer:

```
make probe-menu-gate
```

## See Also

- [menu-ownership(7)](menu-ownership.7)
- [spaces(7)](spaces.7)
- [status-lifecycle(9)](status-lifecycle.9)

## Caveats

- **probe-menu-null**: Does not test other consumers, active server state, teardown, recreation or restoration.
  The alpha result does not show that registered status items fade without an output.

- **probe-menu-creation**: Does not run the changed instruction.
  Does not show that the technique works or is safe in WindowServer.

- **probe-menu-context**: The C probe admits the image UUID, routine prefixes and complete routine hashes.
  Native teardown releases fourteen retained context objects with either a synthetic
  output or no output. Repeated clearing releases no object twice.
  Both cases reset reveal from 0.25 to 1, so this full clear is not
  established as selective context retirement.

Isolated destruction and clearing of context `+0xc8` preserves every other
synthetic Space byte through three context replacements, including both reveal
amounts. The probe does not test a server context, context reconstruction or
a real server window release.

- **probe-menu-gate**: Does not rebuild a Space. A rebuild needs the WindowServer session.

An installed panel cycle restored three outputs and contexts, then retired all
again, across two desktops and one fullscreen Space. WindowServer kept running.
A server trace during a new fixture fullscreen Space also showed no contexts
or outputs on any of the four Spaces. Display transitions, other flush consumers
and hosted-source wake after context release remain unverified.
