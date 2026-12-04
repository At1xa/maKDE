/*
 * Verify typed native menu-event hooks in a disposable process, without
 * polling.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <string.h>

#include "../src/objc.h"

enum {
	POLICY_PROHIBITED = 2L,
	EVENT_MOUSE_MOVED = 5UL,
	EVENT_KEY_DOWN = 10UL,
	JSON_WRITE_PRETTY_SORTED = 3UL
};

struct hook_entry {
	SEL selector;
	Method method;
	IMP original;
	unsigned count;
};

static struct hook_entry hooks[4];
static size_t hook_count;
static id probe_app;
static id probe_menu;

static struct hook_entry *
find_hook(SEL selector)
{
	size_t i;

	for (i = 0; i < hook_count; i++)
		if (sel_isEqual(hooks[i].selector, selector))
			return &hooks[i];
	return NULL;
}

static BOOL
event_hook(id owner, SEL selector, id event)
{
	struct hook_entry *hook = find_hook(selector);

	++hook->count;
	return ((BOOL (*)(id, SEL, id))hook->original)(owner, selector, event);
}

static BOOL
arrow_hook(id owner, SEL selector)
{
	struct hook_entry *hook = find_hook(selector);

	++hook->count;
	return ((BOOL (*)(id, SEL))hook->original)(owner, selector);
}

static void
send_key_imp(id self, SEL sel, id timer)
{
	id right = STR("\xef\x9c\x83");
	id event;

	(void)self;
	(void)sel;
	(void)timer;
	event = ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long,
	                 double, long, id, id, id, BOOL,
	                 unsigned short))objc_msgSend)(
		CLS("NSEvent"),
		sel_registerName(
			"keyEventWithType:location:modifierFlags:timestamp:"
			"windowNumber:context:characters:"
			"charactersIgnoringModifiers:isARepeat:keyCode:"),
		EVENT_KEY_DOWN, CGPointZero, 0UL, mak4_uptime(), 0L, nil,
		right, right, NO, (unsigned short)124);
	MSG2(void, probe_app, "postEvent:atStart:", id, event, BOOL, NO);
}

static void
send_mouse_imp(id self, SEL sel, id timer)
{
	id event;

	(void)self;
	(void)sel;
	(void)timer;
	event = ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long,
	                 double, long, id, long, long, float))objc_msgSend)(
		CLS("NSEvent"),
		sel_registerName(
			"mouseEventWithType:location:modifierFlags:timestamp:"
			"windowNumber:context:eventNumber:clickCount:"
			"pressure:"),
		EVENT_MOUSE_MOVED, CGPointMake(400, 400), 0UL, mak4_uptime(),
		0L, nil, 1L, 0L, 0.0f);
	MSG2(void, probe_app, "postEvent:atStart:", id, event, BOOL, NO);
}

static void
cancel_menu_imp(id self, SEL sel, id timer)
{
	(void)self;
	(void)sel;
	(void)timer;
	MSG(void, probe_menu, "cancelTrackingWithoutAnimation");
}

static id
make_timer(double delay, id target, const char *sel)
{
	return ((id (*)(id, SEL, double, id, SEL, id, BOOL))objc_msgSend)(
		CLS("NSTimer"),
		sel_registerName("timerWithTimeInterval:target:selector:"
		                 "userInfo:repeats:"),
		delay, target, sel_registerName(sel), nil, NO);
}

int
main(int argc, char **argv)
{
	static const char *const names[] = {
		"_mouseMovedDraggedEventHandler:", "_keyDownEventHandler:",
		"_arrowLeftKeyEventHandler", "_arrowRightKeyEventHandler"
	};
	void *pool = objc_autoreleasePoolPush();
	Class type, tcls;
	size_t i;
	id item, sub, report, data, target, loop, timers[3];
	struct hook_entry *key_hook, *mouse_hook;
	int rc = 0;

	if (argc != 2) {
		fputs("usage: menu-event-probe OUTPUT.json\n", stderr);
		rc = 2;
		goto out;
	}
	probe_app = MSG(id, CLS("NSApplication"), "sharedApplication");
	MSG1(BOOL, probe_app, "setActivationPolicy:", long, POLICY_PROHIBITED);
	type = objc_getClass("NSMenuTrackingSession");
	if (!type) {
		fputs("No native menu tracking class\n", stderr);
		rc = 1;
		goto out;
	}
	for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		const char *name = names[i];
		SEL selector = sel_registerName(name);
		Method method = class_getInstanceMethod(type, selector);
		const char *encoding;

		if (!method) {
			fprintf(stderr, "Missing %s\n", name);
			rc = 1;
			goto out;
		}
		encoding = method_getTypeEncoding(method);
		if (encoding[0] != 'B' ||
		    method_getNumberOfArguments(method) !=
		            (strchr(name, ':') ? 3u : 2u)) {
			fprintf(stderr, "Unexpected ABI %s %s\n", name,
			        encoding);
			rc = 1;
			goto out;
		}
		hooks[hook_count].selector = selector;
		hooks[hook_count].method = method;
		hooks[hook_count].original = method_getImplementation(method);
		hooks[hook_count].count = 0;
		hook_count++;
		method_setImplementation(method, strchr(name, ':') ?
		                                         (IMP)event_hook :
		                                         (IMP)arrow_hook);
	}
	probe_menu = MSG(id, MSG(id, CLS("NSMenu"), "new"), "autorelease");
	item = MSG3(id, probe_menu,
	            "addItemWithTitle:action:keyEquivalent:", id,
	            STR("Event routing probe"), SEL, (SEL)0, id, STR(""));
	sub = MSG(id, MSG(id, CLS("NSMenu"), "new"), "autorelease");
	MSG1(void, item, "setSubmenu:", id, sub);
	MSG3(id, sub, "addItemWithTitle:action:keyEquivalent:", id,
	     STR("Nested item"), SEL, (SEL)0, id, STR(""));
	report = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	tcls = objc_allocateClassPair(objc_getClass("NSObject"),
	                              "MenuEventProbeTimers", 0);
	class_addMethod(tcls, sel_registerName("sendKey:"), (IMP)send_key_imp,
	                "v24@0:8@16");
	class_addMethod(tcls, sel_registerName("sendMouse:"),
	                (IMP)send_mouse_imp, "v24@0:8@16");
	class_addMethod(tcls, sel_registerName("cancelMenu:"),
	                (IMP)cancel_menu_imp, "v24@0:8@16");
	objc_registerClassPair(tcls);
	target = MSG(id, MSG(id, (id)tcls, "new"), "autorelease");
	timers[0] = make_timer(0.05, target, "sendKey:");
	timers[1] = make_timer(0.10, target, "sendMouse:");
	timers[2] = make_timer(0.20, target, "cancelMenu:");
	loop = MSG(id, CLS("NSRunLoop"), "mainRunLoop");
	for (i = 0; i < 3; i++)
		MSG2(void, loop, "addTimer:forMode:", id, timers[i], id,
		     (id)kCFRunLoopCommonModes);
	MSG3(BOOL, probe_menu,
	     "popUpMenuPositioningItem:atLocation:inView:", id, nil, CGPoint,
	     CGPointMake(300, 300), id, nil);
	for (i = 0; i < 3; i++)
		MSG(void, timers[i], "invalidate");
	for (i = 0; i < hook_count; i++) {
		mak4_put(report, sel_getName(hooks[i].selector),
		         MSG1(id, CLS("NSNumber"), "numberWithUnsignedInt:",
		              unsigned, hooks[i].count));
		method_setImplementation(hooks[i].method, hooks[i].original);
	}
	data = MSG3(id, CLS("NSJSONSerialization"),
	            "dataWithJSONObject:options:error:", id, report,
	            unsigned long, JSON_WRITE_PRETTY_SORTED, id *, NULL);
	if (!data || !MSG2(BOOL, data, "writeToFile:atomically:", id,
	                   STR(argv[1]), BOOL, YES)) {
		rc = 1;
		goto out;
	}
	key_hook = find_hook(sel_registerName("_keyDownEventHandler:"));
	mouse_hook =
		find_hook(sel_registerName("_mouseMovedDraggedEventHandler:"));
	printf("Menu event probe: key=%u mouse=%u; original methods "
	       "restored.\n",
	       key_hook->count, mouse_hook->count);
out:
	objc_autoreleasePoolPop(pool);
	return rc;
}
