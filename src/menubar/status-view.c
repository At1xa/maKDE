#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <IOSurface/IOSurface.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <string.h>

#include "../objc.h"
#include "status-pixels.h"
#include "status-canvas.h"
#include "status-view.h"
#include "../panel/tray-placement.h"

void
mak4_status_render_appearance(id root, double red, double green, double blue)
{
	id appearance = MSG1(id, CLS("NSAppearance"), "appearanceNamed:", id,
	    0.2126 * red + 0.7152 * green + 0.0722 * blue > 0.5 ?
	    STR("NSAppearanceNameDarkAqua") : STR("NSAppearanceNameAqua"));

	if (root && appearance && MSG(id, root, "appearance") != appearance)
		MSG1(void, root, "setAppearance:", id, appearance);
}

int
mak4_status_content_place(id view, CGSize natural, CGSize cell, int fills)
{
	CGRect frame = {CGPointZero, fills ? cell : natural};

	if (CGRectEqualToRect(MSG(CGRect, view, "frame"), frame))
		return 0;
	MSG1(void, view, "setFrame:", CGRect, frame);
	return 1;
}

CGPoint
mak4_status_content_origin(id root, id view, CGSize cell, CGFloat scale)
{
	CGRect bounds = MSG(CGRect, view, "bounds");
	CGPoint origin = tray_content_rect(cell, bounds.size, scale).origin;
	CGPoint inset = view != root ?
	    MSG2(CGRect, view, "convertRect:toView:", CGRect, bounds, id, root).origin : CGPointZero;

	return CGPointMake(origin.x - inset.x, origin.y - inset.y);
}

struct Draw {
	struct Mak4StatusCanvas *canvas;
	id root, view;
	CGFloat width, height, scale;
	int highlight;
	IOSurfaceRef current, result;
};

static id
bitmap(struct Mak4StatusCanvas *canvas, CGSize size, CGFloat scale)
{
	id result = canvas->bitmap;
	long width, height;
	unsigned char *bytes;

	if (size.width <= 0 || size.height <= 0 ||
	    ceil(size.width * scale) > UINT32_MAX / 4 || ceil(size.height * scale) > UINT32_MAX)
		return 0;
	width = (long)ceil(size.width * scale);
	height = (long)ceil(size.height * scale);
	if (result && MSG(long, result, "pixelsWide") == width &&
	    MSG(long, result, "pixelsHigh") == height &&
	    CGSizeEqualToSize(MSG(CGSize, result, "size"), size)) {
		if (!(bytes = MSG(unsigned char *, result, "bitmapData")))
			return 0;
		memset(bytes, 0, (size_t)MSG(long, result, "bytesPerRow") * height);
		return result;
	}
	result = ((id (*)(id, SEL, unsigned char **, long, long, long, long,
	    BOOL, BOOL, id, long, long))objc_msgSend)(MSG(id, CLS("NSBitmapImageRep"), "alloc"),
	    sel_registerName("initWithBitmapDataPlanes:pixelsWide:pixelsHigh:"
	    "bitsPerSample:samplesPerPixel:hasAlpha:isPlanar:colorSpaceName:"
	    "bytesPerRow:bitsPerPixel:"),
	    NULL, width, height, 8, 4, YES, NO, STR("NSDeviceRGBColorSpace"), 0, 0);
	MSG1(void, result, "setSize:", CGSize, size);
	if (canvas->bitmap)
		CFRelease(canvas->bitmap);
	canvas->bitmap = result;
	return result;
}

static void
draw(void *context)
{
	struct Draw *d = context;
	CGRect bounds, placement;
	CGSize size;
	CGContextRef cg;
	id rep, graphics;
	CGImageRef image;
	int layered, cached;

	if (d->root) {
		MSG1(void, d->root, "setWantsLayer:", BOOL, 1);
		if (MSG(BOOL, d->root, "wantsUpdateLayer"))
			MSG(void, d->root, "updateLayer");
	}
	bounds = MSG(CGRect, d->view, "bounds");
	size = bounds.size;
	if (!isfinite(d->scale) || d->scale <= 0 || !isfinite(d->width) ||
	    !isfinite(d->height) || d->width <= 0 || d->height <= 0 ||
	    !isfinite(size.width) || !isfinite(size.height) ||
	    ceil(d->width * d->scale) > UINT32_MAX / 4 || ceil(d->height * d->scale) > UINT32_MAX)
		return;
	layered = !d->root || MSG(BOOL, d->view, "wantsUpdateLayer");
	cached = layered && d->root && mak4_count(MSG(id, d->view, "subviews"));
	if (!cached && d->canvas->bitmap) {
		CFRelease(d->canvas->bitmap);
		d->canvas->bitmap = NULL;
	}
	if (!(cg = mak4_status_canvas_begin(d->canvas,
	    (size_t)ceil(d->width * d->scale), (size_t)ceil(d->height * d->scale))))
		return;
	placement = tray_content_rect(CGSizeMake(d->width, d->height), size, d->scale);
	CGContextScaleCTM(cg, d->scale, d->scale);
	CGContextTranslateCTM(cg, placement.origin.x, placement.origin.y);
	if (cached) {
		if ((rep = bitmap(d->canvas, size, d->scale))) {
			MSG2(void, d->view, "cacheDisplayInRect:toBitmapImageRep:", CGRect, bounds, id, rep);
			if ((image = MSG(CGImageRef, rep, "CGImage"))) {
				CGContextTranslateCTM(cg, 0, size.height);
				CGContextScaleCTM(cg, 1, -1);
				CGContextDrawImage(cg, CGRectMake(0, 0, size.width, size.height), image);
			}
		}
	} else if (layered) {
		if (MSG(BOOL, d->view, "isFlipped")) {
			CGContextTranslateCTM(cg, 0, size.height);
			CGContextScaleCTM(cg, 1, -1);
		}
		MSG1(void, MSG(id, d->view, "layer"), "renderInContext:", CGContextRef, cg);
	} else {
		graphics = MSG2(id, CLS("NSGraphicsContext"),
		    "graphicsContextWithCGContext:flipped:", CGContextRef, cg, BOOL, 0);
		MSG2(void, d->view, "displayRectIgnoringOpacity:inContext:", CGRect, bounds, id, graphics);
	}
	if (d->highlight) {
		CGContextFlush(cg);
		mak4_status_pixels_highlight(CGBitmapContextGetData(cg),
		    CGBitmapContextGetBytesPerRow(cg), CGBitmapContextGetWidth(cg),
		    CGBitmapContextGetHeight(cg));
	}
	d->result = mak4_status_canvas_finish(d->canvas, d->current);
}

IOSurfaceRef
mak4_status_render_cached(struct Mak4StatusCanvas *canvas, id root, id view,
    CGFloat width, CGFloat height, CGFloat scale, int highlight, IOSurfaceRef current)
{
	struct Draw d = {canvas, root, view, width, height, scale, highlight, current, NULL};

	if (canvas->drawing)
		return NULL;
	if (current)
		CFRetain(current);
	if (mak4_try(draw, &d))
		mak4_status_canvas_clear(canvas);
	if (current)
		CFRelease(current);
	return d.result;
}
