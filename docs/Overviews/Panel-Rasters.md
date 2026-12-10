Compact blur masks, GPU nine-slice composition and raster bounds.

## Synopsis

`make test-panel-gpu AUTO_INSTALL=0`

`make test-suite AUTO_INSTALL=0`

## Description

The panel draws backgrounds on the GPU from small nine-slice textures and
compacts repetitive blur masks so resizing and floating stay fast.
Run **make test-suite AUTO_INSTALL=0** (`tests/panel-background.c`) to verify
floating, non-floating and bottom panel geometry and mask compaction offline.

Host panel backgrounds (`src/menubar/panel-background.c`) compose panels directly on the
GPU from retained exported piece textures (`mak4_panel_assets_retain`).
Nine-slice `CALayer` groups (`frameLayer` and `opaqueLayer`) lay out pieces
with a `mask-*` group for `compose` frames and `CAReplicatorLayer` for tiled
centers. Continuous floating geometry updates reposition the nine pieces with
`1:1` corners and no full-width CPU frame bitmaps.

For preview rendering and compact blur masks, `src/menubar/surface.c` owns
an LRU cache. The host allows 64 MiB and 64 entries, while WindowServer allows
8 MiB and eight entries. Cache entries are charged by `CGImageGetBytesPerRow`
times `CGImageGetHeight`.

### Blur masks

`src/menubar/panel-background.c` compacts only eight-bit masks with repeated
middle columns, retaining asymmetric caps and guarding center seams.
The compositor supplies those compact `CGImageRef` masks to `backdrop.mask`
with matching `contentsScale` and `contentsCenter`.

## Files

`src/menubar/panel-background.c` - GPU nine-slice composition, floating geometry and compact eight-bit blur masks.

`src/menubar/surface.c` - LRU cache, shared piece retention and mask rendering.

`tests/panel-background.c`, `tests/panel-gpu.c` - Offline nine-slice, mask compaction and GPU composition checks.

## See Also

- [Blur](Blur.md)
- [Panel](Panel.md)
- [Performance](Performance.md)
- [Status Items](Status-Items.md)
- [Implementation](Implementation.md)
- [remaining work](../../todo/README.md)
