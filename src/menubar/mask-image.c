#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>

#include "../objc.h"
#include "mask-image.h"

/* NSImageResizingModeStretch. */
#define STRETCH 1

typedef struct { CGFloat top, left, bottom, right; } Insets;

int
mak4_panel_mask_scale_matches(id window, CGFloat scale)
{
	return window && MSG(CGFloat, window, "backingScaleFactor") == scale;
}

/* Autoreleased, as ARC callers expect from a plain function. */
id
mak4_panel_mask_image(CGImageRef image, CGSize size, CGFloat scale)
{
	id result;
	double width, cap;

	if (!image)
		return 0;
	result = MSG(id, CLS("NSImage"), "alloc");
	width = CGImageGetWidth(image);
	if (!(scale > 0) || !isfinite(scale) || width <= 2 || width >= lround(size.width * scale))
		return MSG(id, MSG2(id, result, "initWithCGImage:size:",
		    CGImageRef, image, CGSize, size), "autorelease");
	result = MSG2(id, result, "initWithCGImage:size:", CGImageRef, image,
	    CGSize, CGSizeMake(width / scale, CGImageGetHeight(image) / scale));
	cap = (width - 2) / (2 * scale);
	MSG1(void, result, "setCapInsets:", Insets, ((Insets){0, cap, 0, cap}));
	MSG1(void, result, "setResizingMode:", long, STRETCH);
	return MSG(id, result, "autorelease");
}
