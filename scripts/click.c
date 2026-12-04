/*
 * Physical click by global coordinates, or by the current server bounds of an
 * owned window.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int
window_point(pid_t owner, CGWindowID number, double fx, double fy,
             CGPoint *point)
{
	CFArrayRef windows = CGWindowListCopyWindowInfo(
		kCGWindowListOptionOnScreenOnly, kCGNullWindowID);
	CFIndex i, n;
	int found = 0;

	if (!windows)
		return 0;
	n = CFArrayGetCount(windows);
	for (i = 0; i < n; i++) {
		CFDictionaryRef window =
			(CFDictionaryRef)CFArrayGetValueAtIndex(windows, i);
		CFNumberRef num_ref = (CFNumberRef)CFDictionaryGetValue(
			window, kCGWindowNumber);
		CFNumberRef pid_ref = (CFNumberRef)CFDictionaryGetValue(
			window, kCGWindowOwnerPID);
		CFDictionaryRef bdict;
		unsigned int win_num = 0;
		int win_pid = 0;
		CGRect bounds = CGRectZero;

		if (!num_ref || !pid_ref)
			continue;
		if (!CFNumberGetValue(num_ref, kCFNumberIntType, &win_num) ||
		    !CFNumberGetValue(pid_ref, kCFNumberIntType, &win_pid))
			continue;
		if (win_num != number || win_pid != owner)
			continue;
		bdict = (CFDictionaryRef)CFDictionaryGetValue(window,
		                                              kCGWindowBounds);
		if (!bdict ||
		    !CGRectMakeWithDictionaryRepresentation(bdict, &bounds))
			break;
		*point =
			CGPointMake(bounds.origin.x + bounds.size.width * fx,
			            bounds.origin.y + bounds.size.height * fy);
		found = 1;
		break;
	}
	CFRelease(windows);
	return found;
}

static void
move(CGPoint point)
{
	CGEventRef e = CGEventCreateMouseEvent(NULL, kCGEventMouseMoved, point,
	                                       kCGMouseButtonLeft);

	CGEventPost(kCGHIDEventTap, e);
	CFRelease(e);
}

int
main(int argc, char **argv)
{
	static const CGEventType types[] = { kCGEventLeftMouseDown,
	                                     kCGEventLeftMouseUp };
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
	if ((!owned && argc != 3) || (owned && argc != 4 && argc != 6))
		return 2;
	if (!CGPreflightPostEventAccess()) {
		fputs("Physical event posting is unavailable for this "
		      "process\n",
		      stderr);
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
		if (owner <= 0 || !number || fx <= 0 || fx >= 1 || fy <= 0 ||
		    fy >= 1 || !window_point(owner, number, fx, fy, &point)) {
			fputs("Target window is not visible and owned by the "
			      "requested process\n",
			      stderr);
			return 2;
		}
	} else {
		point = CGPointMake(atof(argv[1]), atof(argv[2]));
	}
	move(point);
	usleep(150000);
	if (owned && !window_point(owner, number, fx, fy, &point)) {
		move(saved);
		return 2;
	}
	for (i = 0; i < sizeof(types) / sizeof(types[0]); i++) {
		CGEventRef e = CGEventCreateMouseEvent(NULL, types[i], point,
		                                       kCGMouseButtonLeft);

		CGEventPost(kCGHIDEventTap, e);
		CFRelease(e);
		usleep(30000);
	}
	usleep(350000);
	move(saved);
	if (owned)
		printf("Clicked window %u at server point %.1f %.1f\n", number,
		       point.x, point.y);
	return 0;
}
