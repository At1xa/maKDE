#define TEST_APPKIT
#include "helpers.h"
#include <CoreText/CoreText.h>
#include <math.h>
#include <stdint.h>

#include "../src/panel/clock-line.h"
#include "../src/panel/clock-renderer.h"
#include "../src/panel/row-geometry.h"
#include "../src/panel/tray-grid.h"
#include "check.h"

enum {
	CANVAS_W = 512,
	CANVAS_H = 64,
	CANVAS_BYTES = CANVAS_W * CANVAS_H * 4
};

struct paint_opts {
	int dimmed, dirty_whole_row, marker_after, flipped_text;
};

static uint8_t *
paint(struct mak4_clock_renderer *clock, struct paint_opts options,
      CGAffineTransform *text_matrix_after)
{
	uint8_t *pixels;
	CGColorSpaceRef space;
	CGContextRef context;
	CGRect whole, dirty;

	pixels = calloc(CANVAS_BYTES, 1);
	CHECK(pixels != NULL);
	space = CGColorSpaceCreateDeviceRGB();
	context = CGBitmapContextCreate(
		pixels, CANVAS_W, CANVAS_H, 8, CANVAS_W * 4, space,
		(CGBitmapInfo)kCGImageAlphaPremultipliedLast);
	CGColorSpaceRelease(space);
	CHECK(context != NULL);
	whole = CGRectMake(0, 0, CANVAS_W, CANVAS_H);
	dirty = options.dirty_whole_row ? whole : CGRectMake(0, 0, 1, 1);
	CGContextSetTextMatrix(context,
	                       options.flipped_text ?
	                               CGAffineTransformMakeScale(1, -1) :
	                               CGAffineTransformIdentity);
	CGContextSetAlpha(context, options.dimmed ? 0.3 : 1.0);
	mak4_clock_draw(clock, context, whole, dirty, 4);
	if (text_matrix_after)
		*text_matrix_after = CGContextGetTextMatrix(context);
	if (options.marker_after) {
		CGContextSetRGBFillColor(context, 1, 1, 1, 1);
		CGContextFillRect(context, CGRectMake(0, 0, 2, 2));
	}
	CGContextRelease(context);
	return pixels;
}

static int
same_pixels(const uint8_t *a, uint8_t *b)
{
	int eq = memcmp(a, b, CANVAS_BYTES) == 0;

	free(b);
	return eq;
}

static int
all_transparent(uint8_t *pixels)
{
	size_t i;
	int ok = 1;

	for (i = 0; i < CANVAS_BYTES; i++)
		if (pixels[i] != 0) {
			ok = 0;
			break;
		}
	free(pixels);
	return ok;
}

static unsigned
left_column_alpha(uint8_t *pixels)
{
	unsigned strongest = 0;
	int row;

	for (row = 0; row < CANVAS_H; row++)
		if (pixels[row * CANVAS_W * 4 + 3] > strongest)
			strongest = pixels[row * CANVAS_W * 4 + 3];
	free(pixels);
	return strongest;
}

static void
row_layout_test(void)
{
	static const struct {
		double w;
		struct mak4_row_widths ws;
		const char *desc;
	} invalid[] = {
		{ -1, { 0 }, "negative width is rejected" },
		{ 100, { -1, 0, 0, 0 }, "negative applet width is rejected" },
		{ 100, { 0, NAN, 0, 0 }, "NaN applet width is rejected" },
		{ INFINITY, { 0 }, "infinite width is rejected" }
	};
	struct mak4_row_layout row, exact, too_narrow, clock_only;
	size_t i;

	check_section("Row layout (widths: tasks 100, menus 200, tray 120, "
	              "clock 80)");
	row = mak4_row_layout(600,
	                      (struct mak4_row_widths){ 100, 200, 120, 80 });
	check_that(row.fits, "fits in 600 points");
	check_that(row.required == 512,
	           "needs 512 points including Plasma applet spacing");
	check_that(row.tasks.x == 0, "tasks lead");
	check_that(row.menu.x == 204, "menus follow the tasks");
	check_that(row.status.x == 396, "tray trails");
	check_that(row.clock.x == 520, "clock is last");

	exact = mak4_row_layout(512,
	                        (struct mak4_row_widths){ 100, 200, 120, 80 });
	check_that(exact.fits, "fits exactly in 512 points");
	check_that(exact.menu.x + exact.menu.width + 4 == exact.status.x,
	           "exact fit keeps menus and tray apart");

	too_narrow = mak4_row_layout(
		511, (struct mak4_row_widths){ 100, 200, 120, 80 });
	check_that(!too_narrow.fits, "does not fit in 511 points");
	check_that(!too_narrow.tasks.width && !too_narrow.clock.width,
	           "an overflowing row publishes no overlapping slots");

	clock_only =
		mak4_row_layout(100, (struct mak4_row_widths){ 0, 0, 0, 80 });
	check_that(clock_only.required == 80, "absent applets add no spacing");
	check_that(clock_only.clock.x == 20, "a lone clock sits at the right");

	for (i = 0; i < TEST_LEN(invalid); i++)
		check_that(!mak4_row_layout(invalid[i].w, invalid[i].ws).fits,
		           invalid[i].desc);
}

