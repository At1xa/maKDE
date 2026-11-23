#define TEST_APPKIT
#include "helpers.h"
#include <objc/runtime.h>

#include "../src/objc.h"
#include "../src/menubar/native-events.h"

@interface NSObject (Mak4TrackingEvent)
- (instancetype)initWithEvent:(NSEvent *)event;
@end

static unsigned mice, keys, originals;
static long begunMode;
static id begunOwner, forwardedOwner, forwardedEvent;
static int consume, retire;
static IMP predecessor;
static BOOL originalResult = YES;
static SEL forwardedSelector;

static int
mouseevent(id owner, NSEvent *event)
{
	(void)owner;
	if (event.eventNumber == 17317) mice++;
	if (retire) CHECK(mak4_native_events_remove());
	return consume;
}
static int keyevent(id owner, NSEvent *event) { (void)owner; if (event.keyCode == 126) keys++; return consume; }
static void began(id owner) { CHECK(begunMode == 3); begunOwner = owner; }
static void stockbegin(id owner, SEL selector, long mode) { (void)owner; (void)selector; begunMode = mode; }
static int cancelevent(id owner) { (void)owner; return 0; }

static const struct Mak4NativeEventCalls calls = {
	.mouse = mouseevent, .key = keyevent, .begin = began, .cancel = cancelevent, .down = mouseevent
};

static BOOL
stock(id owner, SEL selector, id event)
{
	forwardedOwner = owner; forwardedSelector = selector; forwardedEvent = event;
	originals++;
	return originalResult;
}
static BOOL foreign(id owner, SEL selector, id event) { return ((BOOL (*)(id, SEL, id))predecessor)(owner, selector, event); }

static void
retirement(Method method)
{
	IMP original = method_setImplementation(method, (IMP)stock);
	SEL selector = method_getName(method);
	unsigned before;

	CHECK(mak4_native_events_install(&calls));
	predecessor = method_setImplementation(method, (IMP)foreign);
	CHECK(!mak4_native_events_remove() && method_getImplementation(method) == (IMP)foreign);
	CHECK(foreign(NSApp, selector, nil) && originals == 1 && mak4_native_events_install(&calls));
	consume = 1; before = originals;
	CHECK(foreign(NSApp, selector, nil) && originals == before && !mak4_native_events_remove());
	method_setImplementation(method, predecessor);
	CHECK(mak4_native_events_remove() && method_getImplementation(method) == (IMP)stock);
	consume = 0; retire = 1;
	CHECK(mak4_native_events_install(&calls));
	CHECK(((BOOL (*)(id, SEL, id))method_getImplementation(method))(NSApp, selector, nil));
	CHECK(originals == before + 1 && method_getImplementation(method) == (IMP)stock);
	retire = 0;
	method_setImplementation(method, original);
}

static void
check_dispatch(id owner, Method method, id arg, unsigned exp_orig)
{
	CHECK(((BOOL (*)(id, SEL, id))method_getImplementation(method))(owner, method_getName(method), arg) == consume);
	if (!consume)
		CHECK(originals == exp_orig && forwardedOwner == owner &&
		    forwardedSelector == method_getName(method) && forwardedEvent == arg);
}

static void
dispatching(Method keymethod, Method mousemethod, Method downmethod, Method beginmethod)
{
	IMP keyorig = method_setImplementation(keymethod, (IMP)stock),
	    mouseorig = method_setImplementation(mousemethod, (IMP)stock),
	    downorig = method_setImplementation(downmethod, (IMP)stock),
	    beginorig = method_setImplementation(beginmethod, (IMP)stockbegin);
	NSObject *owner = [NSObject new];
	NSEvent *key = [NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint
	    modifierFlags:0 timestamp:0 windowNumber:0 context:nil characters:@"\uf700"
	    charactersIgnoringModifiers:@"\uf700" isARepeat:NO keyCode:126];
	NSEvent *mouse = [NSEvent mouseEventWithType:NSEventTypeMouseMoved
	    location:NSMakePoint(400, 400) modifierFlags:0 timestamp:0 windowNumber:0
	    context:nil eventNumber:17317 clickCount:0 pressure:0];
	id trackingEvent = [[objc_getClass("_NSMenuTrackingEvent") alloc] initWithEvent:mouse];
	unsigned round, before, beforekeys, beforemice;

	CHECK(trackingEvent);
	originalResult = NO;
	for (round = 0; round < 2; round++) {
		consume = round != 0;
		before = originals; beforekeys = keys; beforemice = mice;
		CHECK(mak4_native_events_install(&calls));
		begunMode = 0; begunOwner = nil;
		((void (*)(id, SEL, long))method_getImplementation(beginmethod))(owner, method_getName(beginmethod), 3);
		CHECK(begunOwner == owner);
		check_dispatch(owner, keymethod, key, before + 1);
		check_dispatch(owner, mousemethod, trackingEvent, before + 2);
		check_dispatch(owner, downmethod, trackingEvent, before + 3);
		CHECK(keys == beforekeys + 1 && mice == beforemice + 2);
		CHECK(originals == (consume ? before : before + 3));
		CHECK(mak4_native_events_remove());
		CHECK(method_getImplementation(keymethod) == (IMP)stock &&
		    method_getImplementation(mousemethod) == (IMP)stock &&
		    method_getImplementation(downmethod) == (IMP)stock &&
		    method_getImplementation(beginmethod) == (IMP)stockbegin);
	}
	method_setImplementation(keymethod, keyorig);
	method_setImplementation(mousemethod, mouseorig);
	method_setImplementation(downmethod, downorig);
	method_setImplementation(beginmethod, beginorig);
	consume = 0; originalResult = YES;
}

int
main(void)
{
	Class type;
	Method keymethod, mousemethod, downmethod, beginmethod;

	@autoreleasepool {
		test_app_init(0);
		type = objc_getClass("NSMenuTrackingSession");
		keymethod = class_getInstanceMethod(type, sel_registerName("_keyDownEventHandler:"));
		mousemethod = class_getInstanceMethod(type, sel_registerName("_trackMovedDraggedEventHandler:"));
		downmethod = class_getInstanceMethod(type, sel_registerName("_trackDownEventHandler:"));
		beginmethod = class_getInstanceMethod(type, sel_registerName("beginTrackingSession:"));
		CHECK(keymethod && mousemethod && downmethod && beginmethod);
		retirement(mousemethod);
		dispatching(keymethod, mousemethod, downmethod, beginmethod);
	}
	puts("PASS: native event dispatch, consume/pass-through, repeat install, "
	    "foreign chains, reentrant retirement and exact restore.");
	return 0;
}
