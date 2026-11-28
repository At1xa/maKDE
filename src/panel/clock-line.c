#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <math.h>
#include <string.h>
#include "clock-line.h"
#include "../text-line.h"

static CTLineRef line(CFStringRef text, CTFontRef src, CGColorRef color, double pixel) {
	CGColorRef fg = color ? CGColorRetain(color) : CGColorCreateGenericGray(0, 1);
	CTLineRef res;
	if (!fg) return NULL;
	res = mak4_text_line(text, src, fg, pixel);
	CGColorRelease(fg);
	return res;
}

static int equal(CFTypeRef a, CFTypeRef b) { return a == b || (a && b && CFEqual(a, b)); }

CTLineRef mak4_clock_line_prepare(struct mak4_clock_line *c, CFStringRef text, CTFontRef font, CGColorRef color,
    double pixel, double band, double *width, double *ascent, double *descent) {
	struct mak4_clock_line next = {0};
	CGFloat above, below;
	CFLocaleRef locale;
	if (width) *width = 0;
	if (ascent) *ascent = 0;
	if (descent) *descent = 0;
	if (!text || !isfinite(pixel) || pixel <= 0 || !isfinite(band) || band < 0 || !(locale = CFLocaleCopyCurrent())) return NULL;
	if (!c->line || c->pixel != pixel || c->band != band || !equal(c->locale, locale) ||
	    !equal(c->text, text) || !equal(c->font, font) || !equal(c->color, color)) {
		if (!(next.line = line(text, font, color, pixel))) { CFRelease(locale); return NULL; }
		next.width = CTLineGetTypographicBounds(next.line, &above, &below, NULL);
		if (band > 0 && above + below > band) {
			CFRelease(next.line);
			if (!(next.line = line(text, font, color, pixel * band / (above + below)))) { CFRelease(locale); return NULL; }
			next.width = CTLineGetTypographicBounds(next.line, &above, &below, NULL);
		}
		next.ascent = above; next.descent = below; next.text = CFRetain(text); next.locale = CFRetain(locale);
		next.font = font ? (CTFontRef)CFRetain(font) : NULL; next.color = color ? CGColorRetain(color) : NULL;
		next.pixel = pixel; next.band = band;
		mak4_clock_line_clear(c); *c = next;
	}
	CFRelease(locale);
	if (width) *width = c->width;
	if (ascent) *ascent = c->ascent;
	if (descent) *descent = c->descent;
	return (CTLineRef)CFRetain(c->line);
}

void mak4_clock_line_clear(struct mak4_clock_line *c) {
	if (c->text) CFRelease(c->text);
	if (c->locale) CFRelease(c->locale);
	if (c->font) CFRelease(c->font);
	if (c->color) CGColorRelease(c->color);
	if (c->line) CFRelease(c->line);
	memset(c, 0, sizeof(*c));
}
