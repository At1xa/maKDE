# panel-rasters(7)

Compact blur masks, cache bounds and measurement.

## Synopsis

`make build/panel-raster-probe AUTO_INSTALL=0`

`build/panel-raster-probe assets/panel WIDTH SCALE [PIXELS]`

`make build/panel-raster-compact-probe AUTO_INSTALL=0`

`build/panel-raster-compact-probe assets/panel WIDTH SCALE [PIXELS]`

`make probe-panel-mask-stretch AUTO_INSTALL=0`

`make build/panel-background-test AUTO_INSTALL=0`

`build/panel-background-test`

`make test-raster-stretch AUTO_INSTALL=0`

`make build/raster-settle AUTO_INSTALL=0`

`build/raster-settle assets/panel WIDTH SCALE 0|1`

## Description

The panel uses a 64 MiB, 64-entry raster LRU. WindowServer uses the same C
implementation with an 8 MiB, eight-entry limit. Cache ownership is charged
by CGImageGetBytesPerRow times CGImageGetHeight. Assets and caller and layer
references are separate resources; these limits do not bound total process
memory.

Eviction cannot invalidate displayed images. Failed rendering does
not insert an entry; failed admission returns the rendered image uncached.
Client backgrounds tag endpoint and intermediate images. Once every output in
an update has endpoint geometry, the C policy releases tagged intermediate cache
references.

Unknown callers' entries are retained. Admission evicts non-endpoint
entries first. If endpoints alone exceed the hard budget, ordinary LRU eviction
still enforces the budget. Caller and layer references stay valid after eviction.

Background preparation requests only docked and floating endpoints through
`mak4_raster_prepare_endpoints`. Intermediate poses use the unchanged renderer
on demand. At 1440 pt and 2x with the shipped default-theme assets, endpoint
preparation owns 4,405,632 raster bytes in six entries. The nine-pose workload
with compact masks owns 19,845,504 bytes in 27 entries.

During a transition each settle evicts the intermediate images that no output
used in that update: layers hold the poses they show, and a reversed transition
renders a pose again. Settling at the end releases the rest. Unchanged endpoints
stay warm. At 2x the 17-pose round trip peaks at 6,620,544 cache bytes rather
than 19,845,504 at 1440 pt, and 17,679,744 rather than 53,023,104 at 3840 pt,
in the same time.

The settle probe prepares both endpoints, runs three 17-pose round trips, touches
every provider page and reports settled storage and task accounting. Mode 0 keeps
intermediates for comparison; mode 1 applies the production settlement policy.
In individual fresh-process runs after the third cycle:

- 1440 pt, 2x — Retain: 19,845,504 raster bytes, 23,365,056 footprint. Settle: 4,405,632
raster bytes, 10,716,800 footprint, 10.7 ms maximum pose CPU.

- 3840 pt, 2x — Retain: 53,023,104 raster bytes, 56,722,880 footprint. Settle: 11,778,432
raster bytes, 17,876,608 footprint, 23.5 ms maximum pose CPU.

Retaining intermediates made these warm round trips 0.3-1.2 ms. Settlement cost
93-101 ms at 1440 pt and 217-226 ms at 3840 pt per round trip. The settlement
policy trades rerendering work for lower settled memory. The host background
fixture also checks repeated transitions with fixed windows and layers. The
fixture observed a 22 ms maximum CPU update at 1440 pt and 2x.

These are own-process observations, not installed animation, GPU, total-panel
memory or interaction measurements.

The reference probe requests nine rounded top-panel poses at 48 pt thickness, each
with translucent frame, opaque frame and mask. The probe prints actual requested and
cache-owned raster bytes, cache counters, elapsed request and read time and
TASK_VM_INFO resident, internal and physical-footprint bytes. Optional PIXELS
writes the first pass's complete provider buffers for exact comparison.
Physical-memory accounting can lag and differs from logical raster storage.

The reference probe is a disposable own-process measurement, not an installed
animation or interaction benchmark.

Full-width reference working sets with the current shipped default-theme assets:

| Width and scale | Nine-pose raster bytes | Warm requests |
|---|---:|---|
| 1440 pt, 1x | 5,567,616 | All 27 hit |
| 1440 pt, 2x | 22,270,464 | All 27 hit |
| 3840 pt, 2x | 59,595,264 | All 27 hit |

