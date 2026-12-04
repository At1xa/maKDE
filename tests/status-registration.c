#define TEST_APPKIT
#include "helpers.h"

#include "../src/menubar/status-registration.h"

static IMP chained;

static void
wrapper(id self, SEL selector, BOOL value)
{
	((void (*)(id, SEL, BOOL))chained)(self, selector, value);
}

int
main(void)
{
	void *pool;
	Method method;
	IMP native;
	id window, item, other, closed;

	pool = objc_autoreleasePoolPush();
	MSG(id, CLS("NSApplication"), "sharedApplication");
	method = class_getInstanceMethod(objc_getClass("NSCGSStatusItem"),
	                                 sel_registerName("setInstalled:"));
	CHECK(method);
	native = method_getImplementation(method);
	CHECK(mak4_status_registration_hook());
	chained = method_getImplementation(method);
	CHECK(chained != native);
	method_setImplementation(method, (IMP)wrapper);
	mak4_status_registration_unhook();
	CHECK(mak4_status_registration_hook());
	CHECK(method_getImplementation(method) == (IMP)wrapper);
	method_setImplementation(method, chained);
	mak4_status_registration_unhook();
	CHECK(method_getImplementation(method) == native);
	CHECK(mak4_status_registration_hook());
	mak4_status_registration_unhook();
	CHECK(method_getImplementation(method) == native);
	window = MSG4(id, MSG(id, CLS("NSWindow"), "alloc"),
	              "initWithContentRect:styleMask:backing:defer:", CGRect,
	              CGRectZero, unsigned long, 0, unsigned long, 2, BOOL,
	              YES);
	item = MSG(id, CLS("NSStatusItem"), "new");
	other = MSG(id, CLS("NSStatusItem"), "new");
	mak4_status_registration_closed(window, item);
	closed = objc_getAssociatedObject(
		window, sel_registerName("mak4MenubarStatusClosedItems"));
	CHECK(MSG1(BOOL, closed, "containsObject:", id, item));
	CHECK(!MSG1(BOOL, closed, "containsObject:", id, other));
	MSG(void, other, "release");
	MSG(void, item, "release");
	MSG(void, window, "release");
	puts("PASS: chained registration wrapper survives unhook/rehook; "
	     "closed item identities are retained weakly");
	objc_autoreleasePoolPop(pool);
	return 0;
}
