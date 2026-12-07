Panel and menu-bar failure recovery contracts.

When startup, transport, rendering or hook replacement fails, **mak4** keeps
working state intact and rolls back partial changes.
Run **make test AUTO_INSTALL=0** to check these contracts offline.
Remaining retirement stages live in [Status Items](Status-Items.md#stages).

## Panel and startup

- **`src/mak4.c` (startup failure)**: Global Menu setup runs independently of
  status adoption.
  Startup joins every job before rollback so a delayed watcher cannot start
  after restoration.
  Transport acknowledgement starts owner setup; missing final readiness fails
  startup without publishing a PID.

- **`status-canvas.c` (bitmap clearing)**: CoreGraphics clears pixel bytes and
  detaches snapshots before drawing.
  Direct buffer writes clear only row padding; published IOSurfaces stay
  immutable.

- **`tray-metrics.c`, `tray-grid.c` (tray cells)**: Status owners and the panel
  share C row and cell metrics.
  The panel normalizes each content width once and reuses that width during
  column placement.

- **`window-moves.c` (window notices)**: One AX observer per regular app
  registers six window notifications off the main thread.
  Cancellation removes the run-loop source immediately, and pending
  registrations retain their record until main-queue completion.

- **`panel-geometry.c`, `panel-appearance.c` (layout and policy)**: One C
  module computes frames, borders, popup anchors, shadow crops and animation
  easing.
  Task and preview caches link only into panel consumers, not menu injection
  libraries.

## Rendering and caches

- **`task-badge.c`, `task-geometry.c` (task badges)**: Each button owns one
  badge layout, text line and three immutable rounded paths.
  Failed preparation preserves the current layout; absent labels or icon boxes
  below 16 pt clear the layout.

- **`badge-text.c` (badge text)**: Copies mutable labels before caching and
  reuses formatted text when label and locale match.
  Locale changes rebuild the formatter; empty labels and destruction release
  the cache.

- **`clock-renderer.c`, `clock-layout.c` (clock)**: Locale, timezone and wake
  events clear formatters before rebuilding once for both labels.
  Destroy releases text, formatters, font and foreground references.

- **`tray-art.c` (artwork cache)**: Root changes clear cached images while
  retained caller references stay valid.
  Missing images and failed highlights are never cached.

## Status transport and hosting

- **`status.c`, `tray-layout.c` (metadata)**: Saved positions, item identities
  and arrival order determine tray order; metadata without numeric length is
  ignored.

- **`status.c`, `status-pixels.c` (unavailable transport)**: Keep native
  construction when no capability or named receiver is available; never cache
  receiver absence as a permanent refusal.

- **`status-transport.c`, `status-offer.c` (capability replacement)**: Failed
  handshakes preserve the active session; authenticated enrollment commits
  before publication.
  Host entries verify process birth and pixel return capabilities; bound owners
  reject legacy control after disconnect.

- **`status-transport.c`, `source-layout.c` (full control queue)**: Keep
  uncommitted placement and coalesce one geometry retry against the current
  endpoint without replaying input.
  Deferred frame-rejection commands invalidate all owner frames on recovery.

- **`status-view.c`, `status.c` (render exceptions)**: Objective-C exceptions
  return no surface, unwind locks and guards, and let remaining items publish.

- **`status.c`, `status-registration.c` (window closure)**: Record removed
  items weakly before unhosting and order windows out afterward so retained
  windows cannot readopt items.

- **`filter-chain.c`, `src/menubar/kawase.c` (blur fallback)**: Skip trailing
  colour nodes only after replacement succeeds; chains with leading colour
  nodes keep QuartzCore's pipeline.

## Runtime hooks and recovery

- **`panel-host.c` (pixel receiver shutdown)**: The Mach dispatch source owns
  receive-right cleanup via its cancel handler; stop clears the port field
  without destroying a registered right.

- **`status-pixels.c` (return capability)**: Successful receives transfer one
  send right when requested; failed sends reclaim pseudo-receive reply rights
  while keeping the owner's receive right.

- **`status.c`, `status-transport.c` (raster retry)**: Dirty content schedules
  one layout pass; queue pressure retries after 20 ms.
  Successful delivery clears dirty state; restoration and discovery cancel
  queued retries.

- **`status-registration.c` (chained wrappers)**: Unhook clears saved methods
  only when removal is direct, preserving predecessors when later wrappers
  chain through.

- **`bar.c`, `status.c` (runtime replacement)**: New builds retire the current
  owner before applying configuration; failed status restoration keeps the
  working owner and refuses replacement.
  `src/menubar/command-reply.c` stores caller replies in Foundation thread
  storage.

- **`server-menu-status.c` (image replacement)**: Replacement images initialize
  their own continuation and callbacks and repoint the existing jump.

- **`status-record.c`, `panel-host.c` (owner exit)**: Exit removes matching
  PIDs from `status.pids`; injection completion checks process birth time so
  recycled PIDs never inherit stale results.

## Caches and layout

- **`panel-background.c` (artwork failure)**: Select zero blur for the failed
  screen without mutating configured strength for other screens.

- **`raster-cache.c` (eviction)**: Oversized images and key-allocation failures
  return uncached images and keep existing entries intact.

- **`raster-stretch.c` (mask compaction)**: Unsupported formats or nonuniform
  centers keep the full original image; held masks stay immutable.

- **`task-theme.c`, `presentation-cache.c` (task artwork)**: Failed renders
  stay uncached; frame-wrapper updates commit images and key atomically.

- **`source-layout.c`, `source-layout-state.c` (placement)**: Commit only after
  delivery if the generation survives; prune withdrawn ports and retry
  uncommitted placement on later events.

- **`composition-cache.c` (reveal and children)**: Invalid reveal input keeps
  the window; equal frame and visibility skip anchor publication.

## Verification

Run **make test AUTO_INSTALL=0** for filter-chain, status-record, wrapper,
windowless-render and receiver-cancellation checks.
Run **make probe-kawase-hook AUTO_INSTALL=0** to compare the QuartzCore hook
against stock rendering and the KWin model.

## Files

`src/menubar/status.c`, `src/menubar/status-view.c`,
`src/menubar/status-registration.c`, `src/menubar/filter-chain.c`,
`src/menubar/server-menu-status.c`, `src/menubar/kawase.c`,
`src/menubar/panel-background.c`, `src/panel/panel-host.c`,
`src/panel/host-state.c`, `src/panel/status-record.c`.

## See Also

- [Blur](Blur.md)
- [Getting Started](Getting-Started.md)
- [Implementation](Implementation.md)
- [Status Items](Status-Items.md)
- [remaining work](../../todo/README.md)
