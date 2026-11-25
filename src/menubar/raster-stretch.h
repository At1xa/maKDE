/* Requires CoreGraphics. The caller releases the returned image. */
#ifndef MAK4_RASTER_STRETCH_H
#define MAK4_RASTER_STRETCH_H

/* Eight-bit masks: symmetric pixel caps and two constant center columns. */
CGImageRef mak4_raster_stretch(CGImageRef image) CF_RETURNS_RETAINED;

#endif
