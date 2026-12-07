Performance constraints and measurement commands.

**mak4** keeps **mak4 1** and **mak4 0** within a 500 ms budget.
Drawing and reveal frames avoid file reads, window enumeration and surface
rebuilds.
Run **make test AUTO_INSTALL=0** for offline safeguards, or
**make test-panel-startup** to time live panel cycles.

Drawing uses cached artwork and text; no file reads, application queries or global
window enumeration belong in drawing or per-frame reveal updates.

Panel coverage takes a shared snapshot on window, application, Space and display
events. Reveal frames use scheduleRevealMeasure rather than scheduleMeasure;
windowSnapshots reports actual coverage snapshots. AX move and resize observations
and the Plasma touch debounce drive docking without polling.

Background opacity uses Core Animation and cached translucent and solid frames.
Unchanged targets preserve the existing animation. Docking animation must reuse
background windows and stretch artwork instead of rebuilding surfaces per frame.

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

Mask compaction intersects constant spans with contiguous row reads. Exact
pixel reconstruction, padded rows and row-dependent cap widths are checked by
**make test-raster-stretch**. Uniform frame centers use the
[frame-piece classifier](../Library/Frame-Piece.md).

The WindowServer runtime retires native outputs and leaves panel artwork to
the panel host. Runtime replacement replays the recorded retirement settings.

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
startup, WindowServer staging and **mak4-hash**. Runtime MD5 names and
WindowServer's truncated SHA-256 names retain their existing formats.
The controller hashes window-button builds directly. A watcher upgrade
prepares its replacement plist before stopping the old service once.

**make test-digest** checks known MD5 and SHA-256 vectors, reads across
buffer boundaries, descriptor ownership, stream offsets and unchanged
output on read failure.

### Object lookups

Literal dictionary lookups in `src/objc.h` borrow constant keys for the call.
Dynamic lookup keys and stored keys use autoreleased strings.
**make test-object-lookup** checks allocation counts, nil receivers,
dynamic keys and stored-key lifetime.

`scripts/object-lookup-probe.c` measures one million literal-key lookups,
draining an autorelease pool every 100 calls.

```
cc -std=c99 -O2 scripts/object-lookup-probe.c \
    -framework CoreFoundation -lobjc -o build/probe/object-lookup-probe
build/probe/object-lookup-probe
```

### Source layout snapshots

`scripts/layout-snapshot-probe.c` measures 100,000 creation and release cycles
and 100,000 equal comparisons of 16 placements. The comparison uses a
separately allocated equal layout. Measure both operations when changing the
[source-layout snapshot](../Library/Source-Layout.md); unchanged layouts compare
without creating a snapshot.

```
cc -std=c99 -O2 scripts/layout-snapshot-probe.c \
    src/panel/source-layout-state.c -framework CoreFoundation \
    -o build/probe/layout-snapshot-probe
build/probe/layout-snapshot-probe
```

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

**make test-panel-command** measures three installed cycles with a monotonic
clock and fails if any complete command exceeds the budget or returns an error.
The test requires the installed panel to be running, restores the panel after each off
attempt, and saves each command's output under `build/probe/panel-command.*`.
Authentication remains included in the whole-command measurement; report
password-entry time separately when a prompt occurs.

**make test-panel-startup** measures three installed **mak4 -p 0** and
**mak4 -p 1** cycles with the same whole-command clock and budget.
Other modules keep their current state. This check covers panel startup only.

## See Also

- [Getting Started](Getting-Started.md)
- [Panel](Panel.md)
- [Panel Rasters](Panel-Rasters.md)
- [Tests](../Tools/Tests.md)
