/* Shared C image decoding, RGBA measurement and icon fitting. */
#ifndef MAK4_IMAGE_H
#define MAK4_IMAGE_H

#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Draw into caller-owned premultiplied sRGB RGBA8 storage. */
static inline int
mak4_image_draw_pixels(CGImageRef image, void *pixels, size_t w, size_t h)
{
	CGColorSpaceRef cs;
	CGContextRef ctx;

	cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	ctx = CGBitmapContextCreate(pixels, w, h, 8, w * 4, cs,
    (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
	CGColorSpaceRelease(cs);
	if (!ctx)
		return 0;
	CGContextDrawImage(ctx, CGRectMake(0, 0, (CGFloat)w, (CGFloat)h), image);
	CGContextRelease(ctx);
	return 1;
}

static inline unsigned char *
mak4_image_pixels_limit(CGImageRef image, size_t *out_w, size_t *out_h,
    size_t maximum)
{
	size_t w, h;
	unsigned char *buf;

	if (!image)
		return NULL;
	w = CGImageGetWidth(image);
	h = CGImageGetHeight(image);
	if (!w || !h || w > maximum || h > maximum)
		return NULL;
	buf = (unsigned char *)calloc(w * h * 4, 1);
	if (!buf)
		return NULL;
	if (!mak4_image_draw_pixels(image, buf, w, h)) {
		free(buf);
		return NULL;
	}
	if (out_w)
		*out_w = w;
	if (out_h)
		*out_h = h;
	return buf;
}

static inline unsigned char *
mak4_image_pixels(CGImageRef image, size_t *out_w, size_t *out_h)
{
	return mak4_image_pixels_limit(image, out_w, out_h, 4096);
}

static inline CGRect
mak4_image_alpha_bounds(const unsigned char *rgba, int w, int h, int threshold)
{
	int minx = w, miny = h, maxx = -1, maxy = -1;
	int x, y;

	for (y = 0; y < h; ++y) {
		for (x = 0; x < w; ++x) {
			if (rgba[((size_t)y * (size_t)w + (size_t)x) * 4 + 3] >= threshold) {
				if (x < minx) minx = x;
				if (y < miny) miny = y;
				if (x > maxx) maxx = x;
				if (y > maxy) maxy = y;
			}
		}
	}
	if (maxx < minx)
		return CGRectNull;
	return CGRectMake(minx, miny, maxx - minx + 1, maxy - miny + 1);
}

static inline int
mak4_image_equal(CGImageRef a, CGImageRef b)
{
	size_t wa, ha, wb, hb;
	unsigned char *pa, *pb;
	int same;

	if (!a || !b)
		return 0;
	if (CGImageGetWidth(a) != CGImageGetWidth(b) ||
	    CGImageGetHeight(a) != CGImageGetHeight(b))
		return 0;
	pa = mak4_image_pixels(a, &wa, &ha);
	pb = mak4_image_pixels(b, &wb, &hb);
	same = pa && pb && wa == wb && ha == hb &&
	       memcmp(pa, pb, wa * ha * 4) == 0;
	free(pa);
	free(pb);
	return same;
}

static inline CGImageRef
mak4_image_load(const char *path)
{
	CFURLRef url;
	CGImageSourceRef src;
	CGImageRef img;

	if (!path || !*path)
		return NULL;
	url = CFURLCreateFromFileSystemRepresentation(NULL,
	    (const UInt8 *)path, (CFIndex)strlen(path), false);
	if (!url)
		return NULL;
	src = CGImageSourceCreateWithURL(url, NULL);
	CFRelease(url);
	if (!src)
		return NULL;
	img = CGImageSourceCreateImageAtIndex(src, 0, NULL);
	CFRelease(src);
	return img;
}

static inline CGImageRef
mak4_image_fitted(CGImageRef input, CGImageRef original, const char **err)
{
	size_t sw, sh, w, h;
	unsigned char *src = mak4_image_pixels(input, &sw, &sh);
	unsigned char *ref = mak4_image_pixels(original, &w, &h);
	CGRect sb, rb;
	double sx, sy, scale, x, top;
	CGColorSpaceRef cs;
	CGContextRef ctx;
	CGImageRef out;

	if (!src || !ref) {
		free(src);
		free(ref);
		if (err) *err = "Unsupported image dimensions";
		return NULL;
	}
	sb = mak4_image_alpha_bounds(src, (int)sw, (int)sh, 128);
	rb = mak4_image_alpha_bounds(ref, (int)w, (int)h, 128);
	free(src);
	free(ref);
	if (CGRectIsNull(sb) || CGRectIsNull(rb)) {
		if (err) *err = "Image must have a visible body (alpha >= 128)";
		return NULL;
	}
	sx = rb.size.width / sb.size.width;
	sy = rb.size.height / sb.size.height;
	scale = sx < sy ? sx : sy;
	x = round(rb.origin.x + (rb.size.width - sb.size.width * scale) / 2.0) -
	    sb.origin.x * scale;
	top = round(rb.origin.y + (rb.size.height - sb.size.height * scale) / 2.0) -
	      sb.origin.y * scale;
	cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	ctx = CGBitmapContextCreate(NULL, w, h, 8, w * 4, cs,
    (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
	CGColorSpaceRelease(cs);
	if (!ctx) {
		if (err) *err = "Cannot fit image";
		return NULL;
	}
	CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
	CGContextDrawImage(ctx, CGRectMake(x, (double)h - top - (double)sh * scale,
	    (double)sw * scale, (double)sh * scale), input);
	out = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	if (!out && err)
		*err = "Cannot fit image";
	return out;
}

#endif
