/* Requires CoreText and CoreGraphics. */
struct mkd_clock_line {
	CFStringRef text;
	CFLocaleRef locale;
	CTFontRef font;
	CGColorRef color;
	CTLineRef line;
	double pixel, band, width, ascent, descent;
};
