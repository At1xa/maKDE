#include "helpers.h"
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include "../src/objc.h"
#include "../src/menubar/work-area.h"
#include "../src/menubar/notification-padding.h"

SEL mkd_test_thickness_selector, mkd_test_revealed_selector;
extern double mkd_test_notification_padding(id screen, id bar);
extern const uint32_t mkd_test_padding_sequence[];

int
main(void)
{
	id pool = MSG(id, CLS("NSAutoreleasePool"), "new"), screen, bar;
	Method revealed, thickness;
	IMP orig_rev, orig_thick;
	CGRect native;
	double orig_pad, nat_rev, nat_thick;
	uint32_t cand[34];
	int i;

	MSG(id, CLS("NSApplication"), "sharedApplication");
	screen = MSG(id, CLS("NSScreen"), "mainScreen");
	bar = MSG(id, CLS("NSStatusBar"), "systemStatusBar");
	CHECK(screen && bar);
	revealed = class_getInstanceMethod(
		object_getClass(screen),
		sel_registerName("_revealedMenuBarHeight"));
	thickness = class_getInstanceMethod(object_getClass(bar),
	                                    sel_registerName("thickness"));
	orig_rev = method_getImplementation(revealed);
	orig_thick = method_getImplementation(thickness);
	mkd_test_thickness_selector = sel_registerName("thickness");
	mkd_test_revealed_selector =
		sel_registerName("_revealedMenuBarHeight");
	memcpy(cand, mkd_test_padding_sequence, 17 * sizeof(*cand));
	CHECK(mkd_notification_padding(cand, 17) == 5 &&
	      !mkd_notification_padding(cand, 16));
	memcpy(cand + 17, cand, 17 * sizeof(*cand));
	CHECK(!mkd_notification_padding(cand, 34));
	cand[9] ^= 1;
	CHECK(!mkd_notification_padding(cand, 17));
	orig_pad = mkd_test_notification_padding(screen, bar);
	nat_rev = MSG(double, screen, "_revealedMenuBarHeight");
	nat_thick = MSG(double, bar, "thickness");
	native = MSG(CGRect, screen, "visibleFrame");
	for (i = 0; i < 3; i++) {
		CHECK(mkd_work_area_notifications(48) &&
		      mkd_test_notification_padding(screen, bar) == 48);
		CHECK(MSG(double, bar, "thickness") == nat_thick &&
		      MSG(double, screen, "_revealedMenuBarHeight") ==
		              nat_rev);
		CHECK(mkd_work_area_notifications(24) &&
		      mkd_test_notification_padding(screen, bar) == 24);
		CHECK(mkd_work_area_notifications(0) &&
		      mkd_test_notification_padding(screen, bar) == 0);
		CHECK(CGRectEqualToRect(native,
		                        MSG(CGRect, screen, "visibleFrame")));
		mkd_work_area_notifications_restore();
		mkd_work_area_notifications_restore();
		CHECK(method_getImplementation(revealed) == orig_rev &&
		      method_getImplementation(thickness) == orig_thick &&
		      mkd_test_notification_padding(screen, bar) == orig_pad);
	}
	MSG(void, pool, "drain");
	puts("PASS: notification padding and exact method restoration");
	return 0;
}
