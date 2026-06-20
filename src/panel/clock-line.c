#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <math.h>
#include <string.h>

#include "clock-line.h"

static CTLineRef
line(CFStringRef text, CTFontRef source, CGColorRef color, double pixel)
{
	const void *keys[] = {kCTFontAttributeName,
	    kCTForegroundColorAttributeName};
	const void *values[2];
	CTFontRef font;
	CGColorRef foreground;
	CFDictionaryRef attributes;
	CFAttributedStringRef string;
	CTLineRef result;

	font = source ? CTFontCreateCopyWithAttributes(source, pixel, NULL,
	    NULL) : CTFontCreateUIFontForLanguage(kCTFontUIFontSystem,
	    pixel, NULL);
	foreground = color ? CGColorRetain(color) :
	    CGColorCreateGenericGray(0, 1);
	if (!font || !foreground) {
		if (font)
			CFRelease(font);
		if (foreground)
			CGColorRelease(foreground);
		return NULL;
	}
	values[0] = font;
	values[1] = foreground;
	attributes = CFDictionaryCreate(NULL, keys, values, 2,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	string = attributes ? CFAttributedStringCreate(NULL, text,
	    attributes) : NULL;
	result = string ? CTLineCreateWithAttributedString(string) : NULL;
	if (string)
		CFRelease(string);
	if (attributes)
		CFRelease(attributes);
	CGColorRelease(foreground);
	CFRelease(font);
	return result;
}

static int
equal(CFTypeRef a, CFTypeRef b)
{
	return a == b || (a && b && CFEqual(a, b));
}

CTLineRef
mak4_clock_line_prepare(struct mak4_clock_line *cache, CFStringRef text,
    CTFontRef font, CGColorRef color, double pixel, double band,
    double *width, double *ascent, double *descent)
{
	struct mak4_clock_line next = {0};
	CGFloat above, below;
	CFLocaleRef locale;

	if (width)
		*width = 0;
	if (ascent)
		*ascent = 0;
	if (descent)
		*descent = 0;
	if (!text || !isfinite(pixel) || pixel <= 0 ||
	    !isfinite(band) || band < 0)
		return NULL;
	locale = CFLocaleCopyCurrent();
	if (!locale)
		return NULL;
	if (!cache->line || cache->pixel != pixel || cache->band != band ||
	    !equal(cache->locale, locale) ||
	    !equal(cache->text, text) || !equal(cache->font, font) ||
	    !equal(cache->color, color)) {
		next.line = line(text, font, color, pixel);
		if (!next.line) {
			CFRelease(locale);
			return NULL;
		}
		next.width = CTLineGetTypographicBounds(next.line, &above,
		    &below, NULL);
		if (band > 0 && above + below > band) {
			CFRelease(next.line);
			next.line = line(text, font, color,
			    pixel * band / (above + below));
			if (!next.line) {
				CFRelease(locale);
				return NULL;
			}
			next.width = CTLineGetTypographicBounds(next.line,
			    &above, &below, NULL);
		}
		next.ascent = above;
		next.descent = below;
		next.text = CFRetain(text);
		next.locale = CFRetain(locale);
		next.font = font ? (CTFontRef)CFRetain(font) : NULL;
		next.color = color ? CGColorRetain(color) : NULL;
		next.pixel = pixel;
		next.band = band;
		mak4_clock_line_clear(cache);
		*cache = next;
	}
	CFRelease(locale);
	if (width)
		*width = cache->width;
	if (ascent)
		*ascent = cache->ascent;
	if (descent)
		*descent = cache->descent;
	return (CTLineRef)CFRetain(cache->line);
}

void
mak4_clock_line_clear(struct mak4_clock_line *cache)
{
	if (cache->text)
		CFRelease(cache->text);
	if (cache->locale)
		CFRelease(cache->locale);
	if (cache->font)
		CFRelease(cache->font);
	if (cache->color)
		CGColorRelease(cache->color);
	if (cache->line)
		CFRelease(cache->line);
	memset(cache, 0, sizeof(*cache));
}
