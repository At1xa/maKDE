Classify a frame center as a uniform sRGB colour.

## Synopsis

`mak4_frame_piece(image, rgba)`

## Description

The frame-piece module measures *image* in premultiplied sRGB pixels.
A uniform image returns `1` and writes straight RGB and alpha to *rgba*.
The caller can fill the center with that colour instead of resampling an image.
Transparent and translucent uniform images follow the same contract as opaque
images. Nonuniform images return `0` and keep their original bitmap.

The input image is borrowed. Temporary bitmap storage is released before return.
A null image, dimensions outside `1..8192` or a failed allocation returns `-1`.
The output colour is unspecified unless the return value is `1`.

## Files

- `src/dock/frame-piece.c`: Pixel measurement and colour conversion.

- `src/dock/frame.c`: Remaining frame renderer and asset ownership.

## See Also

- [Panel Rasters](../Overviews/Panel-Rasters.md)
- [Performance](../Overviews/Performance.md)
