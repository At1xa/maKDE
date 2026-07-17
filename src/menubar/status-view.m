#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include <math.h>

#include "status-view.h"

IOSurfaceRef
mak4_status_render(NSView *view, CGFloat scale)
{
	NSSize size = view.bounds.size;
	IOSurfaceRef surface;
	CGContextRef context;
	int success;

	if (!isfinite(scale) || scale <= 0 || !isfinite(size.width) ||
	    !isfinite(size.height) || size.width <= 0 || size.height <= 0 ||
	    ceil(size.width * scale) > UINT32_MAX / 4 ||
	    ceil(size.height * scale) > UINT32_MAX)
		return NULL;
	surface = mak4_status_pixels_create((size_t)ceil(size.width * scale),
	    (size_t)ceil(size.height * scale));
	if (!surface)
		return NULL;
	context = mak4_status_pixels_lock(surface);
	if (!context) {
		CFRelease(surface);
		return NULL;
	}
	@try {
		CGContextScaleCTM(context, scale, scale);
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
		@throw exception;
	}
	success = mak4_status_pixels_unlock(surface, context);
	if (!success) {
		CFRelease(surface);
		return NULL;
	}
	return surface;
}
