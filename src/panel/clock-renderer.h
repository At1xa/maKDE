#ifndef MAK4_CLOCK_RENDERER_H
#define MAK4_CLOCK_RENDERER_H

/* Requires CoreText, CoreGraphics and clock-line.h. Zero before first use. */
struct mak4_clock_formats {
	CFLocaleRef locale;
	CFTimeZoneRef timezone;
	CFDateFormatterRef formatters[2];
};

struct mak4_clock_renderer {
	int enabled, oneLine;
	double smallFont, defaultFont, contentHeight, contentBottom;
	CTLineRef time, date;
	CFStringRef timeText, dateText;
	double timeWidth, dateWidth, spaceAdvance, separator;
	double timeHeight, dateHeight;
	double timeAscent, timeDescent, dateAscent, dateDescent;
	CGSize content;
	double lastMinute;
	CTFontRef font;
	CGColorRef foreground;
	struct mak4_clock_line lines[3];
	struct mak4_clock_formats formats;
};

#ifdef __cplusplus
extern "C" {
#endif
void mak4_clock_formats_clear(struct mak4_clock_formats *formats);
CFStringRef mak4_clock_format(struct mak4_clock_formats *formats,
    CFAbsoluteTime when, int date, CFLocaleRef locale, CFTimeZoneRef zone)
    CF_RETURNS_RETAINED;
void mak4_clock_init(struct mak4_clock_renderer *clock);
void mak4_clock_clear(struct mak4_clock_renderer *clock);
void mak4_clock_destroy(struct mak4_clock_renderer *clock);
void mak4_clock_set_font(struct mak4_clock_renderer *clock, CTFontRef font);
void mak4_clock_set_foreground(struct mak4_clock_renderer *clock,
    CGColorRef color);
/* unix_time NAN selects the current time. */
void mak4_clock_build(struct mak4_clock_renderer *clock, double unix_time);
CGRect mak4_clock_content_frame(const struct mak4_clock_renderer *clock,
    CGRect bounds, double end);
void mak4_clock_draw(const struct mak4_clock_renderer *clock,
    CGContextRef context, CGRect bounds, CGRect dirty, double end);
#ifdef __cplusplus
}
#endif
#endif
