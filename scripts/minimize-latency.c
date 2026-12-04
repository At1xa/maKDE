#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "../src/objc.h"

extern double CACurrentMediaTime(void);

enum {
	POLICY_REGULAR = 0L,
	STYLE_TITLED_MINI = (1UL << 0) | (1UL << 2),
	BACKING_BUFFERED = 2UL,
	EVENT_APP_DEFINED = 15UL
};

static id window_obj;
static id front_app;
static double started, due;
static unsigned cycle, phase;
static int failed;
static const char *gatepath;
static int readywritten;

static int
onscreen(void)
{
	long num = MSG(long, window_obj, "windowNumber");
	CFArrayRef rows = CGWindowListCopyWindowInfo(
		kCGWindowListOptionIncludingWindow, (CGWindowID)num);
	int result = 0;

	if (rows) {
		if (CFArrayGetCount(rows) > 0) {
			CFDictionaryRef row =
				(CFDictionaryRef)CFArrayGetValueAtIndex(rows,
				                                        0);
			CFBooleanRef val = (CFBooleanRef)CFDictionaryGetValue(
				row, kCGWindowIsOnscreen);

			result = val && CFBooleanGetValue(val);
		}
		CFRelease(rows);
	}
	return result;
}

static void
tick_imp(id self, SEL sel, id timer)
{
	double now = CACurrentMediaTime();
	int min;

	(void)self;
	(void)sel;
	if (now < due)
		return;
	if (!cycle && gatepath && access(gatepath, F_OK)) {
		if (!readywritten) {
			char ready[4096];
			FILE *file;

			snprintf(ready, sizeof(ready), "%s.ready", gatepath);
			if ((file = fopen(ready, "w")))
				fclose(file);
			readywritten = 1;
		}
		if (now < due + 5)
			return;
		fputs("FAIL: fixture gate timeout\n", stdout);
		failed = 1;
		cycle = 6;
	}
	min = MSG(BOOL, window_obj, "isMiniaturized");
	if (phase == 0 && cycle < 6) {
		cycle++;
		started = now;
		MSG1(void, window_obj, "miniaturize:", id, nil);
		printf("cycle=%u call_ms=%.2f miniaturized=%d\n", cycle,
		       (CACurrentMediaTime() - started) * 1000,
		       (int)MSG(BOOL, window_obj, "isMiniaturized"));
		phase = 1;
	} else if (phase == 1 && min && !onscreen()) {
		printf("cycle=%u hidden_ms=%.2f\n", cycle,
		       (now - started) * 1000);
		phase = 2;
		due = now + 0.2;
	} else if (phase == 2) {
		started = now;
		MSG1(void, window_obj, "deminiaturize:", id, nil);
		phase = 3;
	} else if (phase == 3 && !min && onscreen()) {
		printf("cycle=%u restored_ms=%.2f\n", cycle,
		       (now - started) * 1000);
		phase = 0;
		due = now + 0.2;
	} else if ((phase == 1 || phase == 3) && now - started > 5) {
		printf("FAIL: phase=%u miniaturized=%d onscreen=%d\n", phase,
		       min, onscreen());
		failed = 1;
		cycle = 6;
		phase = 0;
	}
	fflush(stdout);
	if (phase == 0 && cycle == 6) {
		id app = MSG(id, CLS("NSApplication"), "sharedApplication");
		id ev;

		MSG(void, timer, "invalidate");
		MSG1(void, window_obj, "deminiaturize:", id, nil);
		MSG(void, window_obj, "close");
		if (front_app)
			MSG1(BOOL, front_app,
			     "activateWithOptions:", unsigned long, 0UL);
		MSG1(void, app, "stop:", id, nil);
		ev = ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long,
		              double, long, id, short, long,
		              long))objc_msgSend)(
			CLS("NSEvent"),
			sel_registerName(
				"otherEventWithType:location:modifierFlags:"
				"timestamp:windowNumber:context:subtype:"
				"data1:data2:"),
			EVENT_APP_DEFINED, CGPointZero, 0UL, 0.0, 0L, nil,
			(short)0, 0L, 0L);
		MSG2(void, app, "postEvent:atStart:", id, ev, BOOL, NO);
	}
}

int
main(int argc, char **argv)
{
	void *pool = objc_autoreleasePoolPush();
	Class cls;
	id app, ws, fixture;

	if (argc > 1 && !freopen(argv[1], "w", stdout)) {
		objc_autoreleasePoolPop(pool);
		return 2;
	}
	app = MSG(id, CLS("NSApplication"), "sharedApplication");
	MSG1(BOOL, app, "setActivationPolicy:", long, POLICY_REGULAR);
	MSG(void, app, "finishLaunching");
	ws = MSG(id, CLS("NSWorkspace"), "sharedWorkspace");
	front_app = MSG(id, ws, "frontmostApplication");
	if (argc > 2)
		front_app =
			MSG1(id, CLS("NSRunningApplication"),
			     "runningApplicationWithProcessIdentifier:", int,
			     atoi(argv[2]));
	if (front_app)
		CFRetain(front_app);
	window_obj = MSG4(
		id, MSG(id, CLS("NSWindow"), "alloc"),
		"initWithContentRect:styleMask:backing:defer:", CGRect,
		CGRectMake(160, 180, 360, 180), unsigned long,
		STYLE_TITLED_MINI, unsigned long, BACKING_BUFFERED, BOOL, NO);
	MSG1(void, window_obj, "setReleasedWhenClosed:", BOOL, NO);
	MSG1(void, window_obj, "setTitle:", id,
	     STR("Minimize latency fixture"));
	MSG1(void, window_obj, "makeKeyAndOrderFront:", id, nil);
	MSG(void, app, "activate");
	if (argc > 3)
		gatepath = argv[3];
	cls = objc_allocateClassPair(objc_getClass("NSObject"),
	                             "MinimizeLatency", 0);
	class_addMethod(cls, sel_registerName("tick:"), (IMP)tick_imp,
	                "v24@0:8@16");
	objc_registerClassPair(cls);
	fixture = MSG(id, (id)cls, "new");
	due = CACurrentMediaTime() + 1;
	((id (*)(id, SEL, double, id, SEL, id, BOOL))objc_msgSend)(
		CLS("NSTimer"),
		sel_registerName("scheduledTimerWithTimeInterval:target:"
		                 "selector:userInfo:repeats:"),
		0.005, fixture, sel_registerName("tick:"), nil, YES);
	MSG(void, app, "run");
	MSG(void, fixture, "release");
	MSG(void, window_obj, "release");
	if (front_app)
		CFRelease(front_app);
	objc_autoreleasePoolPop(pool);
	return failed;
}