static void
clock_formatting_test(void)
{
	struct mak4_clock_formats formats = { 0 };
	CFStringRef ids[3];
	CFStringRef zones[2];
	static const double times[] = { 0., 1710053999., 1710054000.,
	                                1730613599., 1730613600. };
	int same = 1, date;
	size_t i, z, t;
	CFDateFormatterRef previous;
	CFStringRef text;

	ids[0] = CFSTR("en_US");
	ids[1] = CFSTR("de_DE");
	ids[2] = CFSTR("ar_EG");
	zones[0] = CFSTR("America/New_York");
	zones[1] = CFSTR("Asia/Tokyo");

	for (i = 0; i < TEST_LEN(ids); i++) {
		CFLocaleRef locale = CFLocaleCreate(NULL, ids[i]);

		for (z = 0; z < TEST_LEN(zones); z++) {
			CFTimeZoneRef zone = CFTimeZoneCreateWithName(
				NULL, zones[z], false);

			for (t = 0; t < TEST_LEN(times); t++) {
				for (date = 0; date < 2; date++) {
					CFAbsoluteTime when =
						times[t] -
						kCFAbsoluteTimeIntervalSince1970;
					CFDateFormatterRef fresh;
					CFStringRef expected, actual;

					fresh = CFDateFormatterCreate(
						NULL, locale,
						date ? kCFDateFormatterShortStyle :
						       kCFDateFormatterNoStyle,
						date ? kCFDateFormatterNoStyle :
						       kCFDateFormatterShortStyle);
					CFDateFormatterSetProperty(
						fresh,
						kCFDateFormatterTimeZone,
						zone);
					expected =
						CFDateFormatterCreateStringWithAbsoluteTime(
							NULL, fresh, when);
					actual = mak4_clock_format(
						&formats, when, date, locale,
						zone);
					same &= CFEqual(expected, actual);
					CFRelease(actual);
					CFRelease(expected);
					CFRelease(fresh);
				}
			}
			CFRelease(zone);
		}
		CFRelease(locale);
	}
	check_that(same, "Cached clock formatting matches fresh formatters "
	                 "across locales, time zones and DST transitions");
	previous = formats.formatters[0];
	CFRetain(previous);
	text = mak4_clock_format(&formats, 0, 0, formats.locale,
	                         formats.timezone);
	CFRelease(text);
	check_that(formats.formatters[0] == previous,
	           "Unchanged locale and time zone reuse the clock formatter");
	CFRelease(previous);
	mak4_clock_formats_clear(&formats);
	check_that(!formats.locale && !formats.timezone &&
	                   !formats.formatters[0] && !formats.formatters[1],
	           "Clock preference events can release both cached formats "
	           "before rebuilding");
}

