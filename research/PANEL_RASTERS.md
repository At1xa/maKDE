# MAK4-PANEL-RASTERS(7)

## NAME

mak4-panel-rasters - compact blur masks, cache bounds and measurement

## SYNOPSIS

`make build/panel-raster-probe AUTO_INSTALL=0`

`build/panel-raster-probe assets/oxygen-panel WIDTH SCALE [PIXELS]`

`make build/panel-raster-compact-probe AUTO_INSTALL=0`

`build/panel-raster-compact-probe assets/oxygen-panel WIDTH SCALE [PIXELS]`

`make probe-panel-mask-stretch AUTO_INSTALL=0`

`make test-raster-cache AUTO_INSTALL=0`

`make test-raster-stretch AUTO_INSTALL=0`

`make build/raster-settle AUTO_INSTALL=0`

`build/raster-settle assets/oxygen-panel WIDTH SCALE 0|1`

## DESCRIPTION

The panel uses a 64 MiB, 64-entry raster LRU. WindowServer uses the same C
implementation with an 8 MiB, eight-entry limit. Cache ownership is charged
by CGImageGetBytesPerRow times CGImageGetHeight. Assets and caller/layer
references are separate resources; these limits do not bound total process
memory. Eviction cannot invalidate displayed images. Failed rendering does
not insert an entry; failed admission returns the rendered image uncached.
Client backgrounds tag endpoint and intermediate images. Once every output in
an update has endpoint geometry, the C policy releases tagged intermediate cache
references. Unknown callers' entries are retained. Admission evicts non-endpoint
entries first; if endpoints alone exceed the hard budget, ordinary LRU eviction
still enforces it. Caller and layer references stay valid after eviction.

Background preparation requests only docked and floating endpoints through
`mak4_raster_prepare_endpoints`. Intermediate poses use the unchanged renderer
on demand. At 1440 pt/2x with the shipped default-theme
assets, endpoint preparation owns 4,405,632 raster bytes in six entries rather
than the nine-pose workload's 19,845,504 bytes in 27 entries with compact masks.
During transitions intermediate images grow the cache; settling releases them.
Unchanged endpoints stay warm, but later transitions render intermediate poses
again. Compact frame artwork and active-transition peak storage remain open.

The settle probe prepares both endpoints, runs three 17-pose round trips, touches
every provider page and reports settled storage and task accounting. Mode 0 keeps
intermediates for comparison; mode 1 applies the production settlement policy.
In individual fresh-process runs after the third cycle:

| Width/scale | Retain: raster bytes / footprint | Settle: raster bytes / footprint | Settle: maximum pose CPU |
|---|---:|---:|---:|
| 1440 pt / 2x | 19,845,504 / 23,365,056 | 4,405,632 / 10,716,800 | 10.7 ms |
| 3840 pt / 2x | 53,023,104 / 56,722,880 | 11,778,432 / 17,876,608 | 23.5 ms |

Retaining intermediates made these warm round trips 0.3-1.2 ms; settlement cost
93-101 ms at 1440 pt and 217-226 ms at 3840 pt per round trip. This policy trades
rerendering work for lower settled memory. The host background fixture also
checks repeated transitions with fixed windows/layers and observed a 22 ms
maximum CPU update at 1440 pt/2x. These are own-process observations, not installed
animation, GPU, total-panel memory or interaction measurements.

The reference probe requests nine rounded top-panel poses at 48 pt thickness, each
with translucent frame, opaque frame and mask. It prints actual requested and
cache-owned raster bytes, cache counters, elapsed request/read time and
TASK_VM_INFO resident, internal and physical-footprint bytes. Optional PIXELS
writes the first pass's complete provider buffers for exact comparison.
Physical-memory accounting can lag and differs from logical raster storage.
The probe is a disposable own-process measurement, not an installed animation
or interaction benchmark.

Full-width reference working sets with the current shipped default-theme assets:

| Width/scale | Nine-pose raster bytes | Warm requests |
|---|---:|---|
| 1440 pt / 1x | 5,567,616 | All 27 hit |
| 1440 pt / 2x | 22,270,464 | All 27 hit |
| 3840 pt / 2x | 59,595,264 | All 27 hit |

