Run and write the tests.

## Synopsis

**make test** [**AUTO_INSTALL=0**]

**make** *target* [**AUTO_INSTALL=0**]

## Description

Run **make test AUTO_INSTALL=0** to check shipped product contracts in isolated
processes without installing or touching the live desktop.
**make test** stops at the first failure.
Live desktop checks stay in explicit targets below.

Production artifacts and lifetime fixtures build first.
The lifetime and panel preview group runs under a 10-second budget, then
remaining contracts share five jobs.
Cases sharing a runtime control service stay serial.
After a failure, make waits for running fixtures and returns nonzero.

A test is one program in `tests/` calling one module's functions.
No test writes an image or report for later inspection.
A build installs mak4 when `build/.install-prefix` exists; **AUTO_INSTALL=0**
prevents installation.

### Execution budgets

**make test-performance AUTO_INSTALL=0** builds own-process fixtures, then
checks monotonic wall-time budgets:

- `test-runtime-unload`: 5 seconds.
- `test-lifetimes test-panel-preview`: 10 seconds.
- `test-status-order-runtime test-window-events`: 2 seconds.
- `test-status-launch`: 0.10 seconds.

**make test-performance-live AUTO_INSTALL=0** checks live targets with the
installed panel running:

- `test-panel-reveal` (also `test-panel-fullscreen`): 2 seconds.
- `test-live`: 20 seconds.

Compilation finishes before the clock starts; setup, execution and cleanup stay
inside the clock.
A slow or failed test returns nonzero, waits for cleanup after an overrun, and
never averages durations or retries failures.
Own-process budgets also run during **make test**.
**make test-time-budget** checks the budget runner's completion, overrun
rejection and child-failure preservation.

### Failures

A failed C test prints the file, line and failed expression, then exits nonzero:

```
tests/clock-line.c:42: width == 96
```

A test including `tests/check.h` prints one line per check and the totals:

```
== Clock
  PASS  the row fits in 600 points
  FAIL  menus start right after the tasks
        got 210, expected 204

Panel row: 1 passed, 1 failed
```

### Own-process targets

- **make test**: Shipped boundary tests requiring no live session.
  Manual checks run separately with **make test-manuals**.

- **make test-panel-row**, **make test-panel-preview**: Clock, row rendering
  and panel preview checks.
  Arithmetic targets run independently without repeating panel fixtures.

- **make test-lifetimes**: Runs runtime unload, server unload, folder watch,
  preview, status launch and panel process fixtures concurrently.
  Each copy uses a unique control-service name, deferred off-screen windows and
  cleanup on exit.

- **make test-status-order-runtime**: Waits for exact tray metadata and
  restored native views within three seconds.

- **build/native-titles-test**: Preserves menu policy and actions across two
  retirement cycles and two menu changes per cycle.

- **make test-native-events**: Checks native key and mouse dispatch, forwarding
  and hook restoration in-process without opening a tracking menu.

- **make test-status-lifecycle**: Creates 128 custom items without native
  backing, removes half, and restores original views and visibility.

- **make test-status-drawing**: Windowless tray pixels, forwarded left and
  right clicks, hover, fractional scroll and restoration.
  Hidden items and withdrawn slots reject queued presses and cancel held
  gestures.
  **test-popup-anchor** and **test-popup-content** check popup placement
  without ordering windows.

- **make test-manuals**: Builds `man/` from `docs/` when `quire` is installed,
  checks `man/` with mandoc, and runs `quire check`; skips cleanly when `quire`
  is absent.

- **make test-objc-free**: Rejects Objective-C metadata and unreadable objects
  in converted unloadable runtime objects.

- **make test-windowserver-replace**: Checks retirement requests across runtime
  replacement using temporary staging files and a disposable child, without
  contacting WindowServer.

### Live targets

- **make test-live**: Runs windowless tray and menu-owner contracts beside a
  signed injection child without touching the running installed panel.

- **make test-panel-integrated**: Checks that every installed panel output has
  its reported frame, visibility and task, menu and tray allocation.

- **make test-panel-fallback**: Runs installed-host checks while requiring the
  current app to use AX fallback without unloading runtimes.

- **make test-panel-host**: Combines installed composition checks with the
  Mission Control fade test, returning Mission Control to its initial state.

- **make test-menu-layout**: Checks published titles, enabled state, source
  identity, host action delivery, three-build replacement and withdrawal.

- **make test-panel-source-reveal**: Checks zero retired title-source IDs and
  fullscreen reveal with the installed runtime.
  Uses an existing fullscreen window or creates a disposable app, checks reveal,
  hide, toolbar hold and native height, then restores foreground and cursor.

- **make test-panel-fade**: Mission Control fade without native outputs
  (requires installed panel on).

- **make test-panel-retirement**: Confirms zero `Menubar` outputs, zero shown
  status windows, zero Control Centre status windows and retired native clock.
  **make test-panel-retirement-complete** also rejects off-screen status
  windows in every Space.

- **make test-panel-reopen**: Presses a fixture task through the installed
  panel accessibility tree to verify app reopening.

- **make test-panel-command**: Measures three installed **mak4 0** and
  **mak4 1** cycles against 500 ms per command and logs to `build/probe/`.
  **make test-panel-startup** limits cycles to **mak4 -p 0** and **mak4 -p 1**.

- **make probe-***name*: Runs a single native-routine probe; see [Terms](../Overviews/Terms.md).

### Running live suites

Visible integration checks use the installed panel; unit checks own windowless
models and place any owned WindowServer window outside every display.
To compare restored native menu geometry, build
**make build/native-menu-geometry-probe AUTO_INSTALL=0** and run
`build/native-menu-geometry-probe` before **mak4 1** and after **mak4 0**.

A live suite can activate applications, open menus and start Mission Control:

1. Unlock the session.
2. Check for a running panel with `pgrep -fl 'panel-items panel'`.
3. Run one suite at a time.
4. Restore the foreground and any state changed by the suite.

Only the user accepts live behavior; a passed live suite is not acceptance.

## Files

- `tests/`: One program for each test.

- `tests/check.h`: Check helpers printing PASS or FAIL.

- `build/probe/`: Output of the probes.

## Exit Status

**make test** exits nonzero when any test fails.

## Examples

Run own-process tests without installing:

```sh
make test AUTO_INSTALL=0
```

Run one target or check own-process performance budgets:

```sh
make test-panel-host AUTO_INSTALL=0
make test-performance AUTO_INSTALL=0
```

## See Also

- [Getting Started](../Overviews/Getting-Started.md)
- [Implementation](../Overviews/Implementation.md)
- [Runtime Failures](../Overviews/Runtime-Failures.md)

## Caveats

A passed test does not show that a native producer is retired.
