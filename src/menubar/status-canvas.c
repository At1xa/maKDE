#include <string.h>

#include "status-canvas.h"

void
mak4_status_canvas_clear(struct Mak4StatusCanvas *canvas)
{
	if (canvas->context)
		CGContextRelease(canvas->context);
	if (canvas->spare)
		CFRelease(canvas->spare);
	if (canvas->bitmap)
		CFRelease(canvas->bitmap);
	memset(canvas, 0, sizeof(*canvas));
}

void
mak4_status_canvas_recycle(struct Mak4StatusCanvas *canvas,
    IOSurfaceRef surface)
{
	if (surface)
		CFRetain(surface);
	if (canvas->spare)
		CFRelease(canvas->spare);
	canvas->spare = surface;
}

CGContextRef
mak4_status_canvas_begin(struct Mak4StatusCanvas *canvas,
    size_t width, size_t height)
{
	CGColorSpaceRef space;
	CGContextRef context;
	size_t row, used, y;
	unsigned char *pixels;

	row = mak4_status_pixels_row(width, height);
	if (!row || canvas->drawing)
		return NULL;
	context = canvas->context;
	if (!context || CGBitmapContextGetWidth(context) != width ||
	    CGBitmapContextGetHeight(context) != height ||
	    CGBitmapContextGetBytesPerRow(context) != row) {
		space = CGColorSpaceCreateDeviceRGB();
		if (!space)
			return NULL;
		context = CGBitmapContextCreate(NULL, width, height, 8, row,
		    space, kCGImageAlphaPremultipliedFirst |
		    kCGBitmapByteOrder32Little);
		CGColorSpaceRelease(space);
		if (!context)
			return NULL;
		if (canvas->context)
			CGContextRelease(canvas->context);
		canvas->context = context;
		/* Drawing never writes the row padding, so clear it once. */
		used = width * 4;
		if (row > used) {
			pixels = CGBitmapContextGetData(context);
			for (y = 0; y < height; y++)
				memset(pixels + y * row + used, 0, row - used);
		}
	}
	CGContextSaveGState(context);
	/* Paths and text matrices are outside the saved graphics state. */
	CGContextBeginPath(context);
	CGContextSetTextMatrix(context, CGAffineTransformIdentity);
	CGContextSetTextPosition(context, 0, 0);
	/* Detach any image snapshots before writing the bitmap directly. */
	CGContextClearRect(context, CGRectMake(0, 0, width, height));
	canvas->drawing = 1;
	return context;
}

IOSurfaceRef
mak4_status_canvas_finish(struct Mak4StatusCanvas *canvas,
    IOSurfaceRef current)
{
	CGContextRef context;
	IOSurfaceRef surface;
	void *pixels;
	size_t width, height, row;
	int equal;
	kern_return_t result;

	if (!canvas->drawing)
		return NULL;
	context = canvas->context;
	CGContextFlush(context);
	CGContextRestoreGState(context);
	canvas->drawing = 0;
	width = CGBitmapContextGetWidth(context);
	height = CGBitmapContextGetHeight(context);
	row = CGBitmapContextGetBytesPerRow(context);
	pixels = CGBitmapContextGetData(context);
	if (current && IOSurfaceGetWidth(current) == width &&
	    IOSurfaceGetHeight(current) == height &&
	    IOSurfaceGetBytesPerRow(current) == row) {
		if (IOSurfaceLock(current, kIOSurfaceLockReadOnly, NULL) !=
		    kIOReturnSuccess)
			return NULL;
		equal = !memcmp(pixels, IOSurfaceGetBaseAddress(current),
		    row * height);
		result = IOSurfaceUnlock(current,
		    kIOSurfaceLockReadOnly, NULL);
		if (result != kIOReturnSuccess)
			return NULL;
		if (equal)
			return (IOSurfaceRef)CFRetain(current);
	}
	/* A frame the receiver released is written again; otherwise a new
	 * one, so a published frame never changes while it is held. */
	surface = canvas->spare;
	canvas->spare = NULL;
	if (surface && (IOSurfaceGetWidth(surface) != width ||
	    IOSurfaceGetHeight(surface) != height ||
	    IOSurfaceGetBytesPerRow(surface) != row)) {
		CFRelease(surface);
		surface = NULL;
	}
	if (!surface && !(surface = mak4_status_pixels_create(width, height)))
		return NULL;
	if (IOSurfaceGetWidth(surface) != width ||
	    IOSurfaceGetHeight(surface) != height ||
	    IOSurfaceGetBytesPerRow(surface) != row) {
		CFRelease(surface);
		return NULL;
	}
	if (IOSurfaceLock(surface, 0, NULL) != kIOReturnSuccess) {
		CFRelease(surface);
		return NULL;
	}
	memcpy(IOSurfaceGetBaseAddress(surface), pixels, row * height);
	result = IOSurfaceUnlock(surface, 0, NULL);
	if (result != kIOReturnSuccess) {
		CFRelease(surface);
		return NULL;
	}
	return surface;
}
