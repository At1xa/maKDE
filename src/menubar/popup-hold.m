#import <AppKit/AppKit.h>
#include <objc/runtime.h>
#include <stdlib.h>
#include <string.h>

#include "popup-hold.h"

static Class hooked;
static Method closemethod, visiblemethod;
static IMP originalclose, originalvisible;
static NSMutableArray<NSWindow *> *windows;
static CFRunLoopTimerRef timer;
static struct Mak4PopupHold stats;

void
mak4_popup_hold_end(int early)
{
	NSArray *pending;
	NSWindow *window;
	IMP close;

	if (early && stats.holding)
		stats.early++;
	if (timer) {
		CFRunLoopTimerInvalidate(timer);
		CFRelease(timer);
		timer = NULL;
	}
	stats.holding = 0;
	pending = windows;
	windows = nil;
	close = originalclose;
	for (window in pending)
		((void (*)(id, SEL))close)(window, @selector(close));
}

static void
heldclose(NSWindow *window, SEL selector)
{
	if (stats.holding) {
		[windows addObject:window];
		return;
	}
	((void (*)(id, SEL))originalclose)(window, selector);
}

static void
shown(NSWindow *window, SEL selector, BOOL visible)
{
	((void (*)(id, SEL, BOOL))originalvisible)(window, selector, visible);
	/* The new popup and the old popup's removal reach the same frame. */
	if (visible && stats.holding && windows.count &&
	    ![windows containsObject:window]) {
		stats.shown++;
		mak4_popup_hold_end(0);
	}
}

static Method
ownmethod(Class type, SEL selector)
{
	Method *methods, found = NULL;
	unsigned count, i;

	methods = class_copyMethodList(type, &count);
	for (i = 0; i < count; i++)
		if (method_getName(methods[i]) == selector)
			found = methods[i];
	free(methods);
	return found;
}

static int
install(Class type)
{
	SEL visible;
	Method close, own;

	if (!type || (hooked && hooked != type))
		return 0;
	visible = sel_registerName("_setVisible:");
	close = class_getInstanceMethod(type, @selector(close));
	own = ownmethod(type, visible);
	if (!close || strcmp(method_getTypeEncoding(close), "v16@0:8") ||
	    !own || strcmp(method_getTypeEncoding(own), "v20@0:8B16"))
		return 0;
	if (!visiblemethod) {
		visiblemethod = own;
		originalvisible = method_setImplementation(own, (IMP)shown);
	}
	if (!closemethod) {
		originalclose = method_getImplementation(close);
		if (!class_addMethod(type, @selector(close), (IMP)heldclose,
		    "v16@0:8"))
			originalclose = method_setImplementation(
			    class_getInstanceMethod(type, @selector(close)),
			    (IMP)heldclose);
		closemethod = class_getInstanceMethod(type, @selector(close));
	}
	hooked = type;
	return 1;
}

int
mak4_popup_hold_begin(Class popup)
{
	if (stats.holding)
		return hooked == popup;
	if (!install(popup))
		return 0;
	windows = [NSMutableArray new];
	stats.holding = 1;
	stats.switches++;
	/* A failed switch must not retain old popup windows indefinitely. */
	timer = CFRunLoopTimerCreateWithHandler(NULL,
	    CFAbsoluteTimeGetCurrent() + 0.1, 0, 0, 0, ^(CFRunLoopTimerRef fired) {
		(void)fired;
		mak4_popup_hold_end(1);
	});
	if (!timer) {
		mak4_popup_hold_end(1);
		return 0;
	}
	CFRunLoopAddTimer(CFRunLoopGetMain(), timer, kCFRunLoopCommonModes);
	return 1;
}

int
mak4_popup_hold_remove(void)
{
	mak4_popup_hold_end(0);
	/* A later wrapper may still call us. Keep that predecessor across rehook. */
	if (closemethod && method_getImplementation(closemethod) == (IMP)heldclose) {
		method_setImplementation(closemethod, originalclose);
		closemethod = NULL;
		originalclose = NULL;
	}
	if (visiblemethod &&
	    method_getImplementation(visiblemethod) == (IMP)shown) {
		method_setImplementation(visiblemethod, originalvisible);
		visiblemethod = NULL;
		originalvisible = NULL;
	}
	if (closemethod || visiblemethod)
		return 0;
	hooked = Nil;
	return 1;
}

struct Mak4PopupHold
mak4_popup_hold_status(void)
{
	struct Mak4PopupHold result;

	result = stats;
	result.count = windows.count;
	return result;
}
