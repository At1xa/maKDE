# menu-companions(9)

Fullscreen title-bar placement while menu outputs are retired.

WindowServer places the companions in `reposition_one_menu_bar()`, at `0x185cf94cc`.
Every menu-bar rebuild calls that function.
`managed_tiled_space_move_menu_bar`, at `0x185e084f4`, also calls that function after a coordinated fullscreen reveal step.

With the outputs retired, the function returns at the null-output check and moves no companion.
The fullscreen title bars then stay at the top edge, as with a bar of no height.
`src/menubar/companions.c` places the companions in WindowServer while the outputs are retired.

`src/menubar/companion-code.c` admits the patch instructions, builds the branch to the stub
and restores the native block.
`src/menubar/companions.c` admits the native routines and supplies the stub address.
No other method is supported.

Rejected methods:

- App runtimes through AppKit: Do not reach an app without a runtime.

- Panel host through accessibility or client window moves — Adds one cross-process move for each reveal frame. Lags the native frame.

- A kept or hidden native output, session state — Not retirement.

The WindowServer method costs one placement pass inside an existing rebuild.

The addresses belong to SkyLight UUID `995bcbdd56563d16bfa10ab357c2a13e`.

## Patch

Two null checks branch to the block at `0x185cf95bc`.

- Space check: `0x185cf9510`

- Output check: `0x185cf951c`

The native block does two things:

1. Loads the rect behind GOT `0x1ed552a70`, `CGRectZero`, into `d8/d14/d9/d10`.
2. Jumps to the epilogue at `0x185cf9b10`.

The patch changes the block to `ldr x16,#8; br x16; .quad stub`.
The stub receives the unchanged `x0`, the Space, and `d0`, the reveal.

1. The stub places the companions of a non-null Space.
2. The stub loads the same rect.
3. The stub continues at the epilogue.

The return value stays as on the native null path.
So does the travel output `x2`, which no instruction writes.
A Space with an output never reaches the block.

The native rebuild also forces zero reveal when the output is absent.
`src/menubar/companion-policy.c` replaces its `cbz x8` at `0x185cf8914` with a `nop`.
The following AppMenuBarInfo visibility checks still decide whether to hide.
This prevents a correct reveal placement being overwritten by the fallback at `0x185cf8960`.

The following appearance selection at `0x185cf8918` reads Space `+0xa4`
instead of context `+0x71`; status assignment maintains that value from the
panel background. Native light and dark AppMenuBarInfo policy selection therefore
continues after context teardown. Restoration recovers the original context
load and null check.

**make probe-companion-appearance AUTO_INSTALL=0** admits the image UUID and
instruction sequence, executes both appearance selections with an inaccessible
context pointer, and checks full code-page restoration. The probe runs in its
own process, without a server connection.

**make test-panel-source-reveal AUTO_INSTALL=0** and
**make test-panel-toolbar-hold AUTO_INSTALL=0** passed on an existing fullscreen
Space after context retirement, including a three-second toolbar hold.
**make test-panel-new-space AUTO_INSTALL=0** creates a fixture fullscreen Space
even when another fullscreen app exists. The fixture checks reveal, toolbar
hold, hide, native title retirement and unchanged native menu height.
Cleanup restores focus and pointer position and removes the fixture Space.

## Inputs

The stub calls the Apple routines through constants in `src/menubar/companions.c`.
Each entry gives the constant, then the Apple name and the address.

- `companionHeight`: `calculate_menu_bar_max_companion_height`, `0x185cfc0c4`.

- `barBounds`: `menu_bar_bounds_for_space()`, `0x185cf8e94`. Uses the published `Display+0xd8` height.
  The stub raises that height to the panel's top strip; `Display+0xd8` stays Apple's.

- `maximumOffset`: `PKGManagedMenuSpaceGetMaximumCompanionWindowOffset`, `0x185e08af4`.

- `stationary`: `PKGManagedMenuSpaceUsesStationaryMenuBar`, `0x185e08854`.

- `walk`: `PKGManagedMenuSpaceWalkMenuBarCompanionWindows`, `0x185e081d0`.

- `invoke`: The companion block, `0x185cfc1a8`.

The replacement reads the canonical reveal through
`PKGManagedMenuSpaceGetMenuBarReveal` at `0x185e078d8`.
The getter returns the minimum of menu Space `+0x80` and the session reveal limit.
Temporary rebuild arguments can differ from that state.
The travel is `mak4_reveal_travel()`.
**make test-native-reveal** matches the travel bit for bit with `0x185cf9564..0x185cf95b4`.

The client supplies the maximum companion offset.
The block of the getter, at `0x185e08bdc..0x185e08bf8`, takes the maximum float at `+0x58` of each tile entry.
The first value is zero.

`PKGTileSpaceSetMenuBarCompanionWindow` stores the companion at `+0x48` and the offset at `+0x58`.
The two stores are at `0x185e10be0..0x185e10be4`.
The routine then rebuilds the menu bar of the Space.

## Placement

