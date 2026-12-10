/* Requires CoreText and CoreGraphics. */
struct mak4_clock_line {
	CFStringRef text;
	CFLocaleRef locale;
	CTFontRef font;
	CGColorRef color;
	CTLineRef line;
	double pixel, band, width, ascent, descent;
};