static void
clock_rendering_test(void)
{
	struct mak4_clock_renderer clock, other;
	CFDateFormatterRef independent;
	double new_year_2026 = 1767225600.0;
	uint8_t *normal;
	CGAffineTransform after;
	unsigned marker;

	check_section("Clock rendering");
	mak4_clock_init(&clock);
	mak4_clock_init(&other);
	other.enabled = 1;
	other.contentHeight = 22;
	mak4_clock_build(&other, 0);
	independent = other.formats.formatters[0];
	clock.enabled = 1;
	clock.contentHeight = 22;
	mak4_clock_build(&clock, 0);
	mak4_clock_formats_clear(&clock.formats);
	check_that(other.formats.formatters[0] == independent &&
	                   other.timeText,
	           "Clearing one renderer preserves another renderer's "
	           "formatters and text");

	clock.enabled = 1;
	mak4_clock_set_font(
		&clock, (CTFontRef)MSG1(id, CLS("NSFont"),
		                        "menuBarFontOfSize:", double, 14.0));
	mak4_clock_set_foreground(
		&clock, MSG(CGColorRef, MSG(id, CLS("NSColor"), "whiteColor"),
		            "CGColor"));
	clock.contentHeight = 22;
	clock.contentBottom = 1;
	mak4_clock_build(&clock, new_year_2026);
	check_that(clock.oneLine,
	           "a 22 pt panel uses KDE's single-line clock");
	check_that(clock.content.width > 0, "the clock reserves width");
	check_that(clock.timeText && CFStringGetLength(clock.timeText),
	           "time text is present");
	check_that(clock.dateText && CFStringGetLength(clock.dateText),
	           "date text is present");

	normal = paint(&clock, (struct paint_opts){ 0, 1, 0, 0 }, NULL);
	check_that(same_pixels(normal,
	                       paint(&clock, (struct paint_opts){ 0, 1, 0, 1 },
	                             NULL)),
	           "text stays upright with a flipped text matrix");
	free(paint(&clock, (struct paint_opts){ 0, 1, 0, 1 }, &after));
	check_that(CGAffineTransformEqualToTransform(
			   after, CGAffineTransformMakeScale(1, -1)),
	           "the caller's text matrix is restored");
	check_that(same_pixels(normal,
	                       paint(&clock, (struct paint_opts){ 1, 1, 0, 0 },
	                             NULL)),
	           "a dimmed context does not dim the clock");
	marker = left_column_alpha(
		paint(&clock, (struct paint_opts){ 1, 1, 1, 0 }, NULL));
	check_that(marker > 60 && marker < 100,
	           "the caller's dimmed alpha is restored after drawing");
	check_that(all_transparent(paint(
			   &clock, (struct paint_opts){ 0, 0, 0, 0 }, NULL)),
	           "nothing is drawn outside the dirty area");

	mak4_clock_build(&clock, new_year_2026);
	check_that(same_pixels(normal,
	                       paint(&clock, (struct paint_opts){ 0, 1, 0, 0 },
	                             NULL)),
	           "rebuilding gives identical pixels");
	free(normal);
	clock.contentHeight = 44;
	mak4_clock_build(&clock, new_year_2026);
	check_that(!clock.oneLine && clock.content.height > 22,
	           "a 44 pt panel stacks time over date");
	clock.enabled = 0;
	mak4_clock_build(&clock, new_year_2026);
	check_that(!clock.time && !clock.date && clock.content.width == 0,
	           "a disabled clock releases its text and width");
	mak4_clock_destroy(&other);
	mak4_clock_destroy(&clock);
}

int
main(void)
{
	void *pool;
	struct TrayGridMetrics tray;
	int rc;

	pool = objc_autoreleasePoolPush();
	test_app_init(0);
	row_layout_test();
	tray = tray_grid_metrics(48, 6);
	check_that(tray.rows == 1 && tray.cellWidth == 30 &&
	                   tray.cellHeight == 48 &&
	                   (tray.columns * tray.cellWidth) == 180,
	           "48 pt tray uses six 30x48 KDE cells");
	tray = tray_grid_metrics(56, 6);
	check_that(tray.rows == 2 && tray.columns == 3 &&
	                   tray.cellHeight == 28 &&
	                   (tray.columns * tray.cellWidth) == 90,
	           "56 pt tray uses KDE's two-row threshold");
	tray = tray_grid_metrics(20, 6);
	check_that(tray.cellWidth == 22 && tray.rows == 1,
	           "thin tray omits icon spacing below 22 pt");
	clock_formatting_test();
	clock_rendering_test();
	rc = check_finish("Panel row");
	objc_autoreleasePoolPop(pool);
	return rc;
}
