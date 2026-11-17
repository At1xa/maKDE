#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <string.h>

#include "../src/objc.h"

static id menu;

static void
views(id view, unsigned depth)
{
	Ivar field = class_getInstanceVariable(
	    objc_getClass("NSVisualEffectView"), "_impl");
	id list, child, own;
	unsigned long i, count;

	if (!view || depth > 16)
		return;
	printf("%*s%s", depth * 2, "", object_getClassName(view));
	if (MSG1(BOOL, view, "isKindOfClass:", Class,
	    objc_getClass("NSVisualEffectView"))) {
		own = object_getIvar(view, field);
		printf(" material=%ld impl=%s", MSG(long, view, "material"),
		    own ? object_getClassName(own) : "nil");
	}
	putchar('\n');
	list = MSG(id, view, "subviews");
	count = MSG(unsigned long, list, "count");
	for (i = 0; i < count; i++) {
		child = MSG1(id, list, "objectAtIndex:", unsigned long, i);
		views(child, depth + 1);
	}
}

static void
inspect(CFRunLoopTimerRef timer, void *context)
{
	id list, window;
	unsigned long i, count;

	(void)timer;
	(void)context;
	list = MSG(id, MSG(id, CLS("NSApplication"), "sharedApplication"),
	    "windows");
	count = MSG(unsigned long, list, "count");
	for (i = 0; i < count; i++) {
		window = MSG1(id, list, "objectAtIndex:", unsigned long, i);
		printf("window %s visible=%d level=%ld\n", object_getClassName(window),
		    MSG(BOOL, window, "isVisible"), MSG(long, window, "level"));
		views(MSG(id, window, "contentView"), 0);
	}
	MSG(void, menu, "cancelTrackingWithoutAnimation");
}

int
main(void)
{
	void *pool;
	id app;
	CFRunLoopTimerRef timer;
	CFRunLoopTimerContext context = {0};

	pool = objc_autoreleasePoolPush();
	app = MSG(id, CLS("NSApplication"), "sharedApplication");
	MSG1(void, app, "setActivationPolicy:", long, 2);
	menu = MSG(id, CLS("NSMenu"), "new");
	MSG3(id, menu, "addItemWithTitle:action:keyEquivalent:", id,
	    STR("Material probe"), SEL, NULL, id, STR(""));
	timer = CFRunLoopTimerCreate(NULL, CFAbsoluteTimeGetCurrent() + .05,
	    0, 0, 0, inspect, &context);
	CFRunLoopAddTimer(CFRunLoopGetMain(), timer, kCFRunLoopCommonModes);
	CFRunLoopAddTimer(CFRunLoopGetMain(), timer,
	    CFSTR("NSEventTrackingRunLoopMode"));
	MSG3(BOOL, menu, "popUpMenuPositioningItem:atLocation:inView:", id, nil,
	    CGPoint, CGPointMake(150, 150), id, nil);
	CFRunLoopTimerInvalidate(timer);
	CFRelease(timer);
	MSG(void, menu, "release");
	objc_autoreleasePoolPop(pool);
	return 0;
}
