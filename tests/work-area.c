#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../src/objc.h"
#include "../src/menubar/work-area.h"
#include "../src/menubar/notification-padding.h"

#define REQUIRE(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

SEL mak4_test_thickness_selector, mak4_test_revealed_selector;
extern double mak4_test_notification_padding(id screen, id bar);
extern const uint32_t mak4_test_padding_sequence[];

int
main(void)
{
	id pool, screen, bar;
	Method revealed, thickness;
	IMP original_revealed, original_thickness;
	CGRect native;
	double original_padding;
	double native_revealed, native_thickness;
	uint32_t candidates[34];
	int i;

	pool = MSG(id, CLS("NSAutoreleasePool"), "new");
	MSG(id, CLS("NSApplication"), "sharedApplication");
	screen = MSG(id, CLS("NSScreen"), "mainScreen");
	bar = MSG(id, CLS("NSStatusBar"), "systemStatusBar");
	REQUIRE(screen && bar);
	revealed = class_getInstanceMethod(object_getClass(screen),
	    sel_registerName("_revealedMenuBarHeight"));
	thickness = class_getInstanceMethod(object_getClass(bar),
	    sel_registerName("thickness"));
	original_revealed = method_getImplementation(revealed);
	original_thickness = method_getImplementation(thickness);
	mak4_test_thickness_selector = sel_registerName("thickness");
	mak4_test_revealed_selector =
	    sel_registerName("_revealedMenuBarHeight");
	memcpy(candidates, mak4_test_padding_sequence,
	    17 * sizeof(*candidates));
	REQUIRE(mak4_notification_padding(candidates, 17) == 5);
	REQUIRE(!mak4_notification_padding(candidates, 16));
	memcpy(candidates + 17, candidates, 17 * sizeof(*candidates));
	REQUIRE(!mak4_notification_padding(candidates, 34));
	candidates[9] ^= 1;
	REQUIRE(!mak4_notification_padding(candidates, 17));
	original_padding = mak4_test_notification_padding(screen, bar);
	native_revealed = MSG(double, screen, "_revealedMenuBarHeight");
	native_thickness = MSG(double, bar, "thickness");
	native = MSG(CGRect, screen, "visibleFrame");
	for (i = 0; i < 3; i++) {
		REQUIRE(mak4_work_area_notifications(48));
		REQUIRE(mak4_test_notification_padding(screen, bar) == 48);
		REQUIRE(MSG(double, bar, "thickness") == native_thickness);
		REQUIRE(MSG(double, screen, "_revealedMenuBarHeight") ==
		    native_revealed);
		REQUIRE(mak4_work_area_notifications(24));
		REQUIRE(mak4_test_notification_padding(screen, bar) == 24);
		REQUIRE(mak4_work_area_notifications(0));
		REQUIRE(mak4_test_notification_padding(screen, bar) == 0);
		REQUIRE(CGRectEqualToRect(native,
		    MSG(CGRect, screen, "visibleFrame")));
		mak4_work_area_notifications_restore();
		mak4_work_area_notifications_restore();
		REQUIRE(method_getImplementation(revealed) ==
		    original_revealed);
		REQUIRE(method_getImplementation(thickness) ==
		    original_thickness);
		REQUIRE(mak4_test_notification_padding(screen, bar) ==
		    original_padding);
	}
	mak4_work_area_reserve(64);
	REQUIRE(CGRectGetMaxY(MSG(CGRect, screen, "visibleFrame")) <=
	    CGRectGetMaxY(MSG(CGRect, screen, "frame")) - 64);
	REQUIRE(mak4_work_area_notifications(32));
	mak4_work_area_notifications_restore();
	REQUIRE(mak4_work_area_reserved() == 64);
	mak4_work_area_reserve(0);
	REQUIRE(CGRectEqualToRect(native,
	    MSG(CGRect, screen, "visibleFrame")));
	MSG(void, pool, "drain");
	puts("PASS: notification padding, top/bottom updates, independent "
	    "work area, unrelated callers and exact method restoration");
	return 0;
}
