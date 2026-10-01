#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <stdio.h>
#include <stdlib.h>

static unsigned calls, refuse;
static unsigned paths, refuse_path;

static CTLineRef
create(CFAttributedStringRef string)
{
	return ++calls == refuse ? NULL :
	    CTLineCreateWithAttributedString(string);
}

static CGPathRef
create_path(CGRect rect, CGFloat x, CGFloat y, const CGAffineTransform *matrix)
{
	return ++paths == refuse_path ? NULL :
	    CGPathCreateWithRoundedRect(rect, x, y, matrix);
}

#define CTLineCreateWithAttributedString create
#define CGPathCreateWithRoundedRect create_path
#include "../src/panel/task-badge.c"
#undef CTLineCreateWithAttributedString
#undef CGPathCreateWithRoundedRect

#define CHECK(x) do { \
        if (!(x)) { \
                fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
                exit(1); \
        } \
} while (0)

int
main(void)
{
	struct mak4_badge_layout badge = {0};
	struct mak4_badge_colors colors = mak4_badge_colors(NULL);
	struct mak4_task_rect box = {4, 4, 40, 40};
	struct mak4_task_icon icon = {8, 8, 32};
	CTLineRef previous;
	CGPathRef mask;
	CGColorSpaceRef space;
	CGContextRef context;
	unsigned pass, saved;

	CHECK(mak4_badge_prepare(&badge, CFSTR("3"), box, icon, NULL,
	    &colors));
	CHECK(badge.line && badge.geometry.badge.height == 14);
	CHECK(badge.mask && badge.outer && badge.border && paths == 3);
	space = CGColorSpaceCreateDeviceRGB();
	context = CGBitmapContextCreate(NULL, 100, 80, 8, 400, space,
	    kCGImageAlphaPremultipliedLast);
	CGColorSpaceRelease(space);
	CHECK(context);
	saved = paths;
	for (pass = 0; pass < 1000; pass++) {
		mak4_badge_cut(context, &badge);
		mak4_badge_draw(context, &badge, &colors);
	}
	CHECK(paths == saved);
	CGContextRelease(context);
	previous = badge.line;
	mask = badge.mask;
	CFRetain(previous);
	for (pass = 1; pass <= 2; pass++) {
		refuse = calls + pass;
		CHECK(!mak4_badge_prepare(&badge, CFSTR("42"), box, icon,
		    NULL, &colors));
		CHECK(badge.line == previous);
	}
	refuse = 0;
	for (pass = 1; pass <= 3; pass++) {
		refuse_path = paths + pass;
		CHECK(!mak4_badge_prepare(&badge, CFSTR("42"), box, icon,
		    NULL, &colors));
		CHECK(badge.line == previous && badge.mask == mask);
	}
	refuse_path = 0;
	CHECK(mak4_badge_prepare(&badge, CFSTR("42"), box, icon, NULL,
	    &colors));
	CHECK(badge.line && badge.line != previous);
	CFRelease(previous);
	box.height = 15;
	CHECK(mak4_badge_prepare(&badge, CFSTR("42"), box, icon, NULL,
	    &colors));
	CHECK(!badge.line && !badge.mask && !badge.outer && !badge.border);
	box.height = 40;
	CHECK(mak4_badge_prepare(&badge, NULL, box, icon, NULL, &colors));
	mak4_badge_clear(&badge);
	mak4_badge_clear(&badge);
	puts("PASS: badge preparation failure/recovery, tiny-icon suppression,"
	    " withdrawal and repeated cleanup");
	return 0;
}
