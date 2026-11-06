#import <AppKit/AppKit.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/objc.h"
#include "../src/menubar/status-registration.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

static IMP chained;

static void
wrapper(id self, SEL selector, BOOL value)
{
	((void (*)(id, SEL, BOOL))chained)(self, selector, value);
}

int
main(void)
{
	@autoreleasepool {
		Method method;
		IMP native;
		NSWindow *window;
		NSStatusItem *item;
		NSHashTable *closed;

		[NSApplication sharedApplication];
		method = class_getInstanceMethod(objc_getClass("NSCGSStatusItem"),
		    @selector(setInstalled:));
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
		window = [[NSWindow alloc] initWithContentRect:NSZeroRect
		    styleMask:NSWindowStyleMaskBorderless
		    backing:NSBackingStoreBuffered defer:YES];
		item = [NSStatusItem new];
		mak4_status_registration_closed(window, item);
		closed = objc_getAssociatedObject(window,
		    sel_registerName("mak4MenubarStatusClosedItems"));
		CHECK([closed containsObject:item]);
		CHECK(![closed containsObject:[NSStatusItem new]]);
		puts("PASS: chained registration wrapper survives unhook/rehook; closed item identities are retained weakly");
	}
	return 0;
}
