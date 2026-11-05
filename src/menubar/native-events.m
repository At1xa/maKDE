#import <AppKit/AppKit.h>
#include <objc/runtime.h>
#include <string.h>

#include "native-events.h"

struct Hook {
	Method method;
	IMP original, replacement;
};
static struct Hook mousehook, keyhook, downhook, beginhook, cancelhook, plainhook;
static struct Mak4NativeEventCalls calls;
static struct Mak4NativeEventCounts counts;
static int active, canceling;

static void
begin(id owner, SEL selector)
{
	IMP original = beginhook.original;

	((void (*)(id, SEL))original)(owner, selector);
	if (active && calls.begin)
		calls.begin(owner);
}

static void
cancel(id owner, SEL selector)
{
	IMP original = selector == @selector(cancelTracking) ?
	    plainhook.original : cancelhook.original;
	int handled = 0;

	if (active && calls.cancel && !canceling) {
		canceling = 1;
		@try {
			handled = calls.cancel(owner);
		} @finally {
			canceling = 0;
		}
	}
	if (!handled)
		((void (*)(id, SEL))original)(owner, selector);
}

void
mak4_native_events_cancel(NSMenu *menu)
{
	if (active && cancelhook.original)
		((void (*)(id, SEL))cancelhook.original)(menu,
		    @selector(cancelTrackingWithoutAnimation));
	else
		[menu cancelTrackingWithoutAnimation];
}

static BOOL
mouse(id owner, SEL selector, NSEvent *event)
{
	IMP original = mousehook.original;

	counts.mouse++;
	if (active && calls.mouse && calls.mouse(owner, event))
		return YES;
	return ((BOOL (*)(id, SEL, NSEvent *))original)(owner, selector, event);
}

static BOOL
key(id owner, SEL selector, NSEvent *event)
{
	IMP original = keyhook.original;

	counts.key++;
	if (active && calls.key && calls.key(owner, event))
		return YES;
	return ((BOOL (*)(id, SEL, NSEvent *))original)(owner, selector, event);
}

static BOOL
down(id owner, SEL selector, NSEvent *event)
{
	IMP original = downhook.original;

	if (active && calls.down && calls.down(owner, event))
		return YES;
	return ((BOOL (*)(id, SEL, NSEvent *))original)(owner, selector, event);
}

static int
valid(Method method)
{
	char result[16], argument[16];

	if (!method || method_getNumberOfArguments(method) != 3)
		return 0;
	method_getReturnType(method, result, sizeof(result));
	method_getArgumentType(method, 2, argument, sizeof(argument));
	return result[0] == 'B' && argument[0] == '@';
}

static void
hook(struct Hook *hook, Method method, IMP replacement)
{
	/* A later wrapper may retain us as its predecessor across reinstallation. */
	if (hook->method)
		return;
	hook->method = method;
	hook->replacement = replacement;
	hook->original = method_setImplementation(method, replacement);
}

static int
unhook(struct Hook *hook)
{
	if (!hook->method)
		return 1;
	if (method_getImplementation(hook->method) != hook->replacement)
		return 0;
	method_setImplementation(hook->method, hook->original);
	/* Running callbacks retain their own original before invoking user code. */
	hook->method = NULL;
	return 1;
}

int
mak4_native_events_remove(void)
{
	int retired = 1;

	active = 0;
	memset(&calls, 0, sizeof(calls));
	retired &= unhook(&mousehook);
	retired &= unhook(&keyhook);
	retired &= unhook(&downhook);
	retired &= unhook(&beginhook);
	retired &= unhook(&cancelhook);
	retired &= unhook(&plainhook);
	return retired;
}

int
mak4_native_events_install(const struct Mak4NativeEventCalls *callbacks)
{
	Class type, context;
	Method mouseentry, keyentry, downentry, beginentry, cancelentry, plainentry;

	type = objc_getClass("NSMenuTrackingSession");
	context = objc_getClass("NSContextMenuTrackingSession");
	mouseentry = class_getInstanceMethod(type,
	    sel_registerName("_mouseMovedDraggedEventHandler:"));
	keyentry = class_getInstanceMethod(type,
	    sel_registerName("_keyDownEventHandler:"));
	downentry = class_getInstanceMethod(context ?: type,
	    sel_registerName("_mouseDownEventHandler:"));
	beginentry = class_getInstanceMethod(type,
	    sel_registerName("beginTrackingSession"));
	cancelentry = class_getInstanceMethod(NSMenu.class,
	    @selector(cancelTrackingWithoutAnimation));
	plainentry = class_getInstanceMethod(NSMenu.class, @selector(cancelTracking));
	if (!callbacks || !valid(mouseentry) || !valid(keyentry) ||
	    (callbacks->down && !valid(downentry)))
		return 0;
	if (callbacks->begin && (!beginentry ||
	    strcmp(method_getTypeEncoding(beginentry), "v16@0:8")))
		return 0;
	if (callbacks->cancel && (!cancelentry || !plainentry ||
	    strcmp(method_getTypeEncoding(cancelentry), "v16@0:8") ||
	    strcmp(method_getTypeEncoding(plainentry), "v16@0:8")))
		return 0;
	hook(&mousehook, mouseentry, (IMP)mouse);
	hook(&keyhook, keyentry, (IMP)key);
	if (callbacks->down)
		hook(&downhook, downentry, (IMP)down);
	if (callbacks->begin)
		hook(&beginhook, beginentry, (IMP)begin);
	if (callbacks->cancel) {
		hook(&cancelhook, cancelentry, (IMP)cancel);
		hook(&plainhook, plainentry, (IMP)cancel);
	}
	calls = *callbacks;
	active = 1;
	return 1;
}

struct Mak4NativeEventCounts
mak4_native_events_counts(void)
{
	return counts;
}
