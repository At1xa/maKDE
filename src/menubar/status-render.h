/* Requires CoreGraphics, IOSurfaceRef, status-pixels.h. */
struct MkdStatusCanvas {
	CGContextRef context;
	int drawing;
	IOSurfaceRef spare;
	void *bitmap;
};

CGContextRef mkd_status_canvas_begin(struct MkdStatusCanvas *, size_t,
                                      size_t);
IOSurfaceRef mkd_status_canvas_finish(struct MkdStatusCanvas *,
                                       IOSurfaceRef) CF_RETURNS_RETAINED;
void mkd_status_canvas_clear(struct MkdStatusCanvas *);
void mkd_status_canvas_recycle(struct MkdStatusCanvas *, IOSurfaceRef);
#if defined(_OBJC_RUNTIME_H) || defined(__OBJC__)
int mkd_status_content_place(id, CGSize, CGSize, int);
CGPoint mkd_status_content_origin(id, id, CGSize, CGFloat);
void mkd_status_render_appearance(id, double, double, double);
IOSurfaceRef mkd_status_render_cached(struct MkdStatusCanvas *, id, id,
                                       CGFloat, CGFloat, CGFloat, int,
                                       IOSurfaceRef) CF_RETURNS_RETAINED;
#endif
