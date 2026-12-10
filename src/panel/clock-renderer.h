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
	double timeWidth, dateWidth, spaceAdvance, separator, timeHeight,
		dateHeight, timeAscent, timeDescent, dateAscent, dateDescent;
	CGSize content;
	double lastMinute;
	CTFontRef font;
	CGColorRef foreground;
	struct mak4_clock_line lines[3];
	struct mak4_clock_formats formats;
};
void mak4_clock_formats_clear(struct mak4_clock_formats *);
void mak4_clock_init(struct mak4_clock_renderer *);
void mak4_clock_destroy(struct mak4_clock_renderer *);
void mak4_clock_set_font(struct mak4_clock_renderer *, CTFontRef);
void mak4_clock_set_foreground(struct mak4_clock_renderer *, CGColorRef);
void mak4_clock_build(struct mak4_clock_renderer *, double);
CGRect mak4_clock_content_frame(const struct mak4_clock_renderer *, CGRect,
                                double);
void mak4_clock_draw(const struct mak4_clock_renderer *, CGContextRef, CGRect,
                     CGRect, double);
