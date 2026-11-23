#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdlib.h>
#include <string.h>

#include "../objc.h"
#include "../objc-hook.h"
#include "popup-hold.h"

static Class hooked;
static Method closemethod, visiblemethod;
static IMP originalclose, originalvisible;
static CFMutableArrayRef windows;
static struct Mak4PopupHold stats;

void
mak4_popup_hold_end(int early)
{
	CFArrayRef pending = windows;
	CFIndex i, n;

	if (early && stats.holding)
		stats.early++;
	stats.holding = 0;
	windows = NULL;
	if (!pending)
		return;
	n = CFArrayGetCount(pending);
	for (i = 0; i < n; i++)
		((void (*)(id, SEL))originalclose)((id)CFArrayGetValueAtIndex(pending, i),
		    sel_registerName("close"));
	CFRelease(pending);
}

static void
heldclose(id window, SEL selector)
{
	if (stats.holding && windows) {
		CFArrayAppendValue(windows, window);
		return;
	}
	((void (*)(id, SEL))originalclose)(window, selector);
}

static void
shown(id window, SEL selector, BOOL visible)
{
	((void (*)(id, SEL, BOOL))originalvisible)(window, selector, visible);
	/* The new popup and the old popup's removal reach the same frame. */
	if (visible && stats.holding && windows && CFArrayGetCount(windows) &&
	    !CFArrayContainsValue(windows, CFRangeMake(0, CFArrayGetCount(windows)), window)) {
		stats.shown++;
		mak4_popup_hold_end(0);
	}
}

static int
install(Class type)
{
	SEL closesel = sel_registerName("close");
	Method close = type ? mak4_method(type, "close", "v16@0:8", 0) : NULL;
	Method own = type ? mak4_method(type, "_setVisible:", "v20@0:8B16", 1) : NULL;

	if ((hooked && hooked != type) || !close || !own)
		return 0;
	if (!visiblemethod) {
		visiblemethod = own;
		originalvisible = method_setImplementation(own, (IMP)shown);
	}
	if (!closemethod) {
		originalclose = method_getImplementation(close);
		if (!class_addMethod(type, closesel, (IMP)heldclose, "v16@0:8"))
			originalclose = method_setImplementation(
			    class_getInstanceMethod(type, closesel), (IMP)heldclose);
		closemethod = class_getInstanceMethod(type, closesel);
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
	windows = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
	stats.holding = 1;
	stats.switches++;
	return 1;
}

static void
unhook(Method *m, IMP *orig, IMP ours)
{
	if (!*m || method_getImplementation(*m) != ours)
		return;
	method_setImplementation(*m, *orig);
	*m = NULL;
	*orig = NULL;
}

int
mak4_popup_hold_remove(void)
{
	mak4_popup_hold_end(0);
	/* A later wrapper may still call us. Keep that predecessor across rehook. */
	unhook(&closemethod, &originalclose, (IMP)heldclose);
	unhook(&visiblemethod, &originalvisible, (IMP)shown);
	if (closemethod || visiblemethod)
		return 0;
	hooked = Nil;
	return 1;
}

struct Mak4PopupHold
mak4_popup_hold_status(void)
{
	struct Mak4PopupHold result = stats;

	result.count = windows ? (unsigned long)CFArrayGetCount(windows) : 0;
	return result;
}
