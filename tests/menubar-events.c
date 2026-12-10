#define TEST_APPKIT
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include "helpers.h"

#include "../src/menubar/native-events.h"
#include "../src/objc.h"

static unsigned mice, keys, originals;
static long begunMode;
static id begunOwner, forwardedOwner, forwardedEvent;
static int consume, retire;
static IMP predecessor;
static BOOL originalResult = YES;
static SEL forwardedSelector;

static int
mouseevent(id owner, id event)
{
	(void)owner;
	if (event && MSG(long, event, "eventNumber") == 17317)
		mice++;
	if (retire)
		CHECK(mak4_native_events_remove());
	return consume;
}

static int
keyevent(id owner, id event)
{
	(void)owner;
	if (event && MSG(unsigned short, event, "keyCode") == 126)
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

static const struct Mak4NativeEventCalls calls = { .mouse = mouseevent,
                                                   .key = keyevent,
                                                   .begin = began,
                                                   .cancel = cancelevent,
                                                   .down = mouseevent };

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
	id app = MSG(id, CLS("NSApplication"), "sharedApplication");
	IMP original = method_setImplementation(method, (IMP)stock);
	SEL selector = method_getName(method);
	unsigned before;

	CHECK(mak4_native_events_install(&calls));
	predecessor = method_setImplementation(method, (IMP)foreign);
	CHECK(!mak4_native_events_remove() &&
	      method_getImplementation(method) == (IMP)foreign);
	CHECK(foreign(app, selector, nil) && originals == 1 &&
	      mak4_native_events_install(&calls));
	consume = 1;
	before = originals;
	CHECK(foreign(app, selector, nil) && originals == before &&
	      !mak4_native_events_remove());
	method_setImplementation(method, predecessor);
	CHECK(mak4_native_events_remove() &&
	      method_getImplementation(method) == (IMP)stock);
	consume = 0;
	retire = 1;
	CHECK(mak4_native_events_install(&calls));
	CHECK(((BOOL (*)(id, SEL, id))method_getImplementation(method))(
		app, selector, nil));
	CHECK(originals == before + 1 &&
	      method_getImplementation(method) == (IMP)stock);
	retire = 0;
	method_setImplementation(method, original);
}

static void
check_dispatch(id owner, Method method, id arg, unsigned exp_orig)
{
	CHECK(((BOOL (*)(id, SEL, id))method_getImplementation(method))(
		      owner, method_getName(method), arg) == consume);
	if (!consume)
		CHECK(originals == exp_orig && forwardedOwner == owner &&
		      forwardedSelector == method_getName(method) &&
		      forwardedEvent == arg);
}

static void
dispatching(Method keymethod, Method mousemethod, Method downmethod,
            Method beginmethod)
{
	IMP keyorig, mouseorig, downorig, beginorig;
	id owner, up, key, mouse, trackingEvent;
	unsigned round, before, beforekeys, beforemice;

	keyorig = method_setImplementation(keymethod, (IMP)stock);
	mouseorig = method_setImplementation(mousemethod, (IMP)stock);
	downorig = method_setImplementation(downmethod, (IMP)stock);
	beginorig = method_setImplementation(beginmethod, (IMP)stockbegin);
	owner = MSG(id, CLS("NSObject"), "new");
	up = STR("\xef\x9c\x80");
	key = ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long, double,
	               long, id, id, id, BOOL, unsigned short))objc_msgSend)(
		CLS("NSEvent"),
		sel_registerName(
			"keyEventWithType:location:modifierFlags:"
			"timestamp:windowNumber:context:characters:"
			"charactersIgnoringModifiers:isARepeat:keyCode:"),
		10UL, CGPointZero, 0UL, 0.0, 0L, nil, up, up, NO,
		(unsigned short)126);
	mouse = ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long,
	                 double, long, id, long, long, float))objc_msgSend)(
		CLS("NSEvent"),
		sel_registerName("mouseEventWithType:location:modifierFlags:"
		                 "timestamp:windowNumber:context:eventNumber:"
		                 "clickCount:"
		                 "pressure:"),
		5UL, CGPointMake(400, 400), 0UL, 0.0, 0L, nil, 17317L, 0L,
		0.0f);
	trackingEvent = MSG1(id, MSG(id, CLS("_NSMenuTrackingEvent"), "alloc"),
	                     "initWithEvent:", id, mouse);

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
		((void (*)(id, SEL, long))method_getImplementation(
			beginmethod))(owner, method_getName(beginmethod), 3L);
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
		      method_getImplementation(beginmethod) ==
		              (IMP)stockbegin);
	}
	method_setImplementation(keymethod, keyorig);
	method_setImplementation(mousemethod, mouseorig);
	method_setImplementation(downmethod, downorig);
	method_setImplementation(beginmethod, beginorig);
	MSG(void, trackingEvent, "release");
	MSG(void, owner, "release");
	consume = 0;
	originalResult = YES;
}

int
main(void)
{
	void *pool;
	Class type;
	Method keymethod, mousemethod, downmethod, beginmethod;

	pool = objc_autoreleasePoolPush();
	test_app_init(0);
	type = objc_getClass("NSMenuTrackingSession");
	keymethod = class_getInstanceMethod(
		type, sel_registerName("_keyDownEventHandler:"));
	mousemethod = class_getInstanceMethod(
		type, sel_registerName("_trackMovedDraggedEventHandler:"));
	downmethod = class_getInstanceMethod(
		type, sel_registerName("_trackDownEventHandler:"));
	beginmethod = class_getInstanceMethod(
		type, sel_registerName("beginTrackingSession:"));
	CHECK(keymethod && mousemethod && downmethod && beginmethod);
	retirement(mousemethod);
	dispatching(keymethod, mousemethod, downmethod, beginmethod);
	objc_autoreleasePoolPop(pool);
	puts("PASS: native event dispatch, consume/pass-through, repeat "
	     "install, "
	     "foreign chains, reentrant retirement and exact restore.");
	return 0;
}