The placement is the Apple placement.
The stub calls `walk` with `invoke`.
`invoke` captures four values:

- Mode: `+0x20`, from session `+0x20 → +0xe0 → +0x290 → +0x10`.

- Bar bounds: `+0x28..+0x40`.

- Travel: `+0x48`.

- Space: `+0x50`.

`invoke` moves the window's top to the bar's top plus its height, less the travel.
With the panel's strip as the bar height, a revealed companion sits under the panel.
The travel spans the same height, so a hidden companion stays where Apple's bar leaves the companion.
The height is not published: AppKit caches `Display+0xd8` in every app, where a changed
value outlives its restore.

No captured value reads the output.
`invoke` takes `(block, PKGSpace, CGXWindow)` and reads only the four captures.
A compiler block therefore calls `invoke` with a literal that holds the four captures.
`walk` acts only on tiled, fullscreen Spaces.

## Reveal Wake-Up

Every reveal step of every Space reaches the stub, fullscreen or not.
`src/menubar/reveal-notice.c` places companions and compares canonical amounts
before posting `org.mak4.panel.reveal`. A temporary positioning argument cannot
replace the cached amount and suppress the final hide notification.
A refused notification remains eligible for retry.
Without cache storage, the module sends uncached wake-ups.

The system profile in the WindowServer sandbox allows the notification center.

The panel host then reads the reveal of each current fullscreen target.
A fullscreen app without a runtime reveals the panel the same way.
**outputs-status** counts the posts and the refusals. The live reveal test
checks the panel window itself rather than a host wake counter.

**make test-reveal-notice AUTO_INSTALL=0** checks canonical placement, final
hide delivery, independent Spaces, post failure and allocation recovery.

## Lifecycle

- **outputs-retire** *R G B BAR*: Installs the placement before the gate.
  *BAR* is the top panel's docked strip in points; 0, a bottom panel, keeps Apple's bar.
  A failed retire removes the placement with the gate.

- **outputs-restore**: Removes the placement after the rebuild of the outputs.

- **outputs-trace**: Reports and drains at most 1024 placement lines retained since installation
  or the previous read. Read once before a gesture to discard old placements,
  then read again after the gesture. `src/menubar/companion-trace.c` owns the
  bounded records and releases the records on read and removal.

The installation checks the SkyLight UUID and six groups of instructions:

1. The null checks.
2. The null block.
3. The epilogue.
4. The mode load.
5. The capture stores.
6. The first instructions of each routine.

A replacement runtime points the stub at the image of the replacement.

A trace line for a placement holds the Space, type, reveal, bar rect, companion height, offset, stationary flag, mode and travel.
A trace line for a moved companion window holds the frame before and after.

## Verification

**make test-companions AUTO_INSTALL=0** checks placement with two companion windows.
The test covers panel height, native height restoration, reveal travel, stationary
placement, missing session links and tracing saturation.
The own-process patch probe supplies a fixture reveal reader because its
synthetic Space has no WindowServer session.


Live result with a physical mouse and the outputs retired:

1. The native reveal fires when the pointer reaches the top edge.
2. The placement follows the reveal frame by frame.
3. The title-bar companion animates from `y=-44`, hidden, to `y=48`, under the 48 pt panel, and back.
4. **outputs-trace** shows `reveal` and `cur` from 0 to 1 to 0, with `tgt=1` and `f134=1`.

**make probe-menu-companions** patches the null block in the process of the probe.
The probe calls `reposition_one_menu_bar()` with a Space without an output.
A recorder replaces the placement.
The probe checks four results:

1. The Space and the reveal reach the recorder.
2. The null-Space path skips the recorder.
3. The native rect returns.
4. No instruction writes the travel.

The probe also executes the native output-presence branch with null and non-null outputs.
Retirement lets both reach the visibility checks; restoration recovers the native branch.
The removal of the patches restores their original instructions.

The C admission fixture, included in **make test-companions**, changes each
guarded instruction separately and checks rejection without a patch write.
The fixture checks both halves of the stub address, replacement of an installed branch,
the untouched continuation and restoration of the native block.

## Examples

Check the patch without WindowServer:

```
make probe-menu-companions
make test-native-reveal
```

Drain old placements, perform the gesture, then read its placements:

```
scripts/windowserver outputs-trace
```

## See Also

- [menu-ownership(7)](menu-ownership.7)
- [spaces(7)](spaces.7)
- [menu-outputs(9)](menu-outputs.9)

## Caveats

The probe does not test placement on real tiled Spaces.
That test needs WindowServer.
A zero offset limit does not show that output creation omitted an initialization.

The coordinated fullscreen reveal, at `0x185e07918`, notifies only the connections of fullscreen tile entries.
The routine builds the recipient list at `0x185e0827c` and posts to the list at `0x185d1a2c8`.
The non-tile host instead receives `org.mak4.panel.reveal`.
[The live recipient check](reveal-recipient.8) verifies wake-ups
in a separate windowless process and panel reveal in a new fullscreen Space.
