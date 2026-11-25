/*
 * Physical click by global coordinates, or by the current server bounds of an
 * owned window.
 */
#import <AppKit/AppKit.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int
windowPoint(pid_t owner, CGWindowID number, double fx, double fy,
    CGPoint *point)
{
	NSArray *windows = CFBridgingRelease(CGWindowListCopyWindowInfo(
	    kCGWindowListOptionOnScreenOnly, kCGNullWindowID));
	NSDictionary *window;

	for (window in windows) {
		CGRect bounds = CGRectZero;

		if ([window[(id)kCGWindowNumber] unsignedIntValue] != number ||
		    [window[(id)kCGWindowOwnerPID] intValue] != owner)
			continue;
		if (!CGRectMakeWithDictionaryRepresentation(
		    (__bridge CFDictionaryRef)window[(id)kCGWindowBounds],
		    &bounds))
			return 0;
		*point = CGPointMake(bounds.origin.x + bounds.size.width * fx,
		    bounds.origin.y + bounds.size.height * fy);
		return 1;
	}
	return 0;
}

static void
move(CGPoint point)
{
	CGEventRef e = CGEventCreateMouseEvent(NULL, kCGEventMouseMoved,
	    point, kCGMouseButtonLeft);

	CGEventPost(kCGHIDEventTap, e);
	CFRelease(e);
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		static const CGEventType types[] = {
			kCGEventLeftMouseDown, kCGEventLeftMouseUp
		};
		int owned;
		CGEventRef c;
		CGPoint saved, point = CGPointZero;
		pid_t owner;
		CGWindowID number;
		double fx, fy;
		size_t i;

		if (argc == 4 && !strcmp(argv[1], "--move")) {
			CGEventRef current;
			CGPoint actual;

			if (!CGPreflightPostEventAccess())
				return 3;
			move(CGPointMake(atof(argv[2]), atof(argv[3])));
			usleep(700000);
			current = CGEventCreate(NULL);
			actual = CGEventGetLocation(current);
			CFRelease(current);
			printf("Cursor at %.1f %.1f\n", actual.x, actual.y);
			return 0;
		}
		owned = argc >= 4 && !strcmp(argv[1], "--window");
		if ((!owned && argc != 3) ||
		    (owned && argc != 4 && argc != 6))
			return 2;
		if (!CGPreflightPostEventAccess()) {
			fputs("Physical event posting is unavailable for this "
			    "process\n", stderr);
			return 3;
		}
		c = CGEventCreate(NULL);
		saved = CGEventGetLocation(c);
		CFRelease(c);
		owner = owned ? atoi(argv[2]) : 0;
		number = owned ? (CGWindowID)strtoul(argv[3], NULL, 10) : 0;
		fx = argc == 6 ? atof(argv[4]) : 0.5;
		fy = argc == 6 ? atof(argv[5]) : 0.5;
		if (owned) {
			if (owner <= 0 || !number || fx <= 0 || fx >= 1 ||
			    fy <= 0 || fy >= 1 ||
			    !windowPoint(owner, number, fx, fy, &point)) {
				fputs("Target window is not visible and owned "
				    "by the requested process\n", stderr);
				return 2;
			}
		} else {
			point = CGPointMake(atof(argv[1]), atof(argv[2]));
		}
		move(point);
		usleep(150000);
		if (owned && !windowPoint(owner, number, fx, fy, &point)) {
			move(saved);
			return 2;
		}
		for (i = 0; i < sizeof(types) / sizeof(types[0]); i++) {
			CGEventRef e = CGEventCreateMouseEvent(NULL, types[i],
			    point, kCGMouseButtonLeft);

			CGEventPost(kCGHIDEventTap, e);
			CFRelease(e);
			usleep(30000);
		}
		usleep(350000);
		move(saved);
		if (owned)
			printf("Clicked window %u at server point %.1f %.1f\n",
			    number, point.x, point.y);
	}
	return 0;
}
