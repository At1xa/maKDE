#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <ImageIO/ImageIO.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../image.h"
#include "../text-line.h"
#include "icon-highlight.h"
#include "tray-art.h"
#include "tray-placement.h"

static char root[PATH_MAX];
static CFMutableDictionaryRef cache;

void
tray_art_root(const char *dir)
{
	if (cache)
		CFRelease(cache);
	cache = NULL;
	snprintf(root, sizeof(root), "%s", dir);
}

static CGImageRef
load(const char *name, int size)
{
	char path[PATH_MAX];

	return snprintf(path, sizeof(path), "%s/%s/%d.png", root, name,
	                size) >= (int)sizeof(path) ?
	               NULL :
	               mak4_image_load(path);
}

static CGImageRef
brighten(CGImageRef src)
{
	size_t w = CGImageGetWidth(src), h = CGImageGetHeight(src);
	CGColorSpaceRef sp = CGColorSpaceCreateDeviceRGB();
	CGContextRef ctx = CGBitmapContextCreate(
		NULL, w, h, 8, w * 4, sp, kCGImageAlphaPremultipliedLast);
	CGImageRef img;

	CGColorSpaceRelease(sp);
	if (!ctx)
		return NULL;
	CGContextDrawImage(ctx, CGRectMake(0, 0, w, h), src);
	mak4_icon_highlight(CGBitmapContextGetData(ctx), w * h, 0.7);
	img = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	return img;
}

void
tray_art_draw_cell(CGContextRef ctx, double w, double h, double scale,
                   CGImageRef icon, const char *label, CGColorRef color)
{
	const double side = 22, gap = 3;
	CGRect p;
	CTLineRef line = NULL;
	CGFloat asc, desc;
	double tw = 0, total, x;

	if (label && *label && color) {
		CFStringRef s = CFStringCreateWithCString(
			NULL, label, kCFStringEncodingUTF8);

		if ((line = mak4_text_line(s, NULL, color, 13)))
			tw = CTLineGetTypographicBounds(line, NULL, NULL,
			                                NULL);
		if (s)
			CFRelease(s);
	}
	total = (icon ? side : 0) + (line ? tw + (icon ? gap : 0) : 0);
	p = tray_content_rect(CGSizeMake(w, h), CGSizeMake(total, side),
	                      scale);
	x = p.origin.x;
	if (line) {
		CTLineGetTypographicBounds(line, &asc, &desc, NULL);
		CGContextSetTextPosition(ctx, x, round((h - asc + desc) / 2));
		CTLineDraw(line, ctx);
		CFRelease(line);
		x += tw + gap;
	}
	if (icon) {
		CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
		CGContextDrawImage(ctx, CGRectMake(x, p.origin.y, side, side),
		                   icon);
	}
}

CGImageRef
tray_art_create_cell(double w, double h, double scale, CGImageRef icon,
                     const char *label, CGColorRef color)
{
	CGColorSpaceRef sp;
	CGContextRef ctx;
	CGImageRef img;

	if (!isfinite(w) || !isfinite(h) || !isfinite(scale) || w <= 0 ||
	    h <= 0 || scale <= 0)
		return NULL;
	sp = CGColorSpaceCreateDeviceRGB();
	ctx = CGBitmapContextCreate(NULL, (size_t)ceil(w * scale),
	                            (size_t)ceil(h * scale), 8, 0, sp,
	                            kCGImageAlphaPremultipliedFirst |
	                                    kCGBitmapByteOrder32Little);
	CGColorSpaceRelease(sp);
	if (!ctx)
		return NULL;
	CGContextScaleCTM(ctx, scale, scale);
	tray_art_draw_cell(ctx, w, h, scale, icon, label, color);
	img = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	return img;
}

CGImageRef
tray_art(const char *name, int retina, int active)
{
	CGImageRef img, plain;
	CFStringRef key;

	if (!cache && !(cache = CFDictionaryCreateMutable(
				NULL, 0, &kCFTypeDictionaryKeyCallBacks,
				&kCFTypeDictionaryValueCallBacks)))
		return NULL;
	if (!(key = CFStringCreateWithFormat(NULL, NULL, CFSTR("%s/%d/%d"),
	                                     name, retina != 0, active != 0)))
		return NULL;
	if (!(img = (CGImageRef)CFDictionaryGetValue(cache, key))) {
		if (active) {
			plain = tray_art(name, retina, 0);
			img = plain ? brighten(plain) : NULL;
			if (plain && !img) {
				CFRelease(key);
				return plain;
			}
		} else if (!(img = load(name, retina ? 44 : 22))) {
			img = load(name, retina ? 22 : 44);
		}
		if (img) {
			CFDictionarySetValue(cache, key, img);
			CGImageRelease(img);
		}
	}
	CFRelease(key);
	return img;
}
