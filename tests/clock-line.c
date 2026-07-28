#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/panel/clock-line.h"

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
                exit(1); \
        } \
} while (0)

int
main(void)
{
	struct mak4_clock_line cache = {0};
	CTFontRef font, other;
	CGColorRef color;
	CTLineRef first, next;
	CFStringRef text;
	double width, ascent, descent;

	font = CTFontCreateWithName(CFSTR("Helvetica"), 14, NULL);
	other = CTFontCreateWithName(CFSTR("Courier"), 14, NULL);
	color = CGColorCreateGenericGray(1, 1);
	first = mak4_clock_line_prepare(&cache, CFSTR("12:34"), font,
	    NULL, 22, 22, &width, &ascent, &descent);
	CHECK(first && width > 0 && ascent + descent <= 22.000001);
	text = CFStringCreateWithCString(NULL, "12:34", kCFStringEncodingUTF8);
	next = mak4_clock_line_prepare(&cache, text, font, NULL, 22, 22,
	    NULL, NULL, NULL);
	CHECK(first == next);
	CFRelease(next);
	CFRelease(text);
	next = mak4_clock_line_prepare(&cache, CFSTR("12:35"), font,
	    NULL, 22, 22, NULL, NULL, NULL);
	CHECK(next && next != first);
	CFRelease(first);
	first = next;
	next = mak4_clock_line_prepare(&cache, CFSTR("12:35"), other,
	    NULL, 22, 22, NULL, NULL, NULL);
	CHECK(next && next != first);
	CFRelease(first);
	first = next;
	next = mak4_clock_line_prepare(&cache, CFSTR("12:35"), other,
	    color, 22, 22, NULL, NULL, NULL);
	CHECK(next && next != first);
	CFRelease(first);
	first = next;
	next = mak4_clock_line_prepare(&cache, CFSTR("12:35"), other,
	    color, 22, 12, &width, &ascent, &descent);
	CHECK(next && next != first && ascent + descent <= 12.000001);
	CFRelease(first);
	first = next;
	next = mak4_clock_line_prepare(&cache, CFSTR("12:35"), other,
	    color, 20, 12, NULL, NULL, NULL);
	CHECK(next && next != first);
	CFRelease(first);
	first = next;
	CHECK(!mak4_clock_line_prepare(&cache, CFSTR("12:35"), other,
	    color, NAN, 12, &width, &ascent, &descent));
	CHECK(width == 0 && ascent == 0 && descent == 0 &&
	    cache.line == first);
	next = mak4_clock_line_prepare(&cache, CFSTR("12:35"), other,
	    color, 20, 12, NULL, NULL, NULL);
	CHECK(next == first);
	CFRelease(next);
	mak4_clock_line_clear(&cache);
	CHECK(!cache.line && !cache.text && !cache.locale &&
	    !cache.font && !cache.color);
	CHECK(CTLineGetGlyphCount(first) == 5);
	CFRelease(first);
	mak4_clock_line_clear(&cache);
	CGColorRelease(color);
	CFRelease(other);
	CFRelease(font);
	puts("PASS: clock line reuse, fitting, key changes, failure recovery "
	    "and independent caller lifetime");
	return 0;
}
