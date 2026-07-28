/* Requires CoreText and CoreGraphics. One cache belongs to one renderer line. */
#ifndef MAK4_CLOCK_LINE_H
#define MAK4_CLOCK_LINE_H

struct mak4_clock_line {
	CFStringRef text;
	CFLocaleRef locale;
	CTFontRef font;
	CGColorRef color;
	CTLineRef line;
	double pixel, band, width, ascent, descent;
};

#ifdef __cplusplus
extern "C" {
#endif

CTLineRef mak4_clock_line_prepare(struct mak4_clock_line *cache,
    CFStringRef text, CTFontRef font, CGColorRef color, double pixel,
    double band, double *width, double *ascent, double *descent)
    CF_RETURNS_RETAINED;
void mak4_clock_line_clear(struct mak4_clock_line *cache);

#ifdef __cplusplus
}
#endif
#endif
