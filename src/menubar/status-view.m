#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include <math.h>

#include "status-view.h"

static IOSurfaceRef
draw(struct Mak4StatusCanvas *canvas, NSView *view, CGFloat width,
    CGFloat height, CGFloat scale, int highlight, IOSurfaceRef current)
{
	NSSize size = view.bounds.size;
	CGContextRef context;
	CGFloat x, y;

	if (!isfinite(scale) || scale <= 0 || !isfinite(width) ||
	    !isfinite(height) || width <= 0 || height <= 0 ||
	    !isfinite(size.width) || !isfinite(size.height) ||
	    ceil(width * scale) > UINT32_MAX / 4 ||
	    ceil(height * scale) > UINT32_MAX)
		return NULL;
	context = mak4_status_canvas_begin(canvas, (size_t)ceil(width * scale),
	    (size_t)ceil(height * scale));
	if (!context)
		return NULL;
	/* Centred on whole device pixels, as the native bar centres it. */
	x = round((width - size.width) / 2 * scale) / scale;
	y = round((height - size.height) / 2 * scale) / scale;
	CGContextScaleCTM(context, scale, scale);
	CGContextTranslateCTM(context, x, y);
	/* A windowless view gets no display cycle: drawRect: views draw here. */
	if (view.wantsUpdateLayer)
		[view.layer renderInContext:context];
	else
		[view displayRectIgnoringOpacity:view.bounds
		    inContext:[NSGraphicsContext graphicsContextWithCGContext:context
		    flipped:NO]];
	if (highlight) {
		CGContextFlush(context);
		mak4_status_pixels_highlight(CGBitmapContextGetData(context),
		    CGBitmapContextGetBytesPerRow(context),
		    CGBitmapContextGetWidth(context), CGBitmapContextGetHeight(context));
	}
	return mak4_status_canvas_finish(canvas, current);
}

IOSurfaceRef
mak4_status_render_cached(struct Mak4StatusCanvas *canvas, NSView *root,
    NSView *view, CGFloat width, CGFloat height, CGFloat scale,
    int highlight, IOSurfaceRef current)
{
	IOSurfaceRef result = NULL;

	if (canvas->drawing)
		return NULL;
	/* Cocoa callbacks can rebind the host and release its current frame. */
	if (current)
		CFRetain(current);
	@try {
		if (root) {
			root.wantsLayer = YES;
			if (root.wantsUpdateLayer)
				[root updateLayer];
		}
		result = draw(canvas, view, width, height, scale, highlight, current);
	} @catch (NSException *exception) {
		(void)exception;
		mak4_status_canvas_clear(canvas);
	} @finally {
		if (current)
			CFRelease(current);
	}
	return result;
}

IOSurfaceRef
mak4_status_render_prepared(NSView *root, NSView *view, CGFloat width,
    CGFloat height, CGFloat scale, int highlight)
{
	struct Mak4StatusCanvas canvas = {0};
	IOSurfaceRef surface;

	surface = mak4_status_render_cached(&canvas, root, view, width,
	    height, scale, highlight, NULL);
	mak4_status_canvas_clear(&canvas);
	return surface;
}

IOSurfaceRef
mak4_status_render(NSView *view, CGFloat scale)
{
	return mak4_status_render_cell(view, view.bounds.size.width,
	    view.bounds.size.height, scale, 0);
}

IOSurfaceRef
mak4_status_render_cell(NSView *view, CGFloat width, CGFloat height,
    CGFloat scale, int highlight)
{
	return mak4_status_render_prepared(nil, view, width, height, scale,
	    highlight);
}
