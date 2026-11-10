#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <string.h>

#include "../objc.h"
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
begin(id owner, SEL selector, long mode)
{
	IMP original = beginhook.original;

	((void (*)(id, SEL, long))original)(owner, selector, mode);
	if (active && calls.begin)
		calls.begin(owner);
}

static void
reset(int **flag)
{
	**flag = 0;
}

/* The cleanup also runs while an exception unwinds (-fexceptions). */
static int
guarded(id owner)
{
	int *scope __attribute__((cleanup(reset))) = &canceling;

	*scope = 1;
	return calls.cancel(owner);
}

static void
cancel(id owner, SEL selector)
{
	IMP original = selector == sel_registerName("cancelTracking") ?
	    plainhook.original : cancelhook.original;
	int handled = 0;

	if (active && calls.cancel && !canceling)
		handled = guarded(owner);
	if (!handled)
		((void (*)(id, SEL))original)(owner, selector);
}

void
mak4_native_events_cancel(ARG(NSMenu) menu)
{
	if (active && cancelhook.original)
		((void (*)(id, SEL))cancelhook.original)(menu,
		    sel_registerName("cancelTrackingWithoutAnimation"));
	else
		MSG(void, menu, "cancelTrackingWithoutAnimation");
}

static BOOL
mouse(id owner, SEL selector, id event)
{
	IMP original = mousehook.original;

	counts.mouse++;
	if (active && calls.mouse &&
	    calls.mouse(owner, MSG(id, event, "originalOrSyntheticEvent")))
		return YES;
	return ((BOOL (*)(id, SEL, id))original)(owner, selector, event);
}

static BOOL
key(id owner, SEL selector, id event)
{
	IMP original = keyhook.original;

	counts.key++;
	if (active && calls.key && calls.key(owner, event))
		return YES;
	return ((BOOL (*)(id, SEL, id))original)(owner, selector, event);
}

static BOOL
down(id owner, SEL selector, id event)
{
	IMP original = downhook.original;

	if (active && calls.down &&
	    calls.down(owner, MSG(id, event, "originalOrSyntheticEvent")))
		return YES;
	return ((BOOL (*)(id, SEL, id))original)(owner, selector, event);
}

static Method
matching(Class type, const char *name, const char *encoding)
{
	Class parent;
	Method method;
	SEL selector;

	if (!type)
		return NULL;
	selector = sel_registerName(name);
	method = class_getInstanceMethod(type, selector);
	parent = class_getSuperclass(type);
	/* Match the declaration so existing wrappers can remain in the chain. */
	if (!method || (parent && method == class_getInstanceMethod(parent,
	    selector)) || strcmp(method_getTypeEncoding(method), encoding))
		return NULL;
	return method;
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
	Class type, menu;
	Method mouseentry, keyentry, downentry, beginentry, cancelentry;
	Method plainentry;

	type = objc_getClass("NSMenuTrackingSession");
	menu = objc_getClass("NSMenu");
	mouseentry = matching(type, "_trackMovedDraggedEventHandler:",
	    "B24@0:8@16");
	keyentry = matching(type, "_keyDownEventHandler:", "B24@0:8@16");
	downentry = matching(type, "_trackDownEventHandler:", "B24@0:8@16");
	beginentry = matching(type, "beginTrackingSession:", "v24@0:8q16");
	cancelentry = matching(menu, "cancelTrackingWithoutAnimation",
	    "v16@0:8");
	plainentry = matching(menu, "cancelTracking", "v16@0:8");
	if (!callbacks || !mouseentry || !keyentry ||
	    !matching(objc_getClass("_NSMenuTrackingEvent"),
	    "originalOrSyntheticEvent", "@16@0:8") ||
	    (callbacks->down && !downentry) ||
	    (callbacks->begin && !beginentry) ||
	    (callbacks->cancel && (!cancelentry || !plainentry)))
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
