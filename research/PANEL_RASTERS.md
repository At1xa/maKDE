# MAK4-PANEL-RASTERS(7)

## NAME

mak4-panel-rasters - raster cache bounds and measurement

## SYNOPSIS

`make build/panel-raster-probe AUTO_INSTALL=0`

`build/panel-raster-probe assets/oxygen-panel WIDTH SCALE [PIXELS]`

`make test-raster-cache AUTO_INSTALL=0`

## DESCRIPTION

The panel uses a 64 MiB, 64-entry raster LRU. WindowServer uses the same C
implementation with an 8 MiB, eight-entry limit. Cache ownership is charged
by CGImageGetBytesPerRow times CGImageGetHeight. Assets and caller/layer
references are separate resources; these limits do not bound total process
memory. Eviction cannot invalidate displayed images. Failed rendering does
not insert an entry; failed admission returns the rendered image uncached.

The probe requests the nine rounded top-panel poses at 48 pt thickness, each
with translucent frame, opaque frame and mask. It prints actual requested and
cache-owned raster bytes, cache counters, elapsed request/read time and
TASK_VM_INFO resident, internal and physical-footprint bytes. Optional PIXELS
writes the first pass's complete provider buffers for exact comparison.
Physical-memory accounting can lag and differs from logical raster storage.
The probe is a disposable own-process measurement, not an installed animation
or interaction benchmark.

Measured with the current shipped Oxygen assets:

| Width/scale | Nine-pose raster bytes | Warm requests |
|---|---:|---|
| 1440 pt / 1x | 5,567,616 | All 27 hit |
| 1440 pt / 2x | 22,270,464 | All 27 hit |
| 3840 pt / 2x | 59,595,264 | All 27 hit |

Complete first-pass provider buffers match the baseline implementation at all
three sizes. At 3840 pt/2x, baseline and bounded-cache own-process physical
footprints after writing pixels were 64,374,336 and 64,259,712 bytes; internal
bytes were 91,340,800 and 91,209,728. Warm replay/read times were 0.044-0.073 ms
and 0.052-0.062 ms. These individual runs establish neither a memory saving
nor a speedup for a working set below the budget. The running installed
baseline's footprint was 35 MiB, including 5,536 KiB of CG raster data; that
category includes other artwork. After installed off/on, the new process
reported 29 MiB and 5,472 KiB of CG raster data. The differing process ages,
allocator reclamation and live system content prevent attributing that
footprint difference to this cache change. The four Space panels, eight tray
slots, five applet layers and one raster layer per panel remained present;
the installed status endpoint reported no rejected pixels.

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
tiling/stretch representation remains necessary. Masks require separate
validation through their actual consumer.

Remaining work: compact artwork in both consumers; endpoint/in-flight pose
retention; measurements above the byte budget; installed transition/rendering
and physical-memory comparisons. Native producer retirement is unchanged by
cache ownership bounds.

## FILES

`src/menubar/raster-cache.c`, `raster-cache.h` - ownership and LRU policy.

`src/menubar/panel-image.cpp`, `runtime.cpp` - rendering and consumer glue.

`research/tools/panel-raster.c`, `panel-raster-render.cpp` - C probe and
existing-renderer bridge.

## SEE ALSO

[Status items](STATUS_ITEMS.md), [architecture](NOTES.md),
[remaining work](../PANEL_CHECKLIST.md).
