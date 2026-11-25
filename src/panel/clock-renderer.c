#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <math.h>
#include <string.h>

#include "clock-layout.h"
#include "clock-line.h"
#include "clock-renderer.h"

static void
release_cf(void *slot)
{
	CFTypeRef *p = slot;
	if (*p) {
		CFRelease(*p);
		*p = NULL;
	}
}

void
mak4_clock_formats_clear(struct mak4_clock_formats *formats)
{
	for (unsigned i = 0; i < 2; i++)
		release_cf(&formats->formatters[i]);
	release_cf(&formats->locale);
	release_cf(&formats->timezone);
	memset(formats, 0, sizeof(*formats));
}

CFStringRef
mak4_clock_format(struct mak4_clock_formats *formats, CFAbsoluteTime when,
    int date, CFLocaleRef locale, CFTimeZoneRef zone)
{
	CFDateFormatterRef *formatter;

	if (formats->locale != locale || formats->timezone != zone) {
		if (locale) CFRetain(locale);
		if (zone) CFRetain(zone);
		mak4_clock_formats_clear(formats);
		formats->locale = locale;
		formats->timezone = zone;
	}
	formatter = &formats->formatters[date != 0];
	if (!*formatter) {
		*formatter = CFDateFormatterCreate(NULL, locale,
		    date ? kCFDateFormatterShortStyle : kCFDateFormatterNoStyle,
		    date ? kCFDateFormatterNoStyle : kCFDateFormatterShortStyle);
		if (!*formatter)
			return NULL;
		CFDateFormatterSetProperty(*formatter, kCFDateFormatterTimeZone, zone);
	}
	return CFDateFormatterCreateStringWithAbsoluteTime(NULL, *formatter, when);
}

void
mak4_clock_init(struct mak4_clock_renderer *clock)
{
	memset(clock, 0, sizeof(*clock));
	clock->smallFont = 11;
	clock->defaultFont = 13;
	clock->lastMinute = -1;
}

void
mak4_clock_set_font(struct mak4_clock_renderer *clock, CTFontRef font)
{
	if (font) CFRetain(font);
	release_cf(&clock->font);
	clock->font = font;
}

void
mak4_clock_set_foreground(struct mak4_clock_renderer *clock, CGColorRef color)
{
	if (color) CGColorRetain(color);
	if (clock->foreground) CGColorRelease(clock->foreground);
	clock->foreground = color;
}

static void
cleartext(struct mak4_clock_renderer *clock)
{
	release_cf(&clock->time);
	release_cf(&clock->date);
	release_cf(&clock->timeText);
	release_cf(&clock->dateText);
	clock->timeWidth = clock->dateWidth = clock->spaceAdvance = 0;
	clock->separator = clock->timeHeight = clock->dateHeight = 0;
	clock->timeAscent = clock->timeDescent = clock->dateAscent = clock->dateDescent = 0;
	clock->content = CGSizeZero;
}

void
mak4_clock_clear(struct mak4_clock_renderer *clock)
{
	cleartext(clock);
	for (unsigned i = 0; i < 3; i++)
		mak4_clock_line_clear(&clock->lines[i]);
	mak4_clock_formats_clear(&clock->formats);
}

void
mak4_clock_destroy(struct mak4_clock_renderer *clock)
{
	mak4_clock_clear(clock);
	mak4_clock_set_font(clock, NULL);
	mak4_clock_set_foreground(clock, NULL);
}

