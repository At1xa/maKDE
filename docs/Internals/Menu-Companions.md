Fullscreen title-bar placement while menu outputs are retired.

When a user reveals the panel in a fullscreen app, `src/menubar/companions.c`
slides the app's title bar down under the panel inside WindowServer's existing
rebuild pass.
Without this patch, `reposition_one_menu_bar()` (`0x185cf94cc`) returns early
on a null output and leaves fullscreen title bars pinned to the top edge.

`src/menubar/companion-code.c` admits patch instructions, builds the branch to
the stub and restores the native block.
All addresses belong to SkyLight UUID `995bcbdd56563d16bfa10ab357c2a13e`.

## Patch

Two null checks (`0x185cf9510` Space, `0x185cf951c` output) branch to
`0x185cf95bc`, which natively loads `CGRectZero` (GOT `0x1ed552a70`) into
`d8/d14/d9/d10` and jumps to epilogue `0x185cf9b10`.
The patch replaces `0x185cf95bc` with `ldr x16,#8; br x16; .quad stub`.
The stub receives `x0` (Space) and `d0` (reveal), places companions for
non-null Spaces, loads `CGRectZero` and continues at `0x185cf9b10`.
Spaces with an output never reach this block.

`src/menubar/companion-policy.c` replaces `cbz x8` at `0x185cf8914` with `nop`
so missing outputs do not force zero reveal at `0x185cf8960`.
Appearance selection at `0x185cf8918` reads Space `+0xa4` instead of context
`+0x71`, preserving native light and dark AppMenuBarInfo policy after context
teardown.

## Inputs and placement

Constants in `src/menubar/companions.c` bind six Apple routines:

- `companionHeight`: `calculate_menu_bar_max_companion_height` (`0x185cfc0c4`).
- `barBounds`: `menu_bar_bounds_for_space()` (`0x185cf8e94`, raised to the
  panel's top strip while leaving `Display+0xd8` untouched).
- `maximumOffset`: `PKGManagedMenuSpaceGetMaximumCompanionWindowOffset`
  (`0x185e08af4`, reads max float at `+0x58` stored by
  `PKGTileSpaceSetMenuBarCompanionWindow` at `0x185e10be0..0x185e10be4`).
- `stationary`: `PKGManagedMenuSpaceUsesStationaryMenuBar` (`0x185e08854`).
- `walk`: `PKGManagedMenuSpaceWalkMenuBarCompanionWindows` (`0x185e081d0`).
- `invoke`: Companion block (`0x185cfc1a8`), capturing mode (`+0x20` from
  session `+0x20 -> +0xe0 -> +0x290 -> +0x10`), bar bounds (`+0x28..+0x40`),
  travel (`+0x48`) and Space (`+0x50`).

Canonical reveal comes from `PKGManagedMenuSpaceGetMenuBarReveal`
(`0x185e078d8`, minimum of Space `+0x80` and session limit).
`mak4_reveal_travel()` matches `0x185cf9564..0x185cf95b4` bit for bit
(**make test-native-reveal**).
`invoke` moves each fullscreen tile companion to bar top plus height minus
travel, placing revealed title bars directly below the panel.

## Reveal Wake-Up

Every reveal step reaches the stub.
`src/menubar/reveal-notice.c` compares canonical reveal amounts and posts
`org.mak4.panel.reveal` so the panel host updates fullscreen targets without an
injected app runtime.
**outputs-status** counts posts and refusals.

## Lifecycle

- **outputs-retire** *R G B BAR*: Installs placement before the gate (*BAR* is
  top docked height in points; `0` keeps Apple's bar).
- **outputs-restore**: Removes placement after outputs rebuild.
- **outputs-trace**: Drains up to 1024 placement records from
  `src/menubar/companion-trace.c`.
  Run once before a gesture to clear old records, then again after.

Installation validates the SkyLight UUID and six instruction groups (null
checks, null block, epilogue, mode load, capture stores and routine prologues).

## Verification

- **make test-companions AUTO_INSTALL=0**: Checks placement, panel and native
  heights, travel, stationary mode, tracing saturation and instruction
  admission.
- **make probe-menu-companions AUTO_INSTALL=0**: Patches the null block
  in-process and verifies recorder delivery, null-Space skip, native rect
  return and restoration.
- **make probe-companion-appearance AUTO_INSTALL=0**: Tests appearance
  selection with an inaccessible context pointer and code-page restoration.
- **make test-reveal-notice AUTO_INSTALL=0**: Checks canonical placement, final
  hide delivery, independent Spaces and retry.
- **make test-panel-source-reveal**, **make test-panel-toolbar-hold** and
  **make test-panel-new-space**: Live fullscreen reveal and three-second
  toolbar hold checks.

## Examples

Run in-process companion and reveal checks:

```sh
make probe-menu-companions AUTO_INSTALL=0
make test-native-reveal AUTO_INSTALL=0
```

Drain old placements, perform a fullscreen reveal, then inspect:

```sh
scripts/windowserver outputs-trace
```

## See Also

- [Menu Ownership](../Overviews/Menu-Ownership.md)
- [Spaces](../Overviews/Spaces.md)
- [Menu Outputs](Menu-Outputs.md)
- [Reveal Recipient](../Tools/Reveal-Recipient.md)

## Caveats

Coordinated fullscreen reveal (`0x185e07918`) notifies only fullscreen tile
connections (`0x185e0827c` and `0x185d1a2c8`).
The non-tile panel host instead receives `org.mak4.panel.reveal`.
