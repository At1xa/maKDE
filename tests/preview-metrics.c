#include <CoreText/CoreText.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/panel/preview-metrics.h"

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
                exit(1); \
        } \
} while (0)

static void
resolve(void *context, double width, double height,
    struct mak4_preview_geometry *out)
{
	unsigned *calls = context;

	++*calls;
	*out = (struct mak4_preview_geometry){0};
	out->frame.w = width;
	out->frame.h = height;
}

int
main(void)
{
	struct mak4_preview_metrics metrics = {0};
	struct mak4_preview_clock clock = {0};
	const struct mak4_preview_geometry *geometry;
	CFAttributedStringRef string;
	CTLineRef first, second;
	unsigned calls = 0;

	geometry = mak4_preview_geometry_get(&metrics, 800, 48,
	    resolve, &calls);
	CHECK(calls == 1 && geometry->frame.w == 800 &&
	    geometry->frame.h == 48);
	mak4_preview_geometry_get(&metrics, 800, 48, resolve, &calls);
	CHECK(calls == 1);
	mak4_preview_geometry_get(&metrics, 801, 48, resolve, &calls);
	mak4_preview_geometry_get(&metrics, 801, 49, resolve, &calls);
	CHECK(calls == 3);
	metrics.valid = 0;
	mak4_preview_geometry_get(&metrics, 801, 49, resolve, &calls);
	CHECK(calls == 4);
	string = CFAttributedStringCreate(NULL, CFSTR("12:34"), NULL);
	first = CTLineCreateWithAttributedString(string);
	CFRelease(string);
	string = CFAttributedStringCreate(NULL, CFSTR("12:35"), NULL);
	second = CTLineCreateWithAttributedString(string);
	CFRelease(string);
	CHECK(mak4_preview_clock_changed(&clock, first, NULL, 40, 22, 22, 1));
	CHECK(!mak4_preview_clock_changed(&clock, first, NULL, 40, 22, 22, 1));
	CHECK(mak4_preview_clock_changed(&clock, first, NULL, 40, 22, 22, 2));
	CHECK(mak4_preview_clock_changed(&clock, first, NULL, 40, 22, 24, 2));
	CHECK(mak4_preview_clock_changed(&clock, second, NULL, 40, 22, 24, 2));
	CFRelease(second);
	CHECK(CTLineGetGlyphCount(clock.time) == 5);
	CHECK(mak4_preview_clock_changed(&clock, NULL, NULL, 0, 0, 0, 0));
	CHECK(!mak4_preview_clock_changed(&clock, NULL, NULL, 0, 0, 0, 0));
	CFRelease(first);
	mak4_preview_clock_clear(&clock);
	mak4_preview_clock_clear(&clock);
	puts("PASS: geometry reuse, size/config invalidation, clock damage "
	    "and retained line lifetime");
	return 0;
}
