#ifndef MAK4_STATUS_CANVAS_H
#define MAK4_STATUS_CANVAS_H

#include "status-pixels.h"

struct Mak4StatusCanvas {
	CGContextRef context;
	int drawing;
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
#ifdef __cplusplus
}
#endif
#endif
