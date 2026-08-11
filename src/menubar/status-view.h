#import <AppKit/AppKit.h>
#include "status-pixels.h"
#include "status-canvas.h"

#ifdef __cplusplus
extern "C" {
#endif
int mak4_status_content_place(NSView *view, NSSize natural, NSSize cell,
    int fills);
NSPoint mak4_status_content_origin(NSView *root, NSView *view, NSSize cell,
    CGFloat scale);
IOSurfaceRef mak4_status_render_cached(struct Mak4StatusCanvas *canvas,
    NSView *root, NSView *view, CGFloat width, CGFloat height, CGFloat scale,
    int highlight, IOSurfaceRef current) CF_RETURNS_RETAINED;
IOSurfaceRef mak4_status_render(NSView *view, CGFloat scale) CF_RETURNS_RETAINED;
IOSurfaceRef mak4_status_render_prepared(NSView *root, NSView *view, CGFloat width,
    CGFloat height, CGFloat scale, int highlight) CF_RETURNS_RETAINED;
/*
 * view centred in a surface of width by height points, with Icon.active when
 * highlight is set.
 */
IOSurfaceRef mak4_status_render_cell(NSView *view, CGFloat width, CGFloat height,
    CGFloat scale, int highlight) CF_RETURNS_RETAINED;
#ifdef __cplusplus
}
#endif
