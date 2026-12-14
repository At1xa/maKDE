struct mkd_clock_formats {
	CFLocaleRef locale;
	CFTimeZoneRef timezone;
	CFDateFormatterRef formatters[2];
};
struct mkd_clock_renderer {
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
	struct mkd_clock_line lines[3];
	struct mkd_clock_formats formats;
};
void mkd_clock_formats_clear(struct mkd_clock_formats *);
void mkd_clock_init(struct mkd_clock_renderer *);
void mkd_clock_destroy(struct mkd_clock_renderer *);
void mkd_clock_set_font(struct mkd_clock_renderer *, CTFontRef);
void mkd_clock_set_foreground(struct mkd_clock_renderer *, CGColorRef);
void mkd_clock_build(struct mkd_clock_renderer *, double);
CGRect mkd_clock_content_frame(const struct mkd_clock_renderer *, CGRect,
                                double);
void mkd_clock_draw(const struct mkd_clock_renderer *, CGContextRef, CGRect,
                     CGRect, double);
