#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include <math.h>

#include "status-view.h"
#include "../panel/tray-placement.h"

int
mak4_status_content_place(NSView *view, NSSize natural, NSSize cell, int fills)
{
	NSRect frame = {NSZeroPoint, fills ? cell : natural};

	if (NSEqualRects(view.frame, frame))
		return 0;
	view.frame = frame;
	return 1;
}

NSPoint
mak4_status_content_origin(NSView *root, NSView *view, NSSize cell,
    CGFloat scale)
{
	NSPoint origin, inset;

	origin = tray_content_rect(cell, view.bounds.size, scale).origin;
	inset = view == root ? NSZeroPoint :
	    [view convertRect:view.bounds toView:root].origin;
	return NSMakePoint(origin.x - inset.x, origin.y - inset.y);
}

static IOSurfaceRef
draw(struct Mak4StatusCanvas *canvas, NSView *view, CGFloat width,
    CGFloat height, CGFloat scale, int highlight, IOSurfaceRef current)
{
	NSSize size = view.bounds.size;
	CGContextRef context;
	NSGraphicsContext *graphics;
	CGRect placement;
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
	placement = tray_content_rect(CGSizeMake(width, height), size, scale);
	x = placement.origin.x;
	y = placement.origin.y;
	CGContextScaleCTM(context, scale, scale);
	CGContextTranslateCTM(context, x, y);
	/* Windowless views have no display cycle. */
	if (view.wantsUpdateLayer) {
		if (view.isFlipped) {
			CGContextTranslateCTM(context, 0, size.height);
			CGContextScaleCTM(context, 1, -1);
		}
		[view.layer renderInContext:context];
	} else {
		graphics = [NSGraphicsContext
		    graphicsContextWithCGContext:context flipped:NO];
		[view displayRectIgnoringOpacity:view.bounds
		    inContext:graphics];
	}
	if (highlight) {
		CGContextFlush(context);
		mak4_status_pixels_highlight(CGBitmapContextGetData(context),
		    CGBitmapContextGetBytesPerRow(context),
		    CGBitmapContextGetWidth(context),
		    CGBitmapContextGetHeight(context));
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
	/* Cocoa drawing may rebind and release the current frame. */
	if (current)
		CFRetain(current);
	@try {
		if (root) {
			root.wantsLayer = YES;
			if (root.wantsUpdateLayer)
				[root updateLayer];
		}
		result = draw(canvas, view, width, height, scale, highlight,
		    current);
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
