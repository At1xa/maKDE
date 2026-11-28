#include "helpers.h"
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include "../src/objc.h"
#include "../src/menubar/work-area.h"
#include "../src/menubar/notification-padding.h"

SEL mak4_test_thickness_selector, mak4_test_revealed_selector;
extern double mak4_test_notification_padding(id screen, id bar);
extern const uint32_t mak4_test_padding_sequence[];

int main(void) {
	id pool = MSG(id, CLS("NSAutoreleasePool"), "new"), screen, bar;
	Method revealed, thickness;
	IMP orig_rev, orig_thick;
	CGRect native;
	double orig_pad, nat_rev, nat_thick;
	uint32_t cand[34];

	MSG(id, CLS("NSApplication"), "sharedApplication");
	screen = MSG(id, CLS("NSScreen"), "mainScreen");
	bar = MSG(id, CLS("NSStatusBar"), "systemStatusBar");
	CHECK(screen && bar);
	revealed = class_getInstanceMethod(object_getClass(screen), sel_registerName("_revealedMenuBarHeight"));
	thickness = class_getInstanceMethod(object_getClass(bar), sel_registerName("thickness"));
	orig_rev = method_getImplementation(revealed);
	orig_thick = method_getImplementation(thickness);
	mak4_test_thickness_selector = sel_registerName("thickness");
	mak4_test_revealed_selector = sel_registerName("_revealedMenuBarHeight");
	memcpy(cand, mak4_test_padding_sequence, 17 * sizeof(*cand));
	CHECK(mak4_notification_padding(cand, 17) == 5 && !mak4_notification_padding(cand, 16));
	memcpy(cand + 17, cand, 17 * sizeof(*cand));
	CHECK(!mak4_notification_padding(cand, 34));
	cand[9] ^= 1; CHECK(!mak4_notification_padding(cand, 17));
	orig_pad = mak4_test_notification_padding(screen, bar);
	nat_rev = MSG(double, screen, "_revealedMenuBarHeight");
	nat_thick = MSG(double, bar, "thickness");
	native = MSG(CGRect, screen, "visibleFrame");
	for (int i = 0; i < 3; i++) {
		CHECK(mak4_work_area_notifications(48) && mak4_test_notification_padding(screen, bar) == 48);
		CHECK(MSG(double, bar, "thickness") == nat_thick && MSG(double, screen, "_revealedMenuBarHeight") == nat_rev);
		CHECK(mak4_work_area_notifications(24) && mak4_test_notification_padding(screen, bar) == 24);
		CHECK(mak4_work_area_notifications(0) && mak4_test_notification_padding(screen, bar) == 0);
		CHECK(CGRectEqualToRect(native, MSG(CGRect, screen, "visibleFrame")));
		mak4_work_area_notifications_restore(); mak4_work_area_notifications_restore();
		CHECK(method_getImplementation(revealed) == orig_rev && method_getImplementation(thickness) == orig_thick &&
		    mak4_test_notification_padding(screen, bar) == orig_pad);
	}
	mak4_work_area_reserve(64);
	CHECK(CGRectGetMaxY(MSG(CGRect, screen, "visibleFrame")) <= CGRectGetMaxY(MSG(CGRect, screen, "frame")) - 64);
	CHECK(mak4_work_area_notifications(32));
	mak4_work_area_notifications_restore();
	CHECK(mak4_work_area_reserved() == 64);
	mak4_work_area_reserve(0);
	CHECK(CGRectEqualToRect(native, MSG(CGRect, screen, "visibleFrame")));
	MSG(void, pool, "drain");
	puts("PASS: notification padding, top/bottom updates, independent work area, unrelated callers and exact method restoration");
	return 0;
}
