#define TEST_APPKIT
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include "helpers.h"

#include "../src/objc.h"

enum {
	STEP_MINIMIZE = 1,
	STEP_DEMINIATURIZE,
	STEP_RESTORED,
	STEP_FS_ON,
	STEP_FS_OFF,
	STEP_WINDOWED,
	STEP_FINISH
};

static id app;
static id window;
static FILE *report;

static int
onscreen(void)
{
	CFArrayRef list;
	CFBooleanRef v;
	int result = 0;

	list = CGWindowListCopyWindowInfo(
		kCGWindowListOptionIncludingWindow,
		(CGWindowID)MSG(long, window, "windowNumber"));
	if (list && CFArrayGetCount(list)) {
		v = CFDictionaryGetValue(CFArrayGetValueAtIndex(list, 0),
		                         kCGWindowIsOnscreen);
		result = v && CFBooleanGetValue(v);
	}
	if (list)
		CFRelease(list);
	return result;
}

static void
on_step(void *ctx)
{
	void *pool = objc_autoreleasePoolPush();
	uintptr_t step = (uintptr_t)ctx;
	id btn, ev;

	switch (step) {
	case STEP_MINIMIZE:
		fprintf(report,
		        "started_onscreen=%d\nstarted_active=%d\nstarted_"
		        "hidden=%d\n",
		        onscreen(), MSG(BOOL, app, "isActive"),
		        MSG(BOOL, app, "isHidden"));
		MSG1(void, window, "miniaturize:", id, nil);
		fprintf(report, "minimize_requested=1\n");
		break;
	case STEP_DEMINIATURIZE:
		fprintf(report, "minimized=%d\nminimized_onscreen=%d\n",
		        MSG(BOOL, window, "isMiniaturized"), onscreen());
		MSG1(void, window, "deminiaturize:", id, nil);
		break;
	case STEP_RESTORED:
		btn = MSG1(id, window, "standardWindowButton:", unsigned long,
		           1);
		fprintf(report,
		        "restored=%d\nrestored_onscreen=%d\nrestored_buttons=%"
		        "d\n",
		        !MSG(BOOL, window, "isMiniaturized"), onscreen(),
		        !MSG(BOOL, btn, "isHiddenOrHasHiddenAncestor"));
		break;
	case STEP_FS_ON:
		MSG1(void, window, "toggleFullScreen:", id, nil);
		break;
	case STEP_FS_OFF:
		fprintf(report, "fullscreen=%d\n",
		        (MSG(unsigned long, window, "styleMask") & 16384UL) !=
		                0);
		MSG1(void, window, "toggleFullScreen:", id, nil);
		break;
	case STEP_WINDOWED:
		fprintf(report, "windowed=%d\n",
		        !(MSG(unsigned long, window, "styleMask") & 16384UL));
		break;
	case STEP_FINISH:
		MSG(void, window, "close");
		MSG1(void, app, "stop:", id, nil);
		ev = ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long,
		              double, long, id, short, long,
		              long))objc_msgSend)(
			CLS("NSEvent"),
			sel_registerName(
				"otherEventWithType:location:modifierFlags:"
				"timestamp:windowNumber:context:subtype:data1:"
				"data2:"),
			15UL, CGPointZero, 0UL, 0.0, 0L, nil, (short)0, 0L,
			0L);
		MSG2(void, app, "postEvent:atStart:", id, ev, BOOL, NO);
		break;
	}
	fflush(report);
	objc_autoreleasePoolPop(pool);
}

static void
schedule_step(double sec, uintptr_t step)
{
	dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW,
	                               (int64_t)(sec * NSEC_PER_SEC)),
	                 dispatch_get_main_queue(), (void *)step, on_step);
}

int
main(int argc, char **argv)
{
	void *pool;
	id ws, foreground;
	int minimizeonly;

	pool = objc_autoreleasePoolPush();
	ws = MSG(id, CLS("NSWorkspace"), "sharedWorkspace");
	if (argc == 2 && !strcmp(argv[1], "--foreground")) {
		printf("%d\n", MSG(int, MSG(id, ws, "frontmostApplication"),
		                   "processIdentifier"));
		objc_autoreleasePoolPop(pool);
		return 0;
	}
	minimizeonly = (argc == 3 || argc == 4) &&
	               !strcmp(argv[2], "--minimize-only");
	if ((argc != 2 && !minimizeonly) || !(report = fopen(argv[1], "w"))) {
		objc_autoreleasePoolPop(pool);
		return 2;
	}
	app = MSG(id, CLS("NSApplication"), "sharedApplication");
	foreground =
		argc == 4 ?
			MSG1(id, CLS("NSRunningApplication"),
			     "runningApplicationWithProcessIdentifier:", int,
			     atoi(argv[3])) :
			MSG(id, ws, "frontmostApplication");
	if (foreground)
		CFRetain(foreground);
	MSG1(BOOL, app, "setActivationPolicy:", long, minimizeonly ? 1L : 0L);
	MSG(void, app, "finishLaunching");
	window = MSG4(id, MSG(id, CLS("NSWindow"), "alloc"),
	              "initWithContentRect:styleMask:backing:defer:", CGRect,
	              CGRectMake(80, 80, 240, 100), unsigned long,
	              1UL | 4UL | 8UL, unsigned long, 2UL, BOOL, NO);
	MSG1(void, window, "setCollectionBehavior:", unsigned long,
	     minimizeonly ? (1UL | 256UL) : 128UL);
	MSG1(void, window, "setReleasedWhenClosed:", BOOL, NO);
	MSG1(void, window, "setTitle:", id, STR("Dock retirement fixture"));
	MSG1(void, window, "makeKeyAndOrderFront:", id, nil);
	MSG(void, app, "activate");
	MSG1(void, MSG(id, app, "dockTile"), "setBadgeLabel:", id,
	     STR("probe"));
	schedule_step(1, STEP_MINIMIZE);
	schedule_step(2, STEP_DEMINIATURIZE);
	schedule_step(3, STEP_RESTORED);
	if (!minimizeonly) {
		schedule_step(4, STEP_FS_ON);
		schedule_step(6, STEP_FS_OFF);
		schedule_step(8, STEP_WINDOWED);
	}
	schedule_step(minimizeonly ? 4 : 14, STEP_FINISH);
	fprintf(report, "pid=%d\n", getpid());
	fflush(report);
	MSG(void, app, "run");
	if (foreground) {
		MSG1(BOOL, foreground, "activateWithOptions:", unsigned long,
		     0UL);
		CFRelease(foreground);
	}
	MSG1(void, MSG(id, app, "dockTile"), "setBadgeLabel:", id, nil);
	MSG(void, window, "release");
	fclose(report);
	objc_autoreleasePoolPop(pool);
	return 0;
}
