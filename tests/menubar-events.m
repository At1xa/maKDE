#import <AppKit/AppKit.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/objc.h"
#include "../src/menubar/native-events.h"

@interface NSObject (Mak4TrackingEvent)
- (instancetype)initWithEvent:(NSEvent *)event;
@end

#define CHECK(e) do { \
	if (!(e)) { \
		fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
		exit(1); \
	} \
} while (0)

static unsigned mice, keys, originals;
static long begunMode;
static id begunOwner;
static int consume, retire;
static IMP predecessor;
static BOOL originalResult = YES;
static id forwardedOwner;
static id forwardedEvent;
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

static void
began(id owner)
{
	CHECK(begunMode == 3);
	begunOwner = owner;
}

static void
stockbegin(id owner, SEL selector, long mode)
{
	(void)owner;
	(void)selector;
	begunMode = mode;
}

static int
cancelevent(id owner)
{
	(void)owner;
	return 0;
}

static const struct Mak4NativeEventCalls calls = {
	.mouse = mouseevent, .key = keyevent, .begin = began,
	.cancel = cancelevent, .down = mouseevent
};

static BOOL
stock(id owner, SEL selector, id event)
{
	forwardedOwner = owner;
	forwardedSelector = selector;
	forwardedEvent = event;
	originals++;
	return originalResult;
}

static BOOL
foreign(id owner, SEL selector, id event)
{
	return ((BOOL (*)(id, SEL, id))predecessor)(owner, selector, event);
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
	CHECK(foreign(NSApp, selector, nil));
	CHECK(originals == 1);
	CHECK(mak4_native_events_install(&calls));
	consume = 1;
	before = originals;
	CHECK(foreign(NSApp, selector, nil));
	CHECK(originals == before);
	CHECK(!mak4_native_events_remove());
	method_setImplementation(method, predecessor);
	CHECK(mak4_native_events_remove());
	CHECK(method_getImplementation(method) == (IMP)stock);
	consume = 0;
	retire = 1;
	CHECK(mak4_native_events_install(&calls));
	CHECK(((BOOL (*)(id, SEL, id))method_getImplementation(method))(
	    NSApp, selector, nil));
	CHECK(originals == before + 1);
	CHECK(method_getImplementation(method) == (IMP)stock);
	retire = 0;
	method_setImplementation(method, original);
}

static void
dispatching(Method keymethod, Method mousemethod, Method downmethod,
    Method beginmethod)
{
	IMP keyoriginal, mouseoriginal, downoriginal, beginoriginal;
	NSObject *owner = [NSObject new];
	NSEvent *key, *mouse;
	id trackingEvent;
	unsigned round, before, beforekeys, beforemice;

	keyoriginal = method_setImplementation(keymethod, (IMP)stock);
	mouseoriginal = method_setImplementation(mousemethod, (IMP)stock);
	downoriginal = method_setImplementation(downmethod, (IMP)stock);
	beginoriginal = method_setImplementation(beginmethod, (IMP)stockbegin);
	key = [NSEvent keyEventWithType:NSEventTypeKeyDown
	    location:NSZeroPoint modifierFlags:0 timestamp:0 windowNumber:0
	    context:nil characters:@"\uf700" charactersIgnoringModifiers:@"\uf700"
	    isARepeat:NO keyCode:126];
	mouse = [NSEvent mouseEventWithType:NSEventTypeMouseMoved
	    location:NSMakePoint(400, 400) modifierFlags:0 timestamp:0
	    windowNumber:0 context:nil eventNumber:17317 clickCount:0 pressure:0];
	trackingEvent = [[objc_getClass("_NSMenuTrackingEvent") alloc]
	    initWithEvent:mouse];
	CHECK(trackingEvent);
	originalResult = NO;
	for (round = 0; round < 2; round++) {
		consume = round != 0;
		before = originals;
		beforekeys = keys;
		beforemice = mice;
		CHECK(mak4_native_events_install(&calls));
		begunMode = 0;
		begunOwner = nil;
		((void (*)(id, SEL, long))method_getImplementation(beginmethod))(
		    owner, method_getName(beginmethod), 3);
		CHECK(begunOwner == owner);
		CHECK(((BOOL (*)(id, SEL, id))method_getImplementation(keymethod))(
		    owner, method_getName(keymethod), key) == consume);
		if (!consume)
			CHECK(originals == before + 1 && forwardedOwner == owner &&
			    forwardedSelector == method_getName(keymethod) && forwardedEvent == key);
		CHECK(((BOOL (*)(id, SEL, id))method_getImplementation(mousemethod))(
		    owner, method_getName(mousemethod), trackingEvent) == consume);
		if (!consume)
			CHECK(originals == before + 2 && forwardedOwner == owner &&
			    forwardedSelector == method_getName(mousemethod) &&
			    forwardedEvent == trackingEvent);
		CHECK(((BOOL (*)(id, SEL, id))method_getImplementation(downmethod))(
		    owner, method_getName(downmethod), trackingEvent) == consume);
		CHECK(keys == beforekeys + 1 && mice == beforemice + 2);
		if (consume)
			CHECK(originals == before);
		else
			CHECK(originals == before + 3 && forwardedOwner == owner &&
			    forwardedSelector == method_getName(downmethod) &&
			    forwardedEvent == trackingEvent);
		CHECK(mak4_native_events_remove());
		CHECK(method_getImplementation(keymethod) == (IMP)stock);
		CHECK(method_getImplementation(mousemethod) == (IMP)stock);
		CHECK(method_getImplementation(downmethod) == (IMP)stock);
		CHECK(method_getImplementation(beginmethod) == (IMP)stockbegin);
	}
	method_setImplementation(keymethod, keyoriginal);
	method_setImplementation(mousemethod, mouseoriginal);
	method_setImplementation(downmethod, downoriginal);
	method_setImplementation(beginmethod, beginoriginal);
	consume = 0;
	originalResult = YES;
}

int
main(void)
{
	Class type;
	Method keymethod, mousemethod, downmethod, beginmethod;

	@autoreleasepool {
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
		type = objc_getClass("NSMenuTrackingSession");
		keymethod = class_getInstanceMethod(type,
		    sel_registerName("_keyDownEventHandler:"));
		mousemethod = class_getInstanceMethod(type,
		    sel_registerName("_trackMovedDraggedEventHandler:"));
		downmethod = class_getInstanceMethod(type,
		    sel_registerName("_trackDownEventHandler:"));
		beginmethod = class_getInstanceMethod(type,
		    sel_registerName("beginTrackingSession:"));
		CHECK(keymethod && mousemethod && downmethod && beginmethod);
		retirement(mousemethod);
		dispatching(keymethod, mousemethod, downmethod, beginmethod);
	}
	puts("PASS: native event dispatch, consume/pass-through, repeat install, "
	    "foreign chains, reentrant retirement and exact restore.");
	return 0;
}
