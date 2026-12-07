Run and write the tests.

## Synopsis

**make test** [**AUTO_INSTALL=0**]

**make** *target* [**AUTO_INSTALL=0**]

## Description

Run **make test AUTO_INSTALL=0** to check shipped product contracts in isolated
processes without installing or touching the live desktop.
**make test** stops at the first failure.
Live desktop checks stay in explicit targets below.

Production artifacts and lifetime fixtures build first. The lifetime and panel
preview group runs under a ten-second execution budget, then the remaining
contracts share five jobs. Cases using the same runtime control service stay
serial. After a failure, make waits for fixtures already running and returns
nonzero.

A test is one program in `tests/` calling one module's functions.
No test writes an image or report for later inspection.

A build installs mak4 when `build/.install-prefix` exists.
**AUTO_INSTALL=0** prevents that installation.

### Test execution budgets

**make test-performance AUTO_INSTALL=0** builds the own-process fixtures, then
checks these exact target combinations:

| Targets | Maximum wall time |
| --- | --- |
| `test-runtime-unload` | 5 seconds |
| `test-lifetimes test-panel-preview` | 10 seconds |
| `test-status-order-runtime test-window-events` | 2 seconds |
| `test-status-launch` | 0.10 seconds |

**make test-performance-live AUTO_INSTALL=0** builds the live fixtures, then
checks these targets with the installed panel running:

| Targets | Maximum wall time |
| --- | --- |
| `test-panel-reveal` (also `test-panel-fullscreen`) | 2 seconds |
| `test-live` | 20 seconds |

Budgets measure monotonic wall time. Compilation happens before the clock
starts; test setup, execution and cleanup remain inside the clock. A slow or
failed test returns nonzero. The runner waits for cleanup after an overrun.
No duration is averaged and no failure is retried into a pass.

The own-process budgets also apply during **make test**. Live budgets remain
in explicit live targets. **make test-time-budget** checks the budget runner's
successful completion, overrun rejection and preservation of child failures.

### Failures

A failed check prints the checked property.
The test then exits with a nonzero status.

A C test prints the file, the line and the failed expression:

```
tests/clock-line.c:42: width == 96
```

A test that includes `tests/check.h` prints one line for each check, then the totals:

```
== Clock
  PASS  the row fits in 600 points
  FAIL  menus start right after the tasks
        got 210, expected 204

Panel row: 1 passed, 1 failed
```

### Targets

- **make test**: Product boundary tests that need no live session.
  Manual checks run separately with **make test-manuals**.

- **make test-panel-row**, **make test-panel-preview**: Shared clock and row rendering and panel preview checks.
  A full run executes each fixture once. Arithmetic module targets run their
  own checks without repeating the panel content fixtures.

- **make test-lifetimes**: Runs runtime unload, server unload, folder watch, preview, status launch and
  panel process fixtures concurrently. Every fixture owns its files and processes.
  Runtime unload uses deferred windows that never appear on screen.
  Each runtime copy has a unique control-service name and is removed on exit.

- **make test-status-order-runtime**: Waits for exact tray metadata and restored native views with a three-second
  bound.

- **build/native-titles-test**: Preserves menu policy and actions across two retirement cycles and two menu
  changes per cycle.

- **make test-native-events**: Checks native key and mouse dispatch, forwarding and hook restoration
  in-process. The test opens no synthetic tracking menu.

- **make test-status-lifecycle**: Includes 128 custom-item creations with unique identities and no native
  backing or registration. Removing half preserves the remaining items;
  restoration keeps their original views and hidden visibility while removed
  items remain without windows. This covers the fixture views only.

- **make test-status-drawing**: Windowless tray pixels, forwarded clicks and restoration. Custom views
  also check right presses, pointer entry and exit and fractional scroll deltas,
  with scoped current-event delivery and restoration. Right presses preserve
  cell-to-view coordinates.

  Hidden items and withdrawn slots reject queued
  pointer presses and releases without invoking actions. Slot withdrawal cancels
  a held press, so a release after re-showing cannot activate the old gesture. No synthetic
  popup or popover is displayed. Popup placement and body-centering use
  **test-popup-anchor** and **test-popup-content** without ordering windows.

- **make test-manuals**: Checks the manuals in `man/` with mandoc.
  With quire and the Markdown sources, the target also compares the manuals with the sources.

- **make test-objc-free**: Rejects Objective-C metadata in converted runtime objects, which must remain
  unloadable. An unreadable object also fails the check.

- **make test-windowserver-replace**: Checks retirement requests across runtime replacement with temporary staging
  files and a disposable child in place of the injector.
  Explicit restore, new retirement settings and another server PID cannot
  replay stale settings. The fixture never contacts WindowServer.

### Live targets

