Performance constraints and measurement commands.

**mak4** keeps **mak4 1** and **mak4 0** within a 500 ms budget.
Drawing and reveal frames avoid file reads, window enumeration and surface
rebuilds.
Run **make test AUTO_INSTALL=0** for offline safeguards, or
**make test-performance AUTO_INSTALL=0** to check timed test-suite budgets.

Drawing uses cached artwork and text; no file reads, application queries or global
window enumeration belong in drawing or per-frame reveal updates.

Panel coverage takes a shared snapshot on window, application, Space and display
events. Reveal frames use scheduleRevealMeasure rather than scheduleMeasure;
windowSnapshots reports actual coverage snapshots. AX move and resize observations
and the Plasma touch debounce drive docking without polling.

### Panel rendering and assets

Background opacity uses Core Animation, lazy opaque assets (skipped in translucent mode), and dual-gated `CABackdropLayer` disabling via `mak4_panel_bg_set_visible`.
Unchanged targets preserve the existing animation. Docking animation must reuse
background windows and stretch artwork instead of rebuilding surfaces per frame.
`MAK4AXMenuView` (`fallback`) views allocate lazily per Space window only when a
remote menu target or AX fallback owner requires a title view.

Task views share immutable artwork and icon caches. Workspace/preference events
coalesce updates; unchanged snapshots preserve existing views. Bookmark resolution
is cached and refreshed only for relevant model changes or explicit actions.

Folder previews use four workers, directory-level FSEvents and a bounded image
cache. Clock timers align with the next minute and are disabled when unused.

Clock, badge and tray labels share Core Text line construction in
`src/text-line.h`. Callers retain their sizing and colour rules and own the
returned lines. The clock cache and prepared badge geometry remain independent.

Status source hosts keep layout active for gesture correctness; do not freeze an
interactive host as a rendering optimization.

Pixel publication shares one C implementation for named and capability
endpoints. Equal surface identity avoids geometry queries and buffer comparison.
Capability endpoints remain validated before unchanged-frame suppression.
Only successful sends replace the retained current frame; queue pressure keeps
the current frame and endpoint for retry.

[Space front discovery](../Library/Space-Fronts.md) caches owner policy within
one startup scan and stops once every target has a front. Known fronts
require no window snapshot.

Mask compaction intersects constant spans and collapses identical rows or columns.
`src/dock/frame.c` stores `mask-*` pieces as 8-bit `kCGImageAlphaOnly` bitmaps, using height at least 2 when width exceeds 1.
Stretch masks in `src/menubar/surface.c` also collapse uniform columns and rows.
Exact pixel reconstruction, padded rows and row-dependent cap widths are checked in
`tests/panel-background.c`. Uniform frame centers use the
[frame-piece classifier](../Library/Frame-Piece.md).

`cpanel()` in `src/menubar/owner-ctl.c` streams theme hashes and cache verification with 16 KB stack buffers instead of loading whole files.
`src/mak4.c` passes `MAK4_MENU_INITIALIZED=1` to skip redundant initial injections
in `menubar-bar`.

The WindowServer runtime retires native outputs and drops capture scale to `0.5x` on HiDPI displays when `NoiseStrength` is 0.
`src/menubar/kawase.c` reuses `MTLRenderPassDescriptor` objects and backward-cone dilated scissors, leaving panel artwork to the panel host.
Runtime replacement replays the recorded retirement settings.

### Measurements

The controller records job peak RSS through wait4, without a measurement
subprocess. Root commands also contribute their peak through the broker.

`MAK4_PROFILE_PANEL=1` logs background, content, remote, display and commit durations;
`panel -s` reports animationFrames and animationMaxMs. These are own-process
timings, not whole-desktop measurements.

Run `make test` for functional safeguards. Record the machine, scenario and
sample count with a measurement. A short idle observation or synthetic click
fixture does not establish whole-desktop performance.

`MAK4_TIMING=1` also records capability preparation and binding durations in
the status-owner log. Module jobs with `MAK4_PARTS` set write separate
`panel-icons.time`, `panel-transport.time` and `panel-status.time` records.
These isolate icon setup, host transport readiness and status adoption.

Both **mak4 0** and **mak4 1** have a 500 ms budget.

### File fingerprints

`src/digest.h` shares streaming hashes between the controller, panel Dock
startup, WindowServer staging and cache keys. Runtime MD5 names and
WindowServer's truncated SHA-256 names retain their existing formats.
The controller hashes window-button builds directly. A watcher upgrade
prepares its replacement plist before stopping the old service once.

Literal dictionary lookups in `src/objc.h` borrow constant keys for the call.
Dynamic lookup keys and stored keys use autoreleased strings.

### Startup

Panel startup reads height, displays, background and blur in one
**panel-items server-settings** process. The configuration is parsed once;
WindowServer setup, Global Menu initialization and host startup run concurrently.

The controller checks running owners and waits for relaunched owners through
the C process-table reader. These lookups exclude other users and zombies
and start no interpreter.

Status adoption waits for the host run loop to service its registered transport,
WindowServer setup and icon updates. Registration alone cannot acknowledge
transport readiness while synchronous host setup still blocks capability handshakes.

The C readiness module queues transport acknowledgement onto the main run loop
and keeps final readiness after that acknowledgement. Owner setup overlaps the remaining host preparation. Startup
joins every job, including final host readiness and the Global Menu watcher,
before returning success or restoring the panel after a failure.

Initial status adoption owns owner configuration while the host defers recovery.
One controller stages the runtime and artwork once for an explicit PID batch.
The C owner-batch module validates the entire list before starting concurrent
applications and joins every callback before reporting partial failure.
The restore record includes every attempted owner, so rollback also reaches
owners configured before another owner failed.

A per-process completion notification releases recovery after initial adoption joins
its controllers. Controller exit also releases recovery; a process-lifetime check
rejects a reused PID. Final host readiness waits for both Dock setup and this
initial status pass.

Failed readiness first terminates the owned supervisor and allows 250 ms for
child reaping. Unresponsive processes retain the group-wide forced termination
fallback; the launcher reaps its direct child before returning failure.

Control Centre and input-agent icon changes run concurrently. The command waits
for both owners before recording the selected icons and reporting success.

**make test-performance AUTO_INSTALL=0** verifies own-process runtime-unload,
lifetime, preview and status-launch execution budgets.
**make test-performance-live AUTO_INSTALL=0** verifies live fullscreen reveal
and live menu and injection tests within their time budgets.
**luajit scripts/bench-mak4.lua** benchmarks native **mak4 0** against active **mak4 1** footprint, CPU, wakeups, and toggle latency.
The benchmark tracks `MenuBarAgent`, `DockHelper`, and `TextInputMenuAgent` alongside core system processes.

## See Also

- [Getting Started](Getting-Started.md)
- [Panel](Panel.md)
- [Panel Rasters](Panel-Rasters.md)
- [Tests](../Tools/Tests.md)
