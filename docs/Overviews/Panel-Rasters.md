Compact blur masks, GPU nine-slice composition and raster bounds.

## Synopsis

`make build/panel-raster-probe AUTO_INSTALL=0`

`build/panel-raster-probe assets/panel WIDTH SCALE [PIXELS]`

`make build/panel-raster-compact-probe AUTO_INSTALL=0`

`build/panel-raster-compact-probe assets/panel WIDTH SCALE [PIXELS]`

`make build/panel-background-test AUTO_INSTALL=0`

`build/panel-background-test`

`make test-raster-stretch AUTO_INSTALL=0`

## Description

The panel draws backgrounds on the GPU from small nine-slice textures and
compacts repetitive blur masks so resizing and floating stay fast.
Run **make test-raster-stretch AUTO_INSTALL=0** to verify mask compaction
offline.

Host panel backgrounds (`panel-background.c`) compose panels directly on the
GPU from retained exported piece textures (`mak4_panel_assets_retain`).
Nine-slice `CALayer` groups (`frameLayer` and `opaqueLayer`) lay out pieces
with a `mask-*` group for `compose` frames and `CAReplicatorLayer` for tiled
centers. Continuous floating geometry updates reposition the nine pieces with
`1:1` corners and no full-width CPU frame bitmaps.

For preview rendering and compact blur masks, `panel-image.c` and WindowServer
share the `raster-cache.c` LRU. The host allows 64 MiB and 64 entries, while
WindowServer allows 8 MiB and eight entries. Cache entries are charged by
`CGImageGetBytesPerRow` times `CGImageGetHeight`.

### Reference raster probes

`panel-raster-probe` requests nine rounded top-panel poses at 48 pt thickness.
Each pose checks translucent frame, opaque frame and mask, printing cache
bytes, counters, timings and `TASK_VM_INFO` footprint. The compact probe
substitutes resizable blur masks (`49,536` bytes vs `2,474,496` bytes at 1440
pt, 2x).

### Blur masks

`raster-stretch.c` compacts only eight-bit masks with exactly repeated middle
columns, retaining asymmetric caps and guarding center seams. `panel-background.c`
supplies those compact `CGImageRef` masks to `backdrop.mask` with matching
`contentsScale` and `contentsCenter`.

## Files

`src/menubar/panel-background.c` - GPU nine-slice composition and floating geometry.

`src/menubar/raster-cache.c`, `raster-cache.h` - LRU cache for masks and previews.

`src/menubar/raster-stretch.c` - compact eight-bit blur-mask builder.

`src/menubar/panel-image.c`, `runtime.c` - shared piece retention and mask rendering.

`scripts/panel-raster.c`, `scripts/panel-raster-render.c` - C raster probe and renderer wrapper.

## See Also

- [Blur](Blur.md)
- [Panel](Panel.md)
- [Performance](Performance.md)
- [Status Items](Status-Items.md)
- [Implementation](Implementation.md)
- [remaining work](../../todo/README.md)
