# MAK4-RUNTIME-FAILURES(7)

## NAME

mak4-runtime-failures - panel and menu-bar failure recovery contracts

## DESCRIPTION

These contracts apply to the current migration paths, including windowless
items and the remaining hosted sources. They do not establish native menu-bar
retirement; the remaining stages are in [status items](STATUS_ITEMS.md#stages).

| Path | Required failure behaviour |
|---|---|
| `status.mm`, `status-pixels.c`: unavailable owner transport | Keep native construction when there is no live capability and the named control/pixel pair is unavailable. Do not cache receiver absence as a sandbox refusal; a later configuration can admit the receiver and convert items. |
| `status-transport.c`, `status-offer.c`: capability replacement | Keep the current owner session when a new handshake fails. Commit authenticated enrollment before allowing publication. Release the controller's borrowed task right independently of the session's retained reference. Host entries check process birth and pixel return capabilities; owner exit and restoration release them. |
| `status-transport.c`, `source-layout.m`: full owner control queue | Preserve uncommitted placement state and coalesce a retry against the current endpoint. Recompute geometry instead of replaying input. Deferred frame-rejection commands invalidate all owner frames once delivery recovers. Delayed work owns its host and send-right references and ignores stopped hosts or replaced endpoints. |
| `status-view.m`, `status.mm`: raster render exceptions | Preparation and rendering return no surface on an Objective-C exception. Surface locks and rendering guards unwind, layout publishes the other items and clears its active flag. |
| `server-height.hpp`: successive height requests | Retain overrides for omitted displays. Record each admitted override before writing its height; a rejected display or a later exception cannot erase earlier writes. Restore notifies every tracked display. |
| `status.mm`, `status-registration.m`: native window closure | Plain buttons, custom rasters and hosted sources share a handler. Record the removed item weakly before unhosting and order the window out afterward; a retained window cannot readopt the same item. |
| `filter-chain.c`, `server-kawase.mm`: refused blur replacement | Skip later colour nodes only after replacement succeeds. Start each chain without a committed replacement. Chains with colour nodes before the Gaussian retain the native pipeline. |
| `panel-host.mm`: status-pixel receiver shutdown | The Mach dispatch source owns receive-right cleanup through its cancel handler. Stop clears the host's port field; stop and deallocation cancel without destroying a registered receive right. |
| `status-pixels.c`: optional pixel return capability | Successful receives transfer one send right when requested; otherwise message cleanup releases it. Failed sends reclaim the made reply right returned by pseudo-receive while preserving the owner's receive right. Failed receives clear all requested outputs. |
| `status.mm`: raster failure followed by a content change | Dirty means pixels still need rendering. The separate layout-pending flag deduplicates scheduling. Every content change schedules a pass, including when rendering or a non-timeout send previously failed. Queue pressure retains the receiver-ready handshake; idle failure causes no polling loop. |
| `status-registration.m`: chained method wrappers | Unhook clears the saved method only when its implementation can be removed directly. If a later wrapper still chains through it, preserve the original predecessor across rehook. |
| `server-menu-status.hpp`: runtime image replacement | A matching jump prefix alone does not identify this image's hook. A replacement image initializes its own continuation and callbacks and repoints the existing jump to its own entry. |
| `status-record.c`, `panel-host.mm`: status-owner exit | Exit removes every matching PID from `status.pids`, preserving other owners. An injection completion checks the owner's birth time before appending, so a recycled PID cannot inherit an older task's result. |
| `panel-background.hpp`: per-screen artwork failure | Select zero blur for the failed screen without mutating the configured strength used by later screens. |
| `raster-cache.c`: admission failure, eviction or clear | Oversized images and key-allocation failures leave existing entries intact and return the rendered image uncached. Only admitted cache references are released by eviction/clear; caller and layer references stay valid. A later request can retry admission. |
| `raster-stretch.c`, `mask-image.m`: mask cannot compact | Unsupported formats, nonuniform middle pixels or failed compact-image creation retain the original image with its full size. Only a compact result receives stretch caps. Cached/held images are immutable; clear cannot invalidate a mask held by the effect view. |
| `task-theme.c`, `presentation-cache.m`: task artwork update failure | Failed renders do not enter the image cache. Frame-wrapper preparation commits both images and their key together; invalid geometry or an exception preserves the old pair for retry on a later layout. Cache eviction/clear leaves images held by buttons valid. Removed buttons retain their disabled-action contract. |
| `menu-signal.c`: absent or replaced host endpoint | Retain a valid remote endpoint and reusable buffer; failed sends release both for a later event to reconnect. Runtime restoration clears them after disabling callbacks. No reveal amount or owner geometry is transmitted. |
| `source-layout.m`, `source-layout-state.c`: placement delivery failure or cancellation | Compare all fields before serialization. Allocation failure preserves committed state. Commit only after successful delivery and only if the generation survives the send. Prune withdrawn ports; a later event retries an uncommitted placement without an idle timer. |
| `composition-cache.m`: reveal or child replacement | Invalid reveal input preserves the window. Equal frame/visibility returns no change, so no anchor publication is required. Cleanup drops indexed children without removing a view that belongs to another parent. |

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

`src/menubar/status.mm`, `src/menubar/status-view.m`,
`src/menubar/status-registration.m`, `src/menubar/filter-chain.c`,
`src/menubar/server-height.hpp`, `src/menubar/server-menu-status.hpp`,
`src/menubar/server-kawase.mm`, `src/menubar/panel-background.hpp`,
`src/panel/panel-host.mm`, `src/panel/status-record.c`.

## SEE ALSO

[Status items](STATUS_ITEMS.md), [blur](KWIN_BLUR.md),
[architecture](NOTES.md), [remaining work](../PANEL_CHECKLIST.md).
