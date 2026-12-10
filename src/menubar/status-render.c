#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <IOSurface/IOSurface.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <string.h>

#include "../objc.h"
#include "../panel/tray-placement.h"
#include "status-pixels.h"
#include "status-render.h"

#define SOK(s, w, h, r)                        \
        ((s) && IOSurfaceGetWidth(s) == (w) && \
         IOSurfaceGetHeight(s) == (h) && IOSurfaceGetBytesPerRow(s) == (r))
#define CFR(p) ((p) ? (CFRelease(p), 0) : 0)

void
mak4_status_canvas_clear(struct Mak4StatusCanvas *c)
{
	if (c->context)
		CGContextRelease(c->context);
	CFR(c->spare), CFR(c->bitmap), memset(c, 0, sizeof(*c));
}

void
mak4_status_canvas_recycle(struct Mak4StatusCanvas *c, IOSurfaceRef s)
{
	if (s)
		CFRetain(s);
	CFR(c->spare), c->spare = s;
}

CGContextRef
mak4_status_canvas_begin(struct Mak4StatusCanvas *c, size_t w, size_t h)
{
	CGColorSpaceRef sp;
	CGContextRef ctx;
	size_t r = mak4_status_pixels_row(w, h), u, y;
	unsigned char *px;
	if (!r || c->drawing)
		return NULL;
	ctx = c->context;
	if (!ctx || CGBitmapContextGetWidth(ctx) != w ||
	    CGBitmapContextGetHeight(ctx) != h ||
	    CGBitmapContextGetBytesPerRow(ctx) != r) {
		if (!(sp = CGColorSpaceCreateDeviceRGB()))
			return NULL;
		ctx = CGBitmapContextCreate(
			NULL, w, h, 8, r, sp,
			kCGImageAlphaPremultipliedFirst |
				kCGBitmapByteOrder32Little);
		CGColorSpaceRelease(sp);
		if (!ctx)
			return NULL;
		if (c->context)
			CGContextRelease(c->context);
		c->context = ctx;
		if (r > (u = w * 4))
			for (px = CGBitmapContextGetData(ctx), y = 0; y < h;
			     y++)
				memset(px + y * r + u, 0, r - u);
	}
	CGContextSaveGState(ctx), CGContextBeginPath(ctx);
	CGContextSetTextMatrix(ctx, CGAffineTransformIdentity);
	CGContextSetTextPosition(ctx, 0, 0);
	CGContextClearRect(ctx, CGRectMake(0, 0, w, h));
	return c->drawing = 1, ctx;
}

IOSurfaceRef
mak4_status_canvas_finish(struct Mak4StatusCanvas *c, IOSurfaceRef cur)
{
	CGContextRef ctx = c->context;
	IOSurfaceRef s;
	void *px;
	size_t w, h, r;
	int eq;
	if (!c->drawing)
		return NULL;
	CGContextFlush(ctx), CGContextRestoreGState(ctx), c->drawing = 0;
	w = CGBitmapContextGetWidth(ctx), h = CGBitmapContextGetHeight(ctx);
	r = CGBitmapContextGetBytesPerRow(ctx),
	px = CGBitmapContextGetData(ctx);
	if (SOK(cur, w, h, r)) {
		if (IOSurfaceLock(cur, kIOSurfaceLockReadOnly, NULL))
			return NULL;
		eq = !memcmp(px, IOSurfaceGetBaseAddress(cur), r * h);
		if (IOSurfaceUnlock(cur, kIOSurfaceLockReadOnly, NULL))
			return NULL;
		if (eq)
			return (IOSurfaceRef)CFRetain(cur);
	}
	s = c->spare, c->spare = NULL;
	if (s && !SOK(s, w, h, r))
		CFRelease(s), s = NULL;
	if (!s && !(s = mak4_status_pixels_create(w, h)))
		return NULL;
	if (!SOK(s, w, h, r) || IOSurfaceLock(s, 0, NULL))
		return CFRelease(s), (IOSurfaceRef)NULL;
	memcpy(IOSurfaceGetBaseAddress(s), px, r * h);
	return IOSurfaceUnlock(s, 0, NULL) ?
	               (CFRelease(s), (IOSurfaceRef)NULL) :
	               s;
}

void
mak4_status_render_appearance(id rt, double r, double g, double b)
{
	id ap = MSG1(id, CLS("NSAppearance"), "appearanceNamed:", id,
	             .2126 * r + .7152 * g + .0722 * b > .5 ?
	                     STR("NSAppearanceNameDarkAqua") :
	                     STR("NSAppearanceNameAqua"));
	if (rt && ap && MID(rt, "appearance") != ap)
		MV1(rt, "setAppearance:", id, ap);
}

int
mak4_status_content_place(id v, CGSize nat, CGSize cell, int fills)
{
	CGRect f = { CGPointZero, fills ? cell : nat };
	return CGRectEqualToRect(mak4_frame(v), f) ? 0 :
	                                             (mak4_setframe(v, f), 1);
}

CGPoint
mak4_status_content_origin(id rt, id v, CGSize cell, CGFloat sc)
{
	CGRect b = mak4_bounds(v);
	CGPoint o = tray_content_rect(cell, b.size, sc).origin;
	CGPoint in = v != rt ? MSG2(CGRect, v, "convertRect:toView:", CGRect,
	                            b, id, rt)
	                               .origin :
	                       CGPointZero;
	return CGPointMake(o.x - in.x, o.y - in.y);
}

