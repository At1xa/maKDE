/* A disposable titled window; return the pointer and foreground application.
 */
#include <ApplicationServices/ApplicationServices.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/objc.h"

enum {
	POLICY_REGULAR = 0L,
	POLICY_ACCESSORY = 1L,
	STYLE_TITLED_CLOSABLE = (1UL << 0) | (1UL << 1),
	BACKING_BUFFERED = 2UL
};

static int
spacetype(void)
{
	int (*connection)(void);
	CFArrayRef (*copy)(int);
	CFArrayRef displays;
	int type = -1;

	connection = (int (*)(void))dlsym(RTLD_DEFAULT, "SLSMainConnectionID");
	copy = (CFArrayRef (*)(int))dlsym(RTLD_DEFAULT,
	                                  "SLSCopyManagedDisplaySpaces");
	if (!connection || !copy)
		return -1;
	displays = copy(connection());
	if (displays) {
		if (CFArrayGetCount(displays) > 0) {
			id first = (id)CFArrayGetValueAtIndex(displays, 0);
			id cur = mak4_get(first, "Current Space");
			id tv = mak4_get(cur, "type");

			if (tv)
				type = MSG(int, tv, "intValue");
		}
		CFRelease(displays);
	}
	return type;
}

static void
pump(id app, double seconds)
{
	id end = MSG1(id, CLS("NSDate"),
	              "dateWithTimeIntervalSinceNow:", double, seconds);

	while (MSG(double, end, "timeIntervalSinceNow") > 0) {
		id step = MSG1(id, CLS("NSDate"),
		               "dateWithTimeIntervalSinceNow:", double, 0.01);
		id event =
			MSG4(id, app,
			     "nextEventMatchingMask:untilDate:inMode:dequeue:",
			     unsigned long, ~0UL, id, step, id,
			     (id)kCFRunLoopDefaultMode, BOOL, YES);

		if (event)
			MSG1(void, app, "sendEvent:", id, event);
	}
}

static void
mouse(id app, CGEventType type, CGPoint point)
{
	CGEventRef event =
		CGEventCreateMouseEvent(NULL, type, point, kCGMouseButtonLeft);

	CGEventPost(kCGHIDEventTap, event);
	CFRelease(event);
	pump(app, 0.06);
}

int
main(int argc, char **argv)
{
	void *pool = objc_autoreleasePoolPush();
	id app, ws, front, screens, window;
	CGEventRef event;
	CGPoint pointer, start, end = CGPointZero, local;
	CGRect frame;
	double primary, top, expected;
	int i, ok, fullscreen, owner, rc;
	int (*connection)(void);
	int (*find)(int, int, int, int, CGPoint *, CGPoint *, unsigned *,
	            int *);
	unsigned hit;

	connection = (int (*)(void))dlsym(RTLD_DEFAULT, "SLSMainConnectionID");
	find = (int (*)(int, int, int, int, CGPoint *, CGPoint *, unsigned *,
	                int *))dlsym(RTLD_DEFAULT, "SLSFindWindowAndOwner");
	if (argc != 2 && argc != 3) {
		objc_autoreleasePoolPop(pool);
		return 2;
	}
	fullscreen = argc == 3 && !strcmp(argv[2], "fullscreen");
	if (argc == 3 && !fullscreen && !freopen(argv[2], "w", stdout)) {
		objc_autoreleasePoolPop(pool);
		return 2;
	}
	expected = strtod(argv[1], NULL);
	app = MSG(id, CLS("NSApplication"), "sharedApplication");
	MSG1(BOOL, app, "setActivationPolicy:", long,
	     fullscreen ? POLICY_ACCESSORY : POLICY_REGULAR);
	MSG(void, app, "finishLaunching");
	ws = MSG(id, CLS("NSWorkspace"), "sharedWorkspace");
	front = MSG(id, ws, "frontmostApplication");
	event = CGEventCreate(NULL);
	pointer = CGEventGetLocation(event);
	CFRelease(event);
	screens = MSG(id, CLS("NSScreen"), "screens");
	primary = CGRectGetMaxY(MSG(CGRect, mak4_at(screens, 0), "frame"));
	window = MSG4(id, MSG(id, CLS("NSWindow"), "alloc"),
	              "initWithContentRect:styleMask:backing:defer:", CGRect,
	              CGRectMake(400, primary - 360, 360, 180), unsigned long,
	              STYLE_TITLED_CLOSABLE, unsigned long, BACKING_BUFFERED,
	              BOOL, NO);
	window = MSG(id, window, "autorelease");
	MSG1(void, window, "setTitle:", id, STR("mak4 window-boundary probe"));
	MSG1(void, window, "setReleasedWhenClosed:", BOOL, NO);
	MSG1(void, window, "makeKeyAndOrderFront:", id, nil);
	MSG1(void, app, "activateIgnoringOtherApps:", BOOL, YES);
	pump(app, 0.3);
	if (argc == 3 && !fullscreen) {
		pump(app, 4);
		MSG1(void, window, "setFrameTopLeftPoint:", CGPoint,
		     CGPointMake(400, primary - expected));
		pump(app, 1);
	}
	printf("Probe Space type %d (0 desktop, 4 fullscreen)\n", spacetype());
	if (spacetype() != (fullscreen ? 4 : 0)) {
		MSG(void, window, "close");
		if (front)
			MSG1(BOOL, front,
			     "activateWithOptions:", unsigned long, 0UL);
		fputs("Unexpected Space type; no drag performed\n", stderr);
		objc_autoreleasePoolPop(pool);
		return 2;
	}
	frame = MSG(CGRect, window, "frame");
	if (argc != 3 || fullscreen) {
		start = CGPointMake(CGRectGetMinX(frame) + 120,
		                    primary - CGRectGetMaxY(frame) + 11);
		mouse(app, kCGEventMouseMoved, start);
		mouse(app, kCGEventLeftMouseDown, start);
		for (i = 1; i <= 20; i++) {
			end = CGPointMake(start.x,
			                  start.y + (5 - start.y) * i / 20);
			mouse(app, kCGEventLeftMouseDragged, end);
		}
		mouse(app, kCGEventLeftMouseUp, end);
		pump(app, 0.2);
	}
	frame = MSG(CGRect, window, "frame");
	top = primary - CGRectGetMaxY(frame);
	ok = top >= expected && top < expected + 3;
	printf("%s: window top %.1f pt; expected %.1f..%.1f\n",
	       ok ? "PASS" : "FAIL", top, expected, expected + 3);
	for (i = 2; argc == 3 && !fullscreen && i <= 18; i += 8) {
		unsigned wn = (unsigned)MSG(long, window, "windowNumber");

		start = CGPointMake(CGRectGetMinX(frame) + 150,
		                    primary - CGRectGetMaxY(frame) + i);
		hit = 0;
		if (!find || !connection ||
		    find(connection(), 0, 1, 0, &start, &local, &hit, &owner))
			ok = 0;
		ok &= hit == wn;
		printf("%s: title-bar input at %d pt below its top\n",
		       hit == wn ? "PASS" : "FAIL", i);
	}
	MSG(void, window, "close");
	mouse(app, kCGEventMouseMoved, pointer);
	if (front)
		MSG1(BOOL, front, "activateWithOptions:", unsigned long, 0UL);
	rc = !ok;
	objc_autoreleasePoolPop(pool);
	return rc;
}
