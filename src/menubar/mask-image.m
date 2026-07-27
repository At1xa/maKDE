#import <AppKit/AppKit.h>
#include <math.h>

#include "mask-image.h"

int
mak4_panel_mask_scale_matches(NSWindow *window, CGFloat scale)
{
	return window && window.backingScaleFactor == scale;
}

NSImage *
mak4_panel_mask_image(CGImageRef image, CGSize size, CGFloat scale)
{
	NSImage *result;
	double width, cap;

	if (!image)
		return nil;
	width = CGImageGetWidth(image);
	if (width >= lround(size.width * scale))
		return [[NSImage alloc] initWithCGImage:image size:size];
	result = [[NSImage alloc] initWithCGImage:image
	    size:NSMakeSize(width / scale, CGImageGetHeight(image) / scale)];
	cap = (width - 2) / (2 * scale);
	result.capInsets = NSEdgeInsetsMake(0, cap, 0, cap);
	result.resizingMode = NSImageResizingModeStretch;
	return result;
}
