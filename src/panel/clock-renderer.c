#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <math.h>
#include <string.h>
#include "clock-layout.h"
#include "clock-line.h"
#include "clock-renderer.h"

static void release_cf(void *slot) { CFTypeRef *p = slot; if (*p) { CFRelease(*p); *p = NULL; } }

void mak4_clock_formats_clear(struct mak4_clock_formats *f) {
	release_cf(&f->formatters[0]); release_cf(&f->formatters[1]);
	release_cf(&f->locale); release_cf(&f->timezone);
	memset(f, 0, sizeof(*f));
}

CFStringRef mak4_clock_format(struct mak4_clock_formats *f, CFAbsoluteTime when,
    int date, CFLocaleRef locale, CFTimeZoneRef zone) {
	CFDateFormatterRef *fmt;
	if (f->locale != locale || f->timezone != zone) {
		if (locale) CFRetain(locale);
		if (zone) CFRetain(zone);
		mak4_clock_formats_clear(f);
		f->locale = locale; f->timezone = zone;
	}
	fmt = &f->formatters[date != 0];
	if (!*fmt) {
		*fmt = CFDateFormatterCreate(NULL, locale,
		    date ? kCFDateFormatterShortStyle : kCFDateFormatterNoStyle,
		    date ? kCFDateFormatterNoStyle : kCFDateFormatterShortStyle);
		if (!*fmt) return NULL;
		CFDateFormatterSetProperty(*fmt, kCFDateFormatterTimeZone, zone);
	}
	return CFDateFormatterCreateStringWithAbsoluteTime(NULL, *fmt, when);
}

void mak4_clock_init(struct mak4_clock_renderer *c) {
	memset(c, 0, sizeof(*c)); c->smallFont = 11; c->defaultFont = 13; c->lastMinute = -1;
}

void mak4_clock_set_font(struct mak4_clock_renderer *c, CTFontRef font) {
	if (font) CFRetain(font);
	release_cf(&c->font);
	c->font = font;
}

void mak4_clock_set_foreground(struct mak4_clock_renderer *c, CGColorRef color) {
	if (color) CGColorRetain(color);
	if (c->foreground) CGColorRelease(c->foreground);
	c->foreground = color;
}

static void cleartext(struct mak4_clock_renderer *c) {
	release_cf(&c->time); release_cf(&c->date);
	release_cf(&c->timeText); release_cf(&c->dateText);
	c->timeWidth = c->dateWidth = c->spaceAdvance = 0;
	c->separator = c->timeHeight = c->dateHeight = 0;
	c->timeAscent = c->timeDescent = c->dateAscent = c->dateDescent = 0;
	c->content = CGSizeZero;
}

void mak4_clock_clear(struct mak4_clock_renderer *c) {
	cleartext(c);
	for (unsigned i = 0; i < 3; i++) mak4_clock_line_clear(&c->lines[i]);
	mak4_clock_formats_clear(&c->formats);
}

void mak4_clock_destroy(struct mak4_clock_renderer *c) {
	mak4_clock_clear(c); mak4_clock_set_font(c, NULL); mak4_clock_set_foreground(c, NULL);
}

