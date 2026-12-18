Panel and menu-bar failure recovery contracts.

When startup, transport, rendering or hook replacement fails, **mkd** keeps
working state intact and rolls back partial changes.
Run **make test** to check these contracts offline.
Remaining retirement stages live in [Status Items](Status-Items.md#stages).

## Panel and startup

- **`src/mkd.c` (startup failure)**: Global Menu setup runs independently of
  status adoption.
  Startup joins every job before rollback so a delayed watcher cannot start
  after restoration.
  Transport acknowledgement starts owner setup; missing final readiness fails
  startup without publishing a PID.

- **`src/menubar/status-render.c` (bitmap clearing)**: CoreGraphics clears pixel bytes and
  detaches snapshots before drawing.
  Direct buffer writes clear only row padding; published IOSurfaces stay
  immutable.

- **`src/panel/tray-grid.c` (tray cells)**: Status owners and the panel
  share C row and cell metrics.
  The panel normalizes each content width once and reuses that width during
  column placement.

- **`src/panel/window-events.c` (window notices)**: One AX observer per regular app
  registers six window notifications off the main thread.
  Cancellation removes the run-loop source immediately, and pending
  registrations retain their record until main-queue completion.

- **`src/menubar/surface.c` (layout and policy)**: Computes
  frames, borders, popup anchors, shadow crops and animation easing.
  Task and preview caches link only into panel consumers, not menu injection
  libraries.

## Rendering and caches

- **`src/panel/icon-task-manager.c` (Icon-Only Task Manager badges)**: Each button owns one
  badge layout, text line and three immutable rounded paths.
  Failed preparation preserves the current layout; absent labels or icon boxes
  below 16 pt clear the layout.
  Mutable labels are copied before caching and reused when label and locale match.

- **`src/panel/clock.c` (Digital Clock)**: Locale, timezone and wake
  events clear formatters before rebuilding once for both labels.
  Destroy releases text, formatters, font and foreground references.

- **`src/panel/tray-grid.c` (artwork cache)**: Root changes clear cached images while
  retained caller references stay valid.
  Missing images and failed highlights are never cached.

## Status transport and hosting

- **`src/menubar/status.c`, `src/panel/tray-layout.c` (metadata)**: Saved positions, item identities
  and arrival order determine tray order; metadata without numeric length is
  ignored.

- **`src/menubar/status.c`, `src/menubar/status-render.c` (unavailable transport)**: Keep native
  construction when no capability or named receiver is available; never cache
  receiver absence as a permanent refusal.

- **`src/menubar/status-transport.c` (capability replacement)**: Failed
  handshakes preserve the active session; authenticated enrollment commits
  before publication.
  Host entries verify process birth and pixel return capabilities; bound owners
  reject legacy control after disconnect.

- **`src/menubar/status-transport.c`, `src/panel/tray-item-view.c` (full control queue)**: Keep
  uncommitted placement and coalesce one geometry retry against the current
  endpoint without replaying input.
  Deferred frame-rejection commands invalidate all owner frames on recovery.

- **`src/menubar/status-render.c`, `src/menubar/status.c` (render exceptions)**: Objective-C exceptions
  return no surface, unwind locks and guards, and let remaining items publish.

- **`src/menubar/status.c`, `src/menubar/status-lifecycle.c` (window closure)**: Record removed
  items weakly before unhosting and order windows out afterward so retained
  windows cannot readopt items.

- **`src/menubar/kawase.c` (blur fallback)**: Skip trailing
  colour nodes only after replacement succeeds; chains with leading colour
  nodes keep QuartzCore's pipeline.

## Runtime hooks and recovery

- **`src/panel/panel-host.c` (pixel receiver shutdown)**: The Mach dispatch source owns
  receive-right cleanup via its cancel handler; stop clears the port field
  without destroying a registered right.

- **`src/menubar/status-render.c` (return capability)**: Successful receives transfer one
  send right when requested; failed sends reclaim pseudo-receive reply rights
  while keeping the owner's receive right.

- **`src/menubar/status.c`, `src/menubar/status-transport.c` (raster retry)**: Dirty content schedules
  one layout pass; queue pressure retries after 20 ms.
  Successful delivery clears dirty state; restoration and discovery cancel
  queued retries.

- **`src/menubar/status-lifecycle.c` (chained wrappers)**: Unhook clears saved methods
  only when removal is direct, preserving predecessors when later wrappers
  chain through.

- **`src/menubar/status.c` (runtime replacement)**: New builds retire the current
  owner before applying configuration; failed status restoration keeps the
  working owner and refuses replacement.
  `src/menubar/command-reply.h` (`src/menubar/menubar-ipc.c`) stores caller replies in Foundation thread
  storage.

- **`src/menubar/server-sky.c` (image replacement)**: Replacement images initialize
  their own continuation and callbacks and repoint the existing jump.

- **`src/panel/status-launch.c`, `src/panel/panel-host.c` (owner exit)**: Exit removes matching
  PIDs from `status.pids`; injection completion checks process birth time so
  recycled PIDs never inherit stale results.

## Caches and layout

- **`src/menubar/panel-background.c` (artwork failure)**: Select zero blur for the failed
  screen without mutating configured strength for other screens.

- **`src/menubar/surface.c` (eviction)**: Oversized images and key-allocation failures
  return uncached images and keep existing entries intact.

- **`src/menubar/panel-background.c` (mask compaction)**: Unsupported formats or nonuniform
  centers keep the full original image; held masks stay immutable.

- **`src/panel/icon-task-manager.c`, `src/panel/presentation-cache.h` (Icon-Only Task Manager artwork)**: Failed renders
  stay uncached; frame-wrapper updates commit images and key atomically.

- **`src/panel/tray-item-view.c`, `src/panel/source-layout-state.h` (placement)**: Commit only after
  delivery if the generation survives; prune withdrawn ports and retry
  uncommitted placement on later events.

- **`src/panel/tray-item-view.c` (reveal and children)**: Invalid reveal input keeps
  the window; equal frame and visibility skip anchor publication.

## Verification

Run **make test** for filter-chain, status-record, wrapper,
windowless-render and receiver-cancellation checks.
Run **make test-panel-ui** (`tests/panel-gpu.c`) to compare QuartzCore GPU
composition against the KWin backdrop pipeline.

## Files

`src/menubar/status.c`, `src/menubar/status-render.c`,
`src/menubar/status-lifecycle.c`, `src/menubar/server-sky.c`,
`src/menubar/kawase.c`, `src/menubar/panel-background.c`,
`src/menubar/surface.c`, `src/panel/panel-host.c`,
`src/panel/host-state.c`, `src/panel/status-launch.c`.

## See Also

- [Blur](Blur.md)
- [Getting Started](Getting-Started.md)
- [Implementation](Implementation.md)
- [Status Items](Status-Items.md)
- [remaining work](../todo/README.md)
