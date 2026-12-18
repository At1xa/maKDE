Run and write the tests.

## Synopsis

**make test**

**make** *target*

## Description

Run **make test** to check shipped product contracts in isolated processes
without installing or touching the live desktop.
**make test** runs **test-suite**, builds assets and stops at the first
failure.
Run bare `quire check` directly to validate manuals when `quire` is installed.
Read-only live desktop checks stay in **make test-live** and
**make test-smoke**.

A test is a program in `tests/` checking one or more related modules'
contracts.
No test writes an image or report for later inspection.

### Execution budgets

`tests/time-budget.lua` enforces monotonic wall-time budgets during timed
runs such as **make test-performance**.
Compilation finishes before the clock starts; setup, execution and cleanup
stay inside the clock.
A slow or failed test returns nonzero, waits for cleanup after an overrun,
and never averages durations or retries failures.

### Failures

A failed C test prints the file, line and failed expression, then exits
nonzero:

```
tests/panel-background.c:42: width == 96
```

A test including `tests/helpers.h` prints one line per check and the totals:

```
== Clock
  PASS  the row fits in 600 points
  FAIL  menus start right after the tasks
        got 210, expected 204

Panel row: 1 passed, 1 failed
```

### Consolidated `test-suite` targets

**make test-suite** runs all own-process and offscreen contract tests in
parallel without touching the live desktop:

- **test-language-policy** (`tests/language-policy.lua`): Enforces C,
  minimal Objective-C, assembly and pure LuaJIT (`scripts/proc.lua`) across
  the repository, with no shell scripts, Ruby or `system()`.
- **test-objc-free** (`tests/objc-free.lua`): Rejects Objective-C metadata
  and unreadable objects in converted unloadable runtime objects.
- **test-host-unit**: Runs `tests/host-unit.c` (including CLI checks),
  `tests/status-owners-c.c`, `tests/runtime-ctl.c` and
  `tests/windowserver-replace.c`.
- **test-mkd-lifecycle** (`tests/mkd-lifecycle.c`),
  **test-standalone-binary** (`tests/standalone-binary.c`) and
  **test-root-task-port** (`tests/root-task-port.c`): Verify CLI lifecycle,
  embedded bundle execution and root task-port handoff.
- **test-theme-pipeline**: Runs `tests/theme-switch-c.c` and
  `tests/theme.c` for Plasma theme discovery, switching and caching.
- **test-kde-svg** (`tests/kde-svg.c`): Checks SVG stylesheet rendering,
  colours and Aurorae export (`src/buttons/aurorae-export.c`).
- **test-menubar-contracts**: Runs `tests/menubar-style.c`,
  `tests/menubar-fade.c`, `tests/menubar-control-port.c`,
  `tests/owner-record.c` and `tests/binary-contract.c`.
- **test-popup** (`tests/popup-place.c`): Checks top and bottom popup
  placement, popup hold, native event forwarding and offscreen bottom popup
  presentation and anchor-hook cleanup.
- **test-dock-contracts**: Headless, zero-AppKit offscreen proofs covering
  `tests/dock-floor-background.c`, `tests/dock-retire-contract.c` and
  `tests/minimize-target.c`.
- **test-dock-daemon**: Runs `tests/dock-daemon.c` (self-exec modes) and
  `tests/dock-label-redirect.c` against `mkd-dockd`.
- **test-native-abi-contracts** (`tests/native-abi-contracts.c`): Verifies
  admitted method encodings and ABI contracts offline.
- **test-buttons-renderers** (`tests/window-buttons.c`): Checks button
  actions, frames, tracking areas, rendering and restoration under both the
  current SDK and SDK 15.5.
- **test-status-runtime** (`tests/menubar-status.m --suite`): Runs offscreen
  windowless tray rendering, input, metadata ordering, banner guards,
  `NSPopover` and cancel-replay proofs.
- **test-status-unit**: Runs `tests/status-lifecycle.m`,
  `tests/status-bitmap.m` and `tests/status-menus.m` in a single AppKit boot.
- **test-status-transport** (`tests/status-transport.c`) and
  **test-status-transport-app** (`tests/status-transport-app.m`): Offscreen
  capability transport, queue recovery and AppKit runtime proofs.
- **test-panel-pure**: Zero-AppKit tests combining `tests/panel-pure.c` and
  `tests/status-discovery.c`.
- **test-panel-ui**: Single-AppKit-boot suite combining `tests/panel-gpu.c`,
  `tests/panel-background.c`, `tests/fullscreen-invariants.c`,
  `tests/tray-applets.c`, `tests/server-settings.c` and `tests/dock-menu.c`.
  Includes offscreen fullscreen reveal, toolbar-hold, new-space and
  bottom-hover FSM proofs via `mkd_panel_host_set_reveal_reader()`.
- **test-window-events** (`tests/window-events-offscreen.c`): Offscreen
  (`alphaValue = 0.0`) coverage-window event watcher proof.
- **test-inject** (`tests/inject-smoke.lua`): Isolated injection loader,
  runtime and target smoke check promoted into **test-suite**.
- **test-runtime-unload** (`tests/runtime-unload.c`): Runs
  `test-runtime-unload-cf` and `test-runtime-unload-appkit`, batching all
  non-resident and resident dylib unloads and unload-fence proofs in two
  processes.
- **test-preview** (`tests/preview.c`): Parallel (`dispatch_apply_f`) folder
  preview and watch suite.
- **test-process-lifecycle** (`tests/process-lifecycle.c` and
  `tests/process-lifecycle-child.c`): Checks status-injection subprocess
  lifetimes, owner watches and supervisor drain timeouts.

### Read-only live targets

**make test-live** and **make test-smoke** are strictly read-only.
Neither target moves the cursor, opens applications, enters fullscreen or
modifies live desktop state.

- `tests/panel-installed.c` (`panel-installed-test`): Checks installed panel
  frames, visibility, widget allocation and read-only Dock reservation.
- `tests/panel-retirement.c` (`panel-retirement-test`): Confirms zero
  native `Menubar` outputs, zero shown status windows, zero Control Centre
  status windows and a retired native clock.
- `mkd -v -p -s`: Verifies live panel modules, Dock runtime retirement and
  native menu-bar, status and clock counters read-only.

Before running live checks:

1. Check for a running panel with `pgrep -fl 'panel-items panel'`.
2. Inspect live module state with `mkd -s` (or `mkd -v -s`).

Only the user accepts live behavior; a passed live check is not acceptance.

## Files

- `tests/`: Own-process, offscreen and read-only live test programs.

- `tests/helpers.h`: Check helpers printing `PASS` or `FAIL`.

## Examples

Run own-process tests without installing:

```sh
make test
```

Run read-only live checks or validate manuals:

```sh
make test-live
quire check
```

## See Also

- [Getting Started](../Overviews/Getting-Started.md)
- [Implementation](../Overviews/Implementation.md)
- [Runtime Failures](../Overviews/Runtime-Failures.md)

## Caveats

A passed test does not show that a native producer is retired.