The compact probe substitutes resizable blur masks in the same workload. At
1440 pt/2x, retained mask bytes are 49,536 rather than 2,474,496, reducing
total raster ownership from 22,270,464 to 19,845,504 bytes. All 27 requests hit
on warm replay. In individual own-process runs after writing provider buffers,
physical footprint was 26,248,960 bytes with full masks and 24,774,336 with
compact masks; internal bytes were 53,166,080 and 51,707,904. Warm request/read
times were 0.068-0.149 ms and 0.029-0.031 ms. These are workload observations,
not installed interaction or compositor speedup measurements. A fresh-process
footprint is not comparable to a long-running host without controlling
allocator state and live content.

### Compact artwork

KSvg FrameSvg paints the center using its tile-center contract, clips composed
frames with the alpha mask, and paints borders using stretch-borders or tiling.
The existing renderer stretches separate exported pieces and clips the center.
Compact rendering must preserve that result, including corners, masks, scale,
opacity and theme fallback. Do not substitute a whole-frame stretch.

For the shipped nine poses at 3840 pt/2x, the smallest central run of exactly
identical full-height columns is one pixel for the translucent frame, three
for the opaque frame and 7,605 for the mask. The artwork is not a uniform
middle strip. A single contentsCenter using repeated middle pixels is not an
established pixel-equivalent replacement. Per-piece composition or a validated
tiling/stretch representation remains necessary for frame artwork.

### Blur masks

`raster-stretch.c` compacts only eight-bit masks with exactly repeated middle
columns. Every varying column is retained in symmetric caps. One constant
pixel guards each seam from filtering; the power-of-two compact image keeps
two constant center columns. Decode values remain unchanged. Unsupported
formats, nonuniform middles and creation failures retain the original image.
No checksum substitutes for exact pixel equality.

`mask-image.m` gives compact images their source size and point-sized left/right
caps. NSVisualEffectView consumes these through its public resizable maskImage
contract. Full-size fallback uses the ordinary image size without caps. The
host uses full-size masks while its window backing scale differs from the
target display, preserving the ordinary path during display migration. The
cache distinguishes ordinary and compact mask requests. Frame rendering still
uses its original temporary full-size mask, with unchanged frame pixels.

`probe-panel-mask-stretch` checks 1,152 comparisons: north/south, 1x/2x,
24/48 pt thickness, all nine gap poses and all 16 border sets. It obtains
contents/cap settings from an actual NSVisualEffectView mask layer and renders
them over opaque content with Core Animation's Metal renderer at the matching
source/render scale. Exact output matches the full-image reference. Reference
checks require opaque centers and transparent rounded corners. The aggregate
source rasters are 148,469,760 bytes; compact masks are 1,695,168 bytes.
The fixture briefly shows its own window behind existing windows, then closes
it; it does not activate the app. A physical 1x display and display migration
still require installed acceptance. renderInContext is not the GPU mask test.

Remaining work: compact frame artwork in both consumers; active-transition peak
storage; measurements above the byte budget; installed transition/rendering
and physical-memory comparisons. Native producer retirement is unchanged by
cache ownership bounds.

## FILES

`src/menubar/raster-cache.c`, `raster-cache.h` - ownership and LRU policy.

`src/menubar/raster-stretch.c`, `mask-image.m` - mask compaction and AppKit caps.

`src/menubar/panel-image.cpp`, `runtime.cpp` - rendering and consumer glue.

`research/tools/panel-raster.c`, `panel-raster-render.cpp` - C probe and
existing-renderer bridge.

`research/tools/raster-settle.c`, `src/menubar/raster-policy.h` - repeated-pose
measurement and serialized bridge to the C retention policy.

`research/tools/panel-mask-stretch.m` - native mask and GPU equivalence fixture.

## SEE ALSO

[Status items](STATUS_ITEMS.md), [architecture](NOTES.md),
[remaining work](../PANEL_CHECKLIST.md).
