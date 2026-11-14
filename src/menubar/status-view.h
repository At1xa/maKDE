/* Requires CoreGraphics, IOSurface, objc/runtime.h, status-pixels.h and
 * status-canvas.h. */
#ifdef __cplusplus
extern "C" {
#endif
int mak4_status_content_place(id view, CGSize natural, CGSize cell, int fills);
CGPoint mak4_status_content_origin(id root, id view, CGSize cell,
    CGFloat scale);
/* Choose the panel appearance from its foreground colour. */
void mak4_status_render_appearance(id root, double red, double green,
    double blue);
/* A nil root draws an existing scene layer without updating the view. */
IOSurfaceRef mak4_status_render_cached(struct Mak4StatusCanvas *canvas,
    id root, id view, CGFloat width, CGFloat height, CGFloat scale,
    int highlight, IOSurfaceRef current) CF_RETURNS_RETAINED;
#ifdef __cplusplus
}
#endif
