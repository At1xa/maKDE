#ifndef MAK4_STATUS_CANVAS_H
#define MAK4_STATUS_CANVAS_H

#include "status-pixels.h"

struct Mak4StatusCanvas {
	CGContextRef context;
	int drawing;
	/* A published frame the receiver let go of, written again next. */
	IOSurfaceRef spare;
	void *bitmap; /* owned Cocoa cache, released with the canvas */
};

#ifdef __cplusplus
extern "C" {
#endif
/* begin borrows the context, cleared, whose rows' padding writers leave
 * untouched; finish returns an immutable, owned frame. */
CGContextRef mak4_status_canvas_begin(struct Mak4StatusCanvas *canvas,
    size_t width, size_t height);
IOSurfaceRef mak4_status_canvas_finish(struct Mak4StatusCanvas *canvas,
    IOSurfaceRef current) CF_RETURNS_RETAINED;
void mak4_status_canvas_clear(struct Mak4StatusCanvas *canvas);
/* Takes back a published frame once its receiver no longer holds it; the
 * next changed frame reuses it instead of allocating. */
void mak4_status_canvas_recycle(struct Mak4StatusCanvas *canvas,
    IOSurfaceRef surface);
#ifdef __cplusplus
}
#endif
#endif
