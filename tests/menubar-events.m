#import <AppKit/AppKit.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/menubar/native-events.h"

#define CHECK(e) do { \
	if (!(e)) { \
		fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
		exit(1); \
	} \
} while (0)

static unsigned mice, keys, originals;
static int consume, retire;
static IMP predecessor;
static BOOL originalResult = YES;
static id forwardedOwner;
static NSEvent *forwardedEvent;
static SEL forwardedSelector;

static int
mouseevent(id owner, NSEvent *event)
{
	(void)owner;
	if (event.eventNumber == 17317)
		mice++;
	if (retire)
		CHECK(mak4_native_events_remove());
	return consume;
}

static int
keyevent(id owner, NSEvent *event)
{
	(void)owner;
	if (event.keyCode == 126)
		keys++;
	return consume;
}
static const struct Mak4NativeEventCalls calls = {
	.mouse = mouseevent, .key = keyevent
};

static BOOL
stock(id owner, SEL selector, NSEvent *event)
{
	forwardedOwner = owner;
	forwardedSelector = selector;
	forwardedEvent = event;
	originals++;
	return originalResult;
}

static BOOL
foreign(id owner, SEL selector, NSEvent *event)
{
	return ((BOOL (*)(id, SEL, NSEvent *))predecessor)(owner, selector, event);
}

static void
retirement(Method method)
{
	IMP original;
	SEL selector;
	unsigned before;

	selector = method_getName(method);
	original = method_setImplementation(method, (IMP)stock);
	CHECK(mak4_native_events_install(&calls));
	predecessor = method_setImplementation(method, (IMP)foreign);
	CHECK(!mak4_native_events_remove());
	CHECK(method_getImplementation(method) == (IMP)foreign);
	CHECK(((BOOL (*)(id, SEL, NSEvent *))foreign)(NSApp, selector, nil));
	CHECK(originals == 1);
	CHECK(mak4_native_events_install(&calls));
	consume = 1;
	before = originals;
	CHECK(((BOOL (*)(id, SEL, NSEvent *))foreign)(NSApp, selector, nil));
	CHECK(originals == before);
	CHECK(!mak4_native_events_remove());
	method_setImplementation(method, predecessor);
	CHECK(mak4_native_events_remove());
	CHECK(method_getImplementation(method) == (IMP)stock);
	consume = 0;
	retire = 1;
	CHECK(mak4_native_events_install(&calls));
	CHECK(((BOOL (*)(id, SEL, NSEvent *))method_getImplementation(method))(
	    NSApp, selector, nil));
	CHECK(originals == before + 1);
	CHECK(method_getImplementation(method) == (IMP)stock);
	retire = 0;
	method_setImplementation(method, original);
}

static void
dispatching(Method keymethod, Method mousemethod)
{
	IMP keyoriginal, mouseoriginal;
	NSObject *owner = [NSObject new];
	NSEvent *key, *mouse;
	unsigned round, before, beforekeys, beforemice;

	keyoriginal = method_setImplementation(keymethod, (IMP)stock);
	mouseoriginal = method_setImplementation(mousemethod, (IMP)stock);
	key = [NSEvent keyEventWithType:NSEventTypeKeyDown
	    location:NSZeroPoint modifierFlags:0 timestamp:0 windowNumber:0
	    context:nil characters:@"\uf700" charactersIgnoringModifiers:@"\uf700"
	    isARepeat:NO keyCode:126];
	mouse = [NSEvent mouseEventWithType:NSEventTypeMouseMoved
	    location:NSMakePoint(400, 400) modifierFlags:0 timestamp:0
	    windowNumber:0 context:nil eventNumber:17317 clickCount:0 pressure:0];
	originalResult = NO;
	for (round = 0; round < 2; round++) {
		consume = round != 0;
		before = originals;
		beforekeys = keys;
		beforemice = mice;
		CHECK(mak4_native_events_install(&calls));
		CHECK(((BOOL (*)(id, SEL, NSEvent *))method_getImplementation(keymethod))(
		    owner, method_getName(keymethod), key) == consume);
		if (!consume)
			CHECK(originals == before + 1 && forwardedOwner == owner &&
			    forwardedSelector == method_getName(keymethod) && forwardedEvent == key);
		CHECK(((BOOL (*)(id, SEL, NSEvent *))method_getImplementation(mousemethod))(
		    owner, method_getName(mousemethod), mouse) == consume);
		CHECK(keys == beforekeys + 1 && mice == beforemice + 1);
		if (consume)
			CHECK(originals == before);
		else
			CHECK(originals == before + 2 && forwardedOwner == owner &&
			    forwardedSelector == method_getName(mousemethod) && forwardedEvent == mouse);
		CHECK(mak4_native_events_remove());
		CHECK(method_getImplementation(keymethod) == (IMP)stock);
		CHECK(method_getImplementation(mousemethod) == (IMP)stock);
	}
	method_setImplementation(keymethod, keyoriginal);
	method_setImplementation(mousemethod, mouseoriginal);
	consume = 0;
	originalResult = YES;
}

