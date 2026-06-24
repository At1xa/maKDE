/*
 * Oxygen tray artwork as the panel draws it: 22 and 44 px PNGs per icon, and
 * the brightened Icon.active variant of Kirigami's icon shader
 * (primitives/shaders/icon.frag, highlight_amount 0.7), which works on
 * premultiplied components and keeps alpha.
 */
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <ImageIO/ImageIO.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "tray-art.h"
#include "icon-highlight.h"
#include "tray-placement.h"

static CGImageRef load(const char *name, int size);
static CGImageRef brighten(CGImageRef source);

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
	CFURLRef url;
	CGImageSourceRef source;
	CGImageRef image = NULL;

	if (snprintf(path, sizeof(path), "%s/%s/%d.png", root, name, size) >=
	    (int)sizeof(path))
		return NULL;
	url = CFURLCreateFromFileSystemRepresentation(NULL,
	    (const UInt8 *)path, (CFIndex)strlen(path), 0);
	if (!url)
		return NULL;
	if ((source = CGImageSourceCreateWithURL(url, NULL))) {
		image = CGImageSourceCreateImageAtIndex(source, 0, NULL);
		CFRelease(source);
	}
	CFRelease(url);
	return image;
}

static CGImageRef
brighten(CGImageRef source)
{
	size_t width, height;
	CGColorSpaceRef space;
	CGContextRef context;
	CGImageRef image;

	width = CGImageGetWidth(source);
	height = CGImageGetHeight(source);
	space = CGColorSpaceCreateDeviceRGB();
	context = CGBitmapContextCreate(NULL, width, height, 8, width * 4,
	    space, kCGImageAlphaPremultipliedLast);
	CGColorSpaceRelease(space);
	if (!context)
		return NULL;
	CGContextDrawImage(context, CGRectMake(0, 0, width, height), source);
	mak4_icon_highlight(CGBitmapContextGetData(context), width * height,
	    0.7);
	image = CGBitmapContextCreateImage(context);
	CGContextRelease(context);
	return image;
}

/*
 * As the Oxygen system icons were drawn in Control Center: system font at
 * 13 pt, 3 pt between label and icon.
 */
void
tray_art_draw_cell(CGContextRef context, double width, double height,
    double scale, CGImageRef icon, const char *label, CGColorRef color)
{
	const double side = 22, gap = 3;
	const void *keys[2], *values[2];
	CTFontRef font;
	CGRect placement;
	CFDictionaryRef attributes;
	CFStringRef string;
	CFAttributedStringRef text;
	CTLineRef line = NULL;
	CGFloat ascent, descent;
	double textwidth = 0, total, x;

	if (label && *label && color) {
		font = CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, 13,
		    NULL);
		keys[0] = kCTFontAttributeName;
		keys[1] = kCTForegroundColorAttributeName;
		values[0] = font;
		values[1] = color;
		attributes = CFDictionaryCreate(NULL, keys, values, 2,
		    &kCFTypeDictionaryKeyCallBacks,
		    &kCFTypeDictionaryValueCallBacks);
		string = CFStringCreateWithCString(NULL, label,
		    kCFStringEncodingUTF8);
		text = CFAttributedStringCreate(NULL, string, attributes);
		line = CTLineCreateWithAttributedString(text);
		textwidth = CTLineGetTypographicBounds(line, NULL, NULL, NULL);
		CFRelease(text);
		CFRelease(string);
		CFRelease(attributes);
		CFRelease(font);
	}
	total = (icon ? side : 0) + (line ? textwidth + (icon ? gap : 0) : 0);
	placement = tray_content_rect(CGSizeMake(width, height),
	    CGSizeMake(total, side), scale);
	x = placement.origin.x;
	if (line) {
		CTLineGetTypographicBounds(line, &ascent, &descent, NULL);
		CGContextSetTextPosition(context, x,
		    round((height - ascent + descent) / 2));
		CTLineDraw(line, context);
		CFRelease(line);
		x += textwidth + gap;
	}
	if (icon) {
		CGContextSetInterpolationQuality(context,
		    kCGInterpolationHigh);
		CGContextDrawImage(context,
		    CGRectMake(x, placement.origin.y, side, side), icon);
	}
}

CGImageRef
tray_art_create_cell(double width, double height, double scale,
    CGImageRef icon, const char *label, CGColorRef color)
{
	CGColorSpaceRef space;
	CGContextRef context;
	CGImageRef image;

	space = CGColorSpaceCreateDeviceRGB();
	context = CGBitmapContextCreate(NULL, (size_t)ceil(width * scale),
	    (size_t)ceil(height * scale), 8, 0, space,
	    kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
	CGColorSpaceRelease(space);
	if (!context)
		return NULL;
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

	if (!cache)
		cache = CFDictionaryCreateMutable(NULL, 0,
		    &kCFTypeDictionaryKeyCallBacks,
		    &kCFTypeDictionaryValueCallBacks);
	if (!cache)
		return NULL;
	key = CFStringCreateWithFormat(NULL, NULL, CFSTR("%s/%d/%d"),
	    name, retina != 0, active != 0);
	if (!key)
		return NULL;
	image = (CGImageRef)CFDictionaryGetValue(cache, key);
	if (!image) {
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
