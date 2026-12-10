#define TEST_APPKIT
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include "helpers.h"

#include "../src/objc.h"
#include "../src/panel/status-notice.h"

static void
drain(void)
{
	CFAbsoluteTime end = CFAbsoluteTimeGetCurrent() + 0.25;
	double rem;

	while ((rem = end - CFAbsoluteTimeGetCurrent()) > 0)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, rem, true);
}

int
main(void)
{
	void *pool, *inner;
	struct mak4_status_notice *notice;
	id bar, item, window;
	__block unsigned calls = 0;
	unsigned before, ordinary, added, removed;

	pool = objc_autoreleasePoolPush();
	CHECK(getenv("MAK4_PANEL_CHANNEL"));
	test_app_init(0);
	notice = mak4_status_notice_start(^{
	  ++calls;
	});
	CHECK(notice);
	drain();
	before = calls;
	window = MSG4(id, MSG(id, CLS("NSWindow"), "alloc"),
	              "initWithContentRect:styleMask:backing:defer:", CGRect,
	              CGRectMake(0, 0, 20, 20), unsigned long, 0,
	              unsigned long, 2, BOOL, NO);
	MSG1(void, window, "setReleasedWhenClosed:", BOOL, NO);
	MSG(void, window, "close");
	MSG(void, window, "release");
	drain();
	ordinary = calls - before;
	inner = objc_autoreleasePoolPush();
	bar = MSG(id, CLS("NSStatusBar"), "systemStatusBar");
	item = MSG1(id, bar, "statusItemWithLength:", double, 22.0);
	MSG1(void, MSG(id, item, "button"), "setTitle:", id, STR("N"));
	drain();
	added = calls - before - ordinary;
	MSG1(void, bar, "removeStatusItem:", id, item);
	objc_autoreleasePoolPop(inner);
	drain();
	removed = calls - before - ordinary - added;
	mak4_status_notice_stop(notice);
	printf("ordinary=%u added=%u removed=%u\n", ordinary, added, removed);
	CHECK(!ordinary && added && removed);
	puts("PASS: native status registration and removal notices");
	objc_autoreleasePoolPop(pool);
	return 0;
}
