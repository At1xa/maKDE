/* Requires CoreGraphics, IOSurfaceRef, status-pixels.h. */
struct Mak4StatusCanvas {
	CGContextRef context;
	int drawing;
	IOSurfaceRef spare;
	void *bitmap;
};

CGContextRef mak4_status_canvas_begin(struct Mak4StatusCanvas *, size_t,
                                      size_t);
IOSurfaceRef mak4_status_canvas_finish(struct Mak4StatusCanvas *,
                                       IOSurfaceRef) CF_RETURNS_RETAINED;
void mak4_status_canvas_clear(struct Mak4StatusCanvas *);
void mak4_status_canvas_recycle(struct Mak4StatusCanvas *, IOSurfaceRef);
#if defined(_OBJC_RUNTIME_H) || defined(__OBJC__)
int mak4_status_content_place(id, CGSize, CGSize, int);
CGPoint mak4_status_content_origin(id, id, CGSize, CGFloat);
void mak4_status_render_appearance(id, double, double, double);
IOSurfaceRef mak4_status_render_cached(struct Mak4StatusCanvas *, id, id,
                                       CGFloat, CGFloat, CGFloat, int,
                                       IOSurfaceRef) CF_RETURNS_RETAINED;
#endif
