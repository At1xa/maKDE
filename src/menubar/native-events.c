#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <string.h>

#include "../objc.h"
#include "../objc-hook.h"
#include "native-events.h"

static struct mak4_hook mousehook, keyhook, downhook, beginhook, cancelhook, plainhook;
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

int
mak4_native_events_remove(void)
{
	int retired = 1;

	active = 0;
	memset(&calls, 0, sizeof(calls));
	retired &= mak4_hook_remove(&mousehook);
	retired &= mak4_hook_remove(&keyhook);
	retired &= mak4_hook_remove(&downhook);
	retired &= mak4_hook_remove(&beginhook);
	retired &= mak4_hook_remove(&cancelhook);
	retired &= mak4_hook_remove(&plainhook);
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
	mouseentry = mak4_method(type, "_trackMovedDraggedEventHandler:", "B24@0:8@16", 1);
	keyentry = mak4_method(type, "_keyDownEventHandler:", "B24@0:8@16", 1);
	downentry = mak4_method(type, "_trackDownEventHandler:", "B24@0:8@16", 1);
	beginentry = mak4_method(type, "beginTrackingSession:", "v24@0:8q16", 1);
	cancelentry = mak4_method(menu, "cancelTrackingWithoutAnimation", "v16@0:8", 1);
	plainentry = mak4_method(menu, "cancelTracking", "v16@0:8", 1);
	if (!callbacks || !mouseentry || !keyentry ||
	    !mak4_method(objc_getClass("_NSMenuTrackingEvent"), "originalOrSyntheticEvent", "@16@0:8", 1) ||
	    (callbacks->down && !downentry) ||
	    (callbacks->begin && !beginentry) ||
	    (callbacks->cancel && (!cancelentry || !plainentry)))
		return 0;
	mak4_hook_install(&mousehook, mouseentry, (IMP)mouse);
	mak4_hook_install(&keyhook, keyentry, (IMP)key);
	if (callbacks->down)
		mak4_hook_install(&downhook, downentry, (IMP)down);
	if (callbacks->begin)
		mak4_hook_install(&beginhook, beginentry, (IMP)begin);
	if (callbacks->cancel) {
		mak4_hook_install(&cancelhook, cancelentry, (IMP)cancel);
		mak4_hook_install(&plainhook, plainentry, (IMP)cancel);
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