- **make test-live**: Runs the windowless tray and menu-owner contracts beside a signed injection
  child. The menu owner publishes into an isolated host endpoint without
  creating preview panels. No test menu or popover appears on the desktop.
  The installed panel stays running.

- **make test-panel-integrated**: Reads the installed host and WindowServer. Every declared panel output must
  have its reported frame, current visibility and task, menu and tray allocation.
  No test host, app or window is launched.

- **make test-panel-fallback**: Runs the same installed-host checks and requires the current app to use the
  AX fallback, with no integrated menu layer. The test does not unload an
  owner's runtime to manufacture that state.

- **make test-panel-host**: Combines installed composition checks with the existing Mission Control
  fade test. The test never launches a second panel. Mission Control is live
  state and returns to its initial state.

- **make test-menu-layout**: Uses the windowless global-menu owner contract: exact published titles,
  enabled state, source identity, host action delivery, three-build replacement
  and withdrawal. Menu model, view, session and popup tests cover arithmetic
  and lifecycle without standalone menu preview windows.

- **make test-panel-source-reveal**: Checks zero retired title-source IDs, native policy and restoration in-process,
  then runs fullscreen reveal with the installed runtime. Discovery is paused
  on the validated watcher child when the PID record names its supervisor,
  and resumed only if the watcher birth identity still matches.

  Uses the existing fullscreen window whenever one is present; no new fullscreen
  fixture is created in that state. Otherwise creates a disposable fullscreen
  app and loads the installed runtime. A single
  pass checks active title retirement, no native title windows, intercepted
  source-ID requests, reveal, hide, toolbar hold and unchanged native height.
  The foreground app and cursor are restored; existing fullscreen state is kept.

  The existing toolbar point must stay inside the display and unchanged for
  ten samples before pointer movement. Output records the point, first hold
  loss, panel position and remaining observation time.

- **make test-panel-fade**: The Mission Control fade without native outputs.
  Run the target with the installed panel on.

- **make test-panel-retirement**: No `Menubar` output, no status window on screen, no Control Centre status
  window and the native clock retired.
  Run the target with the installed panel on.

- **make probe-***name*: A probe of one native routine.
  See [Terms](Terms).

### Panel scope

Visible integration checks use the installed panel. Unit checks own their
windowless models and never replace the host. Native event tests needing an
owned WindowServer window place the window outside every display.

The installed composition check verifies output identity, WindowServer frames,
current visibility and task, menu and tray allocation. The live retirement
census is still required to establish native producer retirement.

Menu and tray fixtures do not display synthetic popup menus or popovers.
Popup model, content and anchoring checks remain deterministic; a live action
check must start from a real installed-panel slot. Such unit results do not
prove every system control accepts every left and right click.

**make test-panel-reopen** presses the fixture task through the installed
panel accessibility tree. The dedicated app creates a normal window only
because reopening that app is the contract under test. No model or host is
constructed beside the installed panel.

### Live suites

**make test-panel-retirement** inspects the current retirement boundary
without creating a window or changing Spaces.
**make test-panel-retirement-complete** also rejects off-screen status windows
in every Space. A layer-25 window counts when its owner's status inventory lists
that window, since the layer alone does not identify a producer. An empty census
still needs separate producer recreation and restoration checks before
retirement can be accepted.

**make test-panel-command** measures three installed **mak4 0** and **mak4 1**
cycles against 500 ms per command and saves the command logs in `build/probe/`.
The test requires a running panel and restores the panel after each off attempt,
including a failed off command. Run the test after building and installing.
**make test-panel-startup** limits the cycles to **mak4 -p 0** and
**mak4 -p 1**, preserving the state of other modules.

`build/native-menu-geometry-probe` records the foreground application's
native menu bar and title bounds through accessibility.
Build with **make build/native-menu-geometry-probe AUTO_INSTALL=0**.
The probe prints the owner PID and geometry without menu text or activation.
Compare output before on and after off to check restored native menu geometry.
The probe requires accessibility access and a visible native menu bar.

A live suite can activate applications, open menus and start Mission Control.

1. Unlock the session.
2. Find a running panel with `pgrep -fl 'panel-items panel'`.
3. Run one suite at a time.
4. Restore the foreground and the state that the suite changed.

Only the user accepts live behavior.
A passed live suite is not an acceptance.

## Files

- `tests/`: One program for each test.

- `tests/check.h`: Check helpers that print PASS or FAIL.

- `build/probe/`: Output of the probes.

## Exit Status

**make test** exits with a nonzero status when a test fails.

## Examples

Run the tests without an installation:

```
make test AUTO_INSTALL=0
```

Run one suite:

```
make test-panel-host AUTO_INSTALL=0
```

## See Also

- [Getting Started](Getting-Started)
- [Implementation](Implementation)
- [Runtime Failures](Runtime-Failures)

## Caveats

A passed test does not show that a native producer is retired.
