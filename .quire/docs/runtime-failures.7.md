panel and menu-bar failure recovery contracts

These contracts apply to the current migration paths, including windowless
items and the remaining hosted sources. These contracts do not establish native menu-bar
retirement; the remaining stages are in [status items](status-items.7.md#stages).

`src/mak4.c`: panel startup failure
: Global Menu setup runs independently of status adoption. Startup joins every
job before rollback, so a delayed watcher cannot start after restoration.
A transport acknowledgement starts owner setup; final readiness publishes the
PID. Missing final readiness fails startup.

`status-canvas.c`: bitmap clearing
: CoreGraphics clears pixel bytes and detaches image snapshots before drawing.
Direct buffer writes clear only row padding, preserving full-buffer comparisons
without clearing each pixel twice. Published IOSurfaces remain immutable.

`tray-metrics.c`, `tray-grid.c`: tray cells
: Status owners and the panel use the same C row and cell metrics.
Status injection links only the metrics object. The panel allocator normalizes
each content width once and reuses that width during column placement.

`window-moves.c`: application window notices
: The host selects regular applications; the C watcher owns one AX observer
per process and registers six window notifications off the main thread.
Cancellation removes the run-loop source immediately and clears the owner.
A pending registration retains its record until main-queue completion, so
notices cannot call a destroyed host. Callback teardown may destroy its owner.

`panel-geometry.c`: layout, shadows and floating animation
: One C module computes window and content frames, enabled borders, popup
anchors and shadow tile crops. Each panel owns its animation state; a reversal
starts at the current value and uses the shared appearance easing function.
Callers use C structs directly. Configuration starts from shared defaults;
the host initializes and resets its animation values explicitly.

`panel-appearance.c`: panel appearance policy
: The C module resolves opacity and floating state from the mode, coverage,
compositing and applet settings. Task model, theme, presentation and preview caches link only
into panel consumers; menu injection libraries omit these caches.

`task-badge.c`, `task-geometry.c`: task badge rendering
: Each button owns one badge layout, its text line and three immutable rounded paths.
Repaints reuse the paths; cleanup releases the line and paths together.
Failed preparation preserves the current layout and retries on a later draw.
An absent label or an icon box shorter than 16 points clears the layout.

`badge-text.c`: task badge text
: Each task button owns its label snapshot, formatted text and number formatter.
Unchanged labels and locales reuse the same text without number formatting.
Locale changes rebuild the formatter; empty labels and button destruction release the cache.
Mutable labels are copied before caching, so later changes cannot suppress an update.

`clock-renderer.c`, `clock-layout.c`: clock ownership
: Each renderer owns its date formatters, text lines, font and foreground references.
Locale, timezone and wake events clear that renderer's formatters before rebuilding.
A build reads the current locale and timezone once for both labels.
Clear releases text and formatting caches; destroy also releases font and foreground references.
Layout and drawing use the same compact clock geometry in every consumer.

`tray-art.c`: artwork cache
: Native icon views and panel cells use the same image cache.
A root change clears cached images; callers that retain images keep valid references.
Missing images are not cached and can load on a later request.
A failed highlight returns the plain icon without caching the failed variant.

`status.mm`, `tray-layout.m`: tray metadata
: Each item supplies its content length; the host owns grid geometry.
Saved positions determine order, followed by item identities and arrival order for ties.
Metadata without a numeric content length is ignored.

`status.mm`, `status-pixels.c`: unavailable owner transport
: Keep native construction when there is no live capability and the named control and pixel pair is unavailable. Do not cache receiver absence as a sandbox refusal; a later configuration can admit the receiver and convert items.

`status-transport.c`, `status-offer.c`: capability replacement
: Keep the current owner session when a new handshake fails. Commit authenticated enrollment before allowing publication. Release the controller's borrowed task right independently of the session's retained reference. Host entries check process birth and pixel return capabilities; owner exit and restoration release those capabilities.
Bound owners reject legacy control after disconnection and wait for a new capability.

`status-transport.c`, `source-layout.m`: full owner control queue
: Preserve uncommitted placement state and coalesce a retry against the current endpoint. Recompute geometry instead of replaying input. Deferred frame-rejection commands invalidate all owner frames once delivery recovers. Delayed work owns its host and send-right references and ignores stopped hosts or replaced endpoints.

`status-view.m`, `status.mm`: raster render exceptions
: Preparation and rendering return no surface on an Objective-C exception. Surface locks and rendering guards unwind, layout publishes the other items and clears its active flag.

`status.c`, `status-registration.c`: native window closure
: Plain buttons, custom rasters and hosted sources share a handler. Record the removed item weakly before unhosting and order the window out afterward; a retained window cannot readopt the same item.

`filter-chain.c`, `src/menubar/kawase.c`: refused blur replacement
: Skip later colour nodes only after replacement succeeds. Start each chain without a committed replacement. Chains with colour nodes before the Gaussian retain the native pipeline.

`panel-host.m`: status-pixel receiver shutdown
: The Mach dispatch source owns receive-right cleanup through its cancel handler. Stop clears the host's port field; stop and deallocation cancel without destroying a registered receive right.

`status-pixels.c`: optional pixel return capability
: Successful receives transfer one send right when requested; otherwise message cleanup releases the send right. Failed sends reclaim the made reply right returned by pseudo-receive while preserving the owner's receive right. Failed receives clear all requested outputs.

`status.c`, `status-transport.c`: raster failure followed by a content change
: Dirty content schedules a layout pass; the layout-pending flag deduplicates scheduling. Queue pressure schedules one local retry after 20 ms.
Successful delivery clears dirty state; later layout passes do not render unchanged content.
Restoration and host discovery cancel queued retries before replacing the session.

`status-registration.c`: chained method wrappers
: Unhook clears the saved method only when its implementation can be removed directly. If a later wrapper still chains through the implementation, preserve the original predecessor across rehook.

`bar.c`, `status.c`: owner runtime replacement
: A shared ownership slot identifies the current build.
A new build retires that owner before applying its configuration.
`src/menubar/command-reply.c` keeps caller replies in Foundation thread storage,
without C++ thread-local destructors.
Failed status restoration retains the working owner and refuses replacement.

`server-menu-status.c`: runtime image replacement
: A matching jump prefix alone does not identify this image's hook. A replacement image initializes its own continuation and callbacks and repoints the existing jump to its own entry.

`status-record.c`, `panel-host.m`: status-owner exit
: Exit removes every matching PID from `status.pids`, preserving other owners. An injection completion checks the owner's birth time before appending, so a recycled PID cannot inherit an older task's result.

`panel-background.m`: per-screen artwork failure
: Select zero blur for the failed screen without mutating the configured strength used by later screens.

`raster-cache.c`: admission failure, eviction or clear
: Oversized images and key-allocation failures leave existing entries intact and return the rendered image uncached. Only admitted cache references are released by eviction or clear; caller and layer references stay valid. A later request can retry admission.

`raster-stretch.c`, `mask-image.m`: mask cannot compact
: Unsupported formats, nonuniform middle pixels or failed compact-image creation retain the original image with its full size. Only a compact result receives stretch caps. Cached and held images are immutable; clear cannot invalidate a mask held by the effect view.

`task-theme.c`, `presentation-cache.m`: task artwork update failure
: Failed renders do not enter the image cache. Frame-wrapper preparation commits both images and their key together; invalid geometry or an exception preserves the old pair for retry on a later layout. Cache eviction or clear leaves images held by buttons valid. Removed buttons retain their disabled-action contract.

`source-layout.m`, `source-layout-state.c`: placement delivery failure or cancellation
: Compare all fields before serialization. Allocation failure preserves committed state. Commit only after successful delivery and only if the generation survives the send. Prune withdrawn ports; a later event retries an uncommitted placement without an idle timer.

`composition-cache.m`: reveal or child replacement
: Invalid reveal input preserves the window. Equal frame and visibility returns no change, so no anchor publication is required. Cleanup drops indexed children without removing a view that belongs to another parent.


The C modules own process-record maintenance and filter-chain decisions.
Objective-C owns AppKit rendering and registration. Existing C++ files retain
only the small integration edits needed by these contracts.

### Verification

`make test AUTO_INSTALL=0` includes the filter-chain state test, status-record
test, registration-wrapper fixture, windowless render recovery and panel
receiver cancellation checks. Tests use their own items and isolated transport
channels. `make probe-kawase-hook AUTO_INSTALL=0` compares the actual admitted
QuartzCore hook with stock rendering for a refused nonuniform transform and
with the KWin model for accepted captures.

The height ledger, replacement-image jump target and independent screen
strength selection also require source inspection. Own-process graphics tests
do not reproduce a physical display disconnect or a WindowServer image reload.

## FILES

`src/menubar/status.c`, `src/menubar/status-view.c`,
`src/menubar/status-registration.c`, `src/menubar/filter-chain.c`,
`src/menubar/server-menu-status.c`,
`src/menubar/kawase.c`, `src/menubar/panel-background.m`,
`src/panel/panel-host.m`, `src/panel/host-state.c`, `src/panel/status-record.c`.

## SEE ALSO

blur(7), [architecture](implementation.7.md),
[remaining work](../work/README.md).
