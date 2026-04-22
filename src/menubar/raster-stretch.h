/* Requires CoreGraphics. The caller releases the returned image. */
#ifndef MAK4_RASTER_STRETCH_H
#define MAK4_RASTER_STRETCH_H

#ifdef __cplusplus
extern "C" {
#endif

/* Eight-bit masks: symmetric pixel caps and two constant center columns. */
CGImageRef mak4_raster_stretch(CGImageRef image) CF_RETURNS_RETAINED;

#ifdef __cplusplus
}
#endif
#endif