static void
tracking(Method keymethod, Method mousemethod)
{
	IMP keyoriginal, mouseoriginal;
	unsigned round, beforekeys, beforemice;
	NSMenu *menu;
	NSTimer *key, *mouse, *cancel, *timer;

	keyoriginal = method_getImplementation(keymethod);
	mouseoriginal = method_getImplementation(mousemethod);
	for (round = 0; round < 2; round++) {
		consume = round != 0;
		beforekeys = keys;
		beforemice = mice;
		menu = [NSMenu new];
		[menu addItemWithTitle:@"Tracking hook regression" action:NULL
		    keyEquivalent:@""];
		CHECK(mak4_native_events_install(&calls));
		key = [NSTimer timerWithTimeInterval:0.03 repeats:NO
		    block:^(NSTimer *fired) {
			(void)fired;
			[NSApp postEvent:[NSEvent keyEventWithType:NSEventTypeKeyDown
			    location:NSZeroPoint modifierFlags:0
			    timestamp:NSProcessInfo.processInfo.systemUptime
			    windowNumber:0 context:nil characters:@"\uf700"
			    charactersIgnoringModifiers:@"\uf700" isARepeat:NO keyCode:126]
			    atStart:NO];
		}];
		mouse = [NSTimer timerWithTimeInterval:0.06 repeats:NO
		    block:^(NSTimer *fired) {
			(void)fired;
			[NSApp postEvent:[NSEvent mouseEventWithType:NSEventTypeMouseMoved
			    location:NSMakePoint(400, 400) modifierFlags:0
			    timestamp:NSProcessInfo.processInfo.systemUptime
			    windowNumber:0 context:nil eventNumber:17317 clickCount:0
			    pressure:0] atStart:NO];
		}];
		cancel = [NSTimer timerWithTimeInterval:0.12 repeats:NO
		    block:^(NSTimer *fired) {
			(void)fired;
			[menu cancelTrackingWithoutAnimation];
		}];
		for (timer in @[key, mouse, cancel])
			[NSRunLoop.mainRunLoop addTimer:timer forMode:NSRunLoopCommonModes];
		@try {
			[menu popUpMenuPositioningItem:nil atLocation:NSMakePoint(300, 300)
			    inView:nil];
		} @finally {
			for (timer in @[key, mouse, cancel])
				[timer invalidate];
			CHECK(mak4_native_events_remove());
		}
		CHECK(keys == beforekeys + 1 && mice == beforemice + 1);
		CHECK(method_getImplementation(keymethod) == keyoriginal);
		CHECK(method_getImplementation(mousemethod) == mouseoriginal);
	}
}

int
main(int argc, char **argv)
{
	Class type;
	Method keymethod, mousemethod;

	@autoreleasepool {
		CHECK(argc == 1 || (argc == 2 && !strcmp(argv[1], "--live")));
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
		type = objc_getClass("NSMenuTrackingSession");
		keymethod = class_getInstanceMethod(type,
		    sel_registerName("_keyDownEventHandler:"));
		mousemethod = class_getInstanceMethod(type,
		    sel_registerName("_mouseMovedDraggedEventHandler:"));
		CHECK(keymethod && mousemethod);
		retirement(mousemethod);
		dispatching(keymethod, mousemethod);
		if (argc == 2)
			tracking(keymethod, mousemethod);
	}
	puts("PASS: native event dispatch, consume/pass-through, repeat install, "
	    "foreign chains, reentrant retirement and exact restore.");
	return 0;
}