void mak4_clock_build(struct mak4_clock_renderer *c, double unix_time) {
	struct mak4_clock_metrics m = mak4_clock_metrics_default();
	struct mak4_clock_fonts fonts;
	struct mak4_clock_widths w;
	struct mak4_clock_content content;
	CFAbsoluteTime now;
	CFLocaleRef locale;
	CFTimeZoneRef zone;
	CTLineRef space;

	cleartext(c);
	if (!c->enabled || !isfinite(c->contentHeight) || c->contentHeight <= 0) { mak4_clock_clear(c); return; }
	now = isfinite(unix_time) ? unix_time - kCFAbsoluteTimeIntervalSince1970 : CFAbsoluteTimeGetCurrent();
	locale = CFLocaleCopyCurrent(); zone = CFTimeZoneCopyDefault();
	c->timeText = mak4_clock_format(&c->formats, now, 0, locale, zone);
	c->dateText = mak4_clock_format(&c->formats, now, 1, locale, zone);
	CFRelease(zone); CFRelease(locale);
	m.height = c->contentHeight; m.smallFont = c->smallFont; m.defaultFont = c->defaultFont;
	fonts = mak4_clock_fonts(&m);
	c->oneLine = mak4_clock_one_line(&m);
	c->timeHeight = fonts.timeHeight; c->dateHeight = fonts.dateHeight;
	c->time = mak4_clock_line_prepare(&c->lines[0], c->timeText, c->font, c->foreground, fonts.time,
	    c->oneLine ? fonts.timeHeight : 0, &c->timeWidth, &c->timeAscent, &c->timeDescent);
	c->date = mak4_clock_line_prepare(&c->lines[1], c->dateText, c->font, c->foreground, fonts.date,
	    c->oneLine ? fonts.dateHeight : 0, &c->dateWidth, &c->dateAscent, &c->dateDescent);
	if (c->oneLine && (space = mak4_clock_line_prepare(&c->lines[2], CFSTR(" "), c->font, c->foreground,
	    fonts.dateHeight, 0, &c->spaceAdvance, NULL, NULL)))
		CFRelease(space);
	w = (struct mak4_clock_widths){c->timeWidth, 0, c->dateWidth};
	content = mak4_clock_content(&m, &fonts, &w, c->spaceAdvance);
	c->content = CGSizeMake(ceil(content.width), ceil(content.height));
	c->separator = content.separator;
	c->lastMinute = floor((now + kCFAbsoluteTimeIntervalSince1970) / 60);
}

CGRect mak4_clock_content_frame(const struct mak4_clock_renderer *c, CGRect bounds, double end) {
	return CGRectMake(bounds.size.width - end - c->content.width, c->contentBottom, c->content.width, c->contentHeight);
}

static void drawline(CGContextRef ctx, CTLineRef line, double x, double bottom, double band, double asc, double desc) {
	if (!line) return;
	CGContextSetTextPosition(ctx, x, round(bottom + (band - asc - desc) / 2 + desc));
	CTLineDraw(line, ctx);
}

void mak4_clock_draw(const struct mak4_clock_renderer *c, CGContextRef ctx, CGRect bounds, CGRect dirty, double end) {
	CGAffineTransform text;
	CGRect block, rect;
	CGPathRef path;
	double w = c->content.width, y = c->contentBottom, h = c->content.height;

	if (!c->enabled || (!c->time && !c->date) || w <= 0) return;
	block = mak4_clock_content_frame(c, bounds, end);
	block.size.height = h;
	if (!CGRectIntersectsRect(block, dirty)) return;
	text = CGContextGetTextMatrix(ctx);
	CGContextSaveGState(ctx);
	CGContextSetAlpha(ctx, 1);
	CGContextSetTextMatrix(ctx, CGAffineTransformIdentity);
	CGContextClipToRect(ctx, CGRectMake(block.origin.x, y, w, c->contentHeight));
	if (!c->oneLine) {
		drawline(ctx, c->time, block.origin.x + round((w - c->timeWidth) / 2), y + c->dateHeight, c->timeHeight, c->timeAscent, c->timeDescent);
		drawline(ctx, c->date, block.origin.x + round((w - c->dateWidth) / 2), y, c->dateHeight, c->dateAscent, c->dateDescent);
	} else {
		drawline(ctx, c->date, block.origin.x, y, h, c->dateAscent, c->dateDescent);
		if (c->date && c->separator > 0) {
			struct mak4_clock_separator sep = mak4_clock_separator(c->timeHeight, h, c->dateWidth, c->spaceAdvance, c->oneLine, 1);
			if (c->foreground) CGContextSetFillColorWithColor(ctx, c->foreground);
			else CGContextSetGrayFillColor(ctx, 0, 1);
			rect = CGRectMake(block.origin.x + sep.x, y + h - sep.y - sep.height, sep.width, sep.height);
			path = CGPathCreateWithRoundedRect(rect, sep.radius, sep.radius, NULL);
			CGContextAddPath(ctx, path); CGContextFillPath(ctx); CGPathRelease(path);
		}
		drawline(ctx, c->time, block.origin.x + w - c->timeWidth, y, h, c->timeAscent, c->timeDescent);
	}
	CGContextRestoreGState(ctx);
	CGContextSetTextMatrix(ctx, text);
}
