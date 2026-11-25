/* Tray artwork as the panel draws it: 22/44 px PNGs + Kirigami active highlight. */
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <ImageIO/ImageIO.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "tray-art.h"
#include "../image.h"
#include "../text-line.h"
#include "icon-highlight.h"
#include "tray-placement.h"

static char root[PATH_MAX];
static CFMutableDictionaryRef cache;

void
tray_art_root(const char *dir)
{
	if (cache) CFRelease(cache);
	cache = NULL;
	snprintf(root, sizeof(root), "%s", dir);
}

static CGImageRef
load(const char *name, int size)
{
	char path[PATH_MAX];
	return snprintf(path, sizeof(path), "%s/%s/%d.png", root, name, size) >= (int)sizeof(path) ?
	    NULL : mak4_image_load(path);
}

static CGImageRef
brighten(CGImageRef source)
{
	size_t width = CGImageGetWidth(source), height = CGImageGetHeight(source);
	CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
	CGContextRef context = CGBitmapContextCreate(NULL, width, height, 8, width * 4,
	    space, kCGImageAlphaPremultipliedLast);
	CGImageRef image;

	CGColorSpaceRelease(space);
	if (!context) return NULL;
	CGContextDrawImage(context, CGRectMake(0, 0, width, height), source);
	mak4_icon_highlight(CGBitmapContextGetData(context), width * height, 0.7);
	image = CGBitmapContextCreateImage(context);
	CGContextRelease(context);
	return image;
}

void
tray_art_draw_cell(CGContextRef context, double width, double height,
    double scale, CGImageRef icon, const char *label, CGColorRef color)
{
	const double side = 22, gap = 3;
	CGRect placement;
	CTLineRef line = NULL;
	CGFloat ascent, descent;
	double textwidth = 0, total, x;

	if (label && *label && color) {
		CFStringRef s = CFStringCreateWithCString(NULL, label, kCFStringEncodingUTF8);
		if ((line = mak4_text_line(s, NULL, color, 13)))
			textwidth = CTLineGetTypographicBounds(line, NULL, NULL, NULL);
		if (s) CFRelease(s);
	}
	total = (icon ? side : 0) + (line ? textwidth + (icon ? gap : 0) : 0);
	placement = tray_content_rect(CGSizeMake(width, height), CGSizeMake(total, side), scale);
	x = placement.origin.x;
	if (line) {
		CTLineGetTypographicBounds(line, &ascent, &descent, NULL);
		CGContextSetTextPosition(context, x, round((height - ascent + descent) / 2));
		CTLineDraw(line, context);
		CFRelease(line);
		x += textwidth + gap;
	}
	if (icon) {
		CGContextSetInterpolationQuality(context, kCGInterpolationHigh);
		CGContextDrawImage(context, CGRectMake(x, placement.origin.y, side, side), icon);
	}
}

CGImageRef
tray_art_create_cell(double width, double height, double scale,
    CGImageRef icon, const char *label, CGColorRef color)
{
	CGColorSpaceRef space;
	CGContextRef context;
	CGImageRef image;

	if (!isfinite(width) || !isfinite(height) || !isfinite(scale) ||
	    width <= 0 || height <= 0 || scale <= 0)
		return NULL;
	space = CGColorSpaceCreateDeviceRGB();
	context = CGBitmapContextCreate(NULL, (size_t)ceil(width * scale),
	    (size_t)ceil(height * scale), 8, 0, space,
	    kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);

	CGColorSpaceRelease(space);
	if (!context) return NULL;
	CGContextScaleCTM(context, scale, scale);
	tray_art_draw_cell(context, width, height, scale, icon, label, color);
	image = CGBitmapContextCreateImage(context);
	CGContextRelease(context);
	return image;
}

CGImageRef
tray_art(const char *name, int retina, int active)
{
	CGImageRef image, plain;
	CFStringRef key;

	if (!cache && !(cache = CFDictionaryCreateMutable(NULL, 0,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks)))
		return NULL;
	if (!(key = CFStringCreateWithFormat(NULL, NULL, CFSTR("%s/%d/%d"),
	    name, retina != 0, active != 0)))
		return NULL;
	if (!(image = (CGImageRef)CFDictionaryGetValue(cache, key))) {
		if (active) {
			plain = tray_art(name, retina, 0);
			image = plain ? brighten(plain) : NULL;
			if (plain && !image) {
				CFRelease(key);
				return plain;
			}
		} else if (!(image = load(name, retina ? 44 : 22))) {
			image = load(name, retina ? 22 : 44);
		}
		if (image) {
			CFDictionarySetValue(cache, key, image);
			CGImageRelease(image);
		}
	}
	CFRelease(key);
	return image;
}
