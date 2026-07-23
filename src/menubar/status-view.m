#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include <math.h>

#include "status-view.h"

IOSurfaceRef
mak4_status_render_prepared(NSView *root, NSView *view, CGFloat width, CGFloat height,
    CGFloat scale, int highlight)
{
	@try {
		root.wantsLayer = YES;
		if (root.wantsUpdateLayer)
			[root updateLayer];
		return mak4_status_render_cell(view, width, height, scale, highlight);
	} @catch (NSException *exception) {
		(void)exception;
		return NULL;
	}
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
	NSSize size = view.bounds.size;
	IOSurfaceRef surface;
	CGContextRef context;
	CGFloat x, y;
	int success;

	if (!isfinite(scale) || scale <= 0 || !isfinite(width) ||
	    !isfinite(height) || width <= 0 || height <= 0 ||
	    !isfinite(size.width) || !isfinite(size.height) ||
	    ceil(width * scale) > UINT32_MAX / 4 ||
	    ceil(height * scale) > UINT32_MAX)
		return NULL;
	surface = mak4_status_pixels_create((size_t)ceil(width * scale),
	    (size_t)ceil(height * scale));
	if (!surface)
		return NULL;
	context = mak4_status_pixels_lock(surface);
	if (!context) {
		CFRelease(surface);
		return NULL;
	}
	/* Centred on whole device pixels, as the native bar centres it. */
	x = round((width - size.width) / 2 * scale) / scale;
	y = round((height - size.height) / 2 * scale) / scale;
	@try {
		CGContextScaleCTM(context, scale, scale);
		CGContextTranslateCTM(context, x, y);
		/* A windowless view gets no display cycle: drawRect: views draw here. */
		if (view.wantsUpdateLayer)
			[view.layer renderInContext:context];
		else
			[view displayRectIgnoringOpacity:view.bounds
			    inContext:[NSGraphicsContext graphicsContextWithCGContext:context
			    flipped:NO]];
	} @catch (NSException *exception) {
		mak4_status_pixels_unlock(surface, context);
		CFRelease(surface);
		(void)exception;
		return NULL;
	}
	if (highlight) {
		CGContextFlush(context);
		mak4_status_pixels_highlight(IOSurfaceGetBaseAddress(surface),
		    IOSurfaceGetBytesPerRow(surface),
		    IOSurfaceGetWidth(surface), IOSurfaceGetHeight(surface));
	}
	success = mak4_status_pixels_unlock(surface, context);
	if (!success) {
		CFRelease(surface);
		return NULL;
	}
	return surface;
}