static int
dims_ok(CGFloat w, CGFloat h, CGFloat sc, size_t *ow, size_t *oh)
{
	double pw, ph;
	if (!isfinite(sc) || sc <= 0 || !isfinite(w) || !isfinite(h) ||
	    w <= 0 || h <= 0)
		return 0;
	pw = ceil(w * sc), ph = ceil(h * sc);
	if (!isfinite(pw) || !isfinite(ph) || pw <= 0 || ph <= 0 ||
	    pw > UINT32_MAX / 4 || ph > UINT32_MAX)
		return 0;
	return *ow = (size_t)pw, *oh = (size_t)ph, 1;
}

static id
bmprep(struct Mak4StatusCanvas *c, CGSize sz, CGFloat sc)
{
	id r = c->bitmap;
	size_t sw, sh;
	long w, h;
	unsigned char *b;
	if (!dims_ok(sz.width, sz.height, sc, &sw, &sh) ||
	    !mak4_status_pixels_row(sw, sh))
		return 0;
	w = (long)sw, h = (long)sh;
	if (r && ML(r, "pixelsWide") == w && ML(r, "pixelsHigh") == h &&
	    CGSizeEqualToSize(MSG(CGSize, r, "size"), sz))
		return (b = MSG(unsigned char *, r, "bitmapData")) ?
		               (memset(b, 0,
		                       (size_t)ML(r, "bytesPerRow") *
		                               (size_t)h),
		                r) :
		               0;
	r = ((id (*)(id, SEL, unsigned char **, long, long, long, long, BOOL,
	             BOOL, id, long, long))objc_msgSend)(
		MC("NSBitmapImageRep", "alloc"),
		sel_registerName(
			"initWithBitmapDataPlanes:pixelsWide:pixelsHigh:"
			"bitsPerSample:samplesPerPixel:hasAlpha:isPlanar:"
			"colorSpaceName:bytesPerRow:bitsPerPixel:"),
		NULL, w, h, 8, 4, YES, NO, STR("NSDeviceRGBColorSpace"), 0, 0);
	return MV1(r, "setSize:", CGSize, sz), CFR(c->bitmap), c->bitmap = r;
}

struct draw_ctx {
	struct Mak4StatusCanvas *c;
	id rt, v;
	CGFloat w, h, sc;
	int hl;
	IOSurfaceRef cur, res;
};

static void
draw_view(void *raw)
{
	struct draw_ctx *d = raw;
	CGRect b, pl;
	CGSize sz;
	size_t pw, ph;
	CGContextRef cg;
	id rep, gc;
	CGImageRef im;
	int ly, ca;
	if (d->rt) {
		MV1(d->rt, "setWantsLayer:", BOOL, 1);
		if (MB(d->rt, "wantsUpdateLayer"))
			MV(d->rt, "updateLayer");
	}
	b = mak4_bounds(d->v), sz = b.size;
	if (!isfinite(sz.width) || !isfinite(sz.height) ||
	    !dims_ok(d->w, d->h, d->sc, &pw, &ph))
		return;
	ly = !d->rt || MB(d->v, "wantsUpdateLayer");
	ca = ly && d->rt && mak4_count(MID(d->v, "subviews"));
	if (!ca && d->c->bitmap)
		CFRelease(d->c->bitmap), d->c->bitmap = NULL;
	if (!(cg = mak4_status_canvas_begin(d->c, pw, ph)))
		return;
	pl = tray_content_rect(CGSizeMake(d->w, d->h), sz, d->sc);
	CGContextScaleCTM(cg, d->sc, d->sc);
	CGContextTranslateCTM(cg, pl.origin.x, pl.origin.y);
	if (ca) {
		if ((rep = bmprep(d->c, sz, d->sc))) {
			MV2(d->v,
			    "cacheDisplayInRect:toBitmapImageRep:", CGRect, b,
			    id, rep);
			if ((im = MSG(CGImageRef, rep, "CGImage")))
				CGContextTranslateCTM(cg, 0, sz.height),
					CGContextScaleCTM(cg, 1, -1),
					CGContextDrawImage(
						cg,
						CGRectMake(0, 0, sz.width,
						           sz.height),
						im);
		}
	} else if (ly) {
		if (MB(d->v, "isFlipped"))
			CGContextTranslateCTM(cg, 0, sz.height),
				CGContextScaleCTM(cg, 1, -1);
		MV1(MID(d->v, "layer"), "renderInContext:", CGContextRef, cg);
	} else {
		gc = MSG2(id, CLS("NSGraphicsContext"),
		          "graphicsContextWithCGContext:flipped:",
		          CGContextRef, cg, BOOL, 0);
		MV2(d->v, "displayRectIgnoringOpacity:inContext:", CGRect, b,
		    id, gc);
	}
	if (d->hl)
		CGContextFlush(cg), mak4_status_pixels_highlight(
					    CGBitmapContextGetData(cg),
					    CGBitmapContextGetBytesPerRow(cg),
					    CGBitmapContextGetWidth(cg),
					    CGBitmapContextGetHeight(cg));
	d->res = mak4_status_canvas_finish(d->c, d->cur);
}

IOSurfaceRef
mak4_status_render_cached(struct Mak4StatusCanvas *c, id rt, id v, CGFloat w,
                          CGFloat h, CGFloat sc, int hl, IOSurfaceRef cur)
{
	struct draw_ctx d = { c, rt, v, w, h, sc, hl, cur, NULL };
	if (c->drawing)
		return NULL;
	if (cur)
		CFRetain(cur);
	if (mak4_try(draw_view, &d))
		mak4_status_canvas_clear(c);
	return CFR(cur), d.res;
}
