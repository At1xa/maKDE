#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/text-line.h"

#define CHECK(e) do { \
	if (!(e)) { \
		fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
		exit(1); \
	} \
} while (0)

int
main(void)
{
	CTFontRef font, used;
	CGColorRef color;
	CFStringRef text, family, actual;
	CTLineRef measured, drawn;
	CFDictionaryRef attributes;
	CFArrayRef runs;
	double width;

	font = CTFontCreateWithName(CFSTR("Helvetica"), 18, NULL);
	color = CGColorCreateSRGB(0.2, 0.4, 0.8, 1);
	text = CFStringCreateWithCString(NULL, "12:34", kCFStringEncodingUTF8);
	CHECK(font && color && text);
	family = CTFontCopyFamilyName(font);
	measured = mak4_text_line(text, font, NULL, 13.5);
	drawn = mak4_text_line(text, font, color, 13.5);
	CHECK(measured && drawn && family);
	CFRelease(font);
	CGColorRelease(color);
	CFRelease(text);
	width = CTLineGetTypographicBounds(measured, NULL, NULL, NULL);
	CHECK(width > 0 && fabs(width - CTLineGetTypographicBounds(drawn,
	    NULL, NULL, NULL)) < 1e-6);
	runs = CTLineGetGlyphRuns(measured);
	CHECK(CFArrayGetCount(runs) > 0);
	attributes = CTRunGetAttributes(CFArrayGetValueAtIndex(runs, 0));
	CHECK(!CFDictionaryContainsKey(attributes, kCTForegroundColorAttributeName));
	used = CFDictionaryGetValue(attributes, kCTFontAttributeName);
	CHECK(used && fabs(CTFontGetSize(used) - 13.5) < 1e-6);
	actual = CTFontCopyFamilyName(used);
	CHECK(actual && CFEqual(actual, family));
	CFRelease(actual);
	CFRelease(family);
	CFRelease(measured);
	CHECK(CTLineGetGlyphCount(drawn) == 5);
	CFRelease(drawn);
	CHECK(!mak4_text_line(NULL, NULL, NULL, 13));
	puts("PASS: text measurement matches drawing, font family and size "
	    "survive input release, and lines have independent lifetimes");
	return 0;
}