void
mak4_clock_build(struct mak4_clock_renderer *clock, double unix_time)
{
	struct mak4_clock_metrics metrics = mak4_clock_metrics_default();
	struct mak4_clock_fonts fonts;
	struct mak4_clock_widths widths;
	struct mak4_clock_content content;
	CFAbsoluteTime now;
	CFLocaleRef locale;
	CFTimeZoneRef zone;
	CTLineRef space;

	cleartext(clock);
	if (!clock->enabled || !isfinite(clock->contentHeight) || clock->contentHeight <= 0) {
		mak4_clock_clear(clock);
		return;
	}
	now = isfinite(unix_time) ? unix_time - kCFAbsoluteTimeIntervalSince1970 :
	    CFAbsoluteTimeGetCurrent();
	locale = CFLocaleCopyCurrent();
	zone = CFTimeZoneCopyDefault();
	clock->timeText = mak4_clock_format(&clock->formats, now, 0, locale, zone);
	clock->dateText = mak4_clock_format(&clock->formats, now, 1, locale, zone);
	CFRelease(zone);
	CFRelease(locale);
	metrics.height = clock->contentHeight;
	metrics.smallFont = clock->smallFont;
	metrics.defaultFont = clock->defaultFont;
	fonts = mak4_clock_fonts(&metrics);
	clock->oneLine = mak4_clock_one_line(&metrics);
	clock->timeHeight = fonts.timeHeight;
	clock->dateHeight = fonts.dateHeight;
	clock->time = mak4_clock_line_prepare(&clock->lines[0], clock->timeText,
	    clock->font, clock->foreground, fonts.time,
	    clock->oneLine ? fonts.timeHeight : 0,
	    &clock->timeWidth, &clock->timeAscent, &clock->timeDescent);
	clock->date = mak4_clock_line_prepare(&clock->lines[1], clock->dateText,
	    clock->font, clock->foreground, fonts.date,
	    clock->oneLine ? fonts.dateHeight : 0,
	    &clock->dateWidth, &clock->dateAscent, &clock->dateDescent);
	if (clock->oneLine && (space = mak4_clock_line_prepare(&clock->lines[2], CFSTR(" "),
	    clock->font, clock->foreground, fonts.dateHeight, 0,
	    &clock->spaceAdvance, NULL, NULL)))
		CFRelease(space);
	widths = (struct mak4_clock_widths){clock->timeWidth, 0, clock->dateWidth};
	content = mak4_clock_content(&metrics, &fonts, &widths, clock->spaceAdvance);
	clock->content = CGSizeMake(ceil(content.width), ceil(content.height));
	clock->separator = content.separator;
	clock->lastMinute = floor((now + kCFAbsoluteTimeIntervalSince1970) / 60);
}

CGRect
mak4_clock_content_frame(const struct mak4_clock_renderer *clock, CGRect bounds, double end)
{
	return CGRectMake(bounds.size.width - end - clock->content.width,
	    clock->contentBottom, clock->content.width, clock->contentHeight);
}

static void
drawline(CGContextRef context, CTLineRef line, double x, double bottom,
    double band, double ascent, double descent)
{
	if (!line)
		return;
	CGContextSetTextPosition(context, x, round(bottom + (band - ascent - descent) / 2 + descent));
	CTLineDraw(line, context);
}

void
mak4_clock_draw(const struct mak4_clock_renderer *c, CGContextRef context,
    CGRect bounds, CGRect dirty, double end)
{
	CGAffineTransform text;
	CGRect block, rect;
	CGPathRef path;
	double width = c->content.width, y = c->contentBottom, height = c->content.height;

	if (!c->enabled || (!c->time && !c->date) || width <= 0)
		return;
	block = mak4_clock_content_frame(c, bounds, end);
	block.size.height = height;
	if (!CGRectIntersectsRect(block, dirty))
		return;
	text = CGContextGetTextMatrix(context);
	CGContextSaveGState(context);
	CGContextSetAlpha(context, 1);
	CGContextSetTextMatrix(context, CGAffineTransformIdentity);
	CGContextClipToRect(context, CGRectMake(block.origin.x, y, width, c->contentHeight));
	if (!c->oneLine) {
		drawline(context, c->time, block.origin.x + round((width - c->timeWidth) / 2),
		    y + c->dateHeight, c->timeHeight, c->timeAscent, c->timeDescent);
		drawline(context, c->date, block.origin.x + round((width - c->dateWidth) / 2),
		    y, c->dateHeight, c->dateAscent, c->dateDescent);
	} else {
		drawline(context, c->date, block.origin.x, y, height,
		    c->dateAscent, c->dateDescent);
		if (c->date && c->separator > 0) {
			struct mak4_clock_separator sep = mak4_clock_separator(c->timeHeight, height,
			    c->dateWidth, c->spaceAdvance, c->oneLine, 1);
			if (c->foreground)
				CGContextSetFillColorWithColor(context, c->foreground);
			else
				CGContextSetGrayFillColor(context, 0, 1);
			rect = CGRectMake(block.origin.x + sep.x,
			    y + height - sep.y - sep.height, sep.width, sep.height);
			path = CGPathCreateWithRoundedRect(rect, sep.radius, sep.radius, NULL);
			CGContextAddPath(context, path);
			CGContextFillPath(context);
			CGPathRelease(path);
		}
		drawline(context, c->time, block.origin.x + width - c->timeWidth,
		    y, height, c->timeAscent, c->timeDescent);
	}
	CGContextRestoreGState(context);
	CGContextSetTextMatrix(context, text);
}