The compact probe substitutes resizable blur masks in the same workload. At
1440 pt and 2x, retained mask bytes are 49,536 rather than 2,474,496. Total
raster ownership drops from 22,270,464 to 19,845,504 bytes. All 27 requests hit
on warm replay.

In individual own-process runs after writing provider buffers, physical
footprint was 26,248,960 bytes with full masks and 24,774,336 with compact
masks. Internal bytes were 53,166,080 and 51,707,904. Warm request and read
times were 0.068-0.149 ms and 0.029-0.031 ms.

These are workload observations, not installed interaction or compositor
speedup measurements. A fresh-process footprint is not comparable to a
long-running host without controlling allocator state and live content.

### Compact artwork

KSvg FrameSvg paints the center using its tile-center contract, clips composed
frames with the alpha mask, and paints borders using stretch-borders or tiling.
The existing renderer stretches separate exported pieces and clips the center.
Compact rendering must preserve that result, including corners, masks, scale,
opacity and theme fallback. Do not substitute a whole-frame stretch.

For the shipped nine poses at 3840 pt and 2x, the smallest central run of
exactly identical full-height columns differs by layer. The run is one pixel for
the translucent frame, three for the opaque frame and 7,605 for the mask. The
artwork is not a uniform middle strip. A single contentsCenter using repeated
middle pixels is not an established pixel-equivalent replacement.

Per-piece composition or a validated tiling or stretch representation remains
necessary for frame artwork. None is pixel-equivalent with the shipped
assets: `scripts/frame-period.c` finds no exactly periodic centre up to 512
pixels at 1440 pt and 2x. Every column step of the middle half differs, by at
most two in one channel of one row, which is resampling from the renderer's
stretch. Neither a tile nor a Core Animation stretch reproduces it byte for byte,
so frame artwork stays full width.

### Blur masks

`raster-stretch.c` compacts only eight-bit masks with exactly repeated middle
columns. Every varying column is retained in symmetric caps. One constant
pixel guards each seam from filtering; the power-of-two compact image keeps
two constant center columns. Decode values remain unchanged. Unsupported
formats, nonuniform middles and creation failures retain the original image.

No checksum substitutes for exact pixel equality.

`mask-image.m` gives compact images their source size and point-sized left and
right caps. NSVisualEffectView consumes the compact images through its public
resizable maskImage contract. Full-size fallback uses the ordinary image size
without caps. The host uses full-size masks while the host window's backing
scale differs from the target display. Full-size masks preserve the ordinary
path during display migration.

The cache distinguishes ordinary and compact mask requests. Frame rendering
still uses its original temporary full-size mask, with unchanged frame pixels.

`probe-panel-mask-stretch` checks 1,152 comparisons: north and south, 1x and
2x, 24 and 48 pt thickness, all nine gap poses and all 16 border sets. The probe
obtains contents and cap settings from an actual NSVisualEffectView mask layer.
The probe renders those settings over opaque content with Core Animation's Metal
renderer at the matching source and render scale. Exact output matches the
full-image reference. Reference checks require opaque centers and transparent
rounded corners.

The aggregate source rasters are 148,469,760 bytes; compact masks are 1,695,168
bytes. The fixture briefly shows its own window behind existing windows, then
closes the window; the fixture does not activate the app. A physical 1x display
and display migration still require installed acceptance. renderInContext is
not the GPU mask test.

Remaining work: compact frame artwork in both consumers; active-transition peak
storage; measurements above the byte budget; installed transition and rendering
and physical-memory comparisons. Native producer retirement is unchanged by
cache ownership bounds.

## Files

`src/menubar/raster-cache.c`, `raster-cache.h` - ownership and LRU policy.

`src/menubar/raster-stretch.c`, `mask-image.m` - mask compaction and AppKit caps.

`src/menubar/panel-image.c`, `runtime.c` - rendering and consumer glue.

`scripts/panel-raster.c`, `scripts/panel-raster-render.c` - C probe and
panel-image renderer wrapper.

`scripts/raster-settle.c`, `src/menubar/raster-policy.h` - repeated-pose
measurement and serialized bridge to the C retention policy.

`scripts/panel-mask-stretch.m` - native mask and GPU equivalence fixture.

## See Also

- [Status items](status-items.7)
- [architecture](implementation.7)
- [remaining work](../todo/README.md)
