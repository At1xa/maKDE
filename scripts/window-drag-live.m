/* A disposable titled window; return the pointer and foreground application. */
#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#include <stdio.h>
#include <stdlib.h>
#include <dlfcn.h>
#include <string.h>

static int
spacetype(void)
{
	int (*connection)(void) = dlsym(RTLD_DEFAULT, "SLSMainConnectionID");
	CFArrayRef (*copy)(int) = dlsym(RTLD_DEFAULT, "SLSCopyManagedDisplaySpaces");
	NSArray *displays = CFBridgingRelease(copy(connection()));

	return [displays.firstObject[@"Current Space"][@"type"] intValue];
}

static void
pump(double seconds)
{
	NSDate *end = [NSDate dateWithTimeIntervalSinceNow:seconds];

	while ([end timeIntervalSinceNow] > 0) {
		NSEvent *event = [NSApp nextEventMatchingMask:NSEventMaskAny
		    untilDate:[NSDate dateWithTimeIntervalSinceNow:0.01]
		    inMode:NSDefaultRunLoopMode dequeue:YES];
		if (event)
			[NSApp sendEvent:event];
	}
}

static void
mouse(CGEventType type, CGPoint point)
{
	CGEventRef event = CGEventCreateMouseEvent(NULL, type, point,
	    kCGMouseButtonLeft);

	CGEventPost(kCGHIDEventTap, event);
	CFRelease(event);
	pump(0.06);
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		NSWindow *window;
		NSRunningApplication *front;
		CGEventRef event;
		CGPoint pointer, start, end;
		NSRect frame;
		double primary, top, expected;
		int i, ok, fullscreen;
		int (*connection)(void) = dlsym(RTLD_DEFAULT, "SLSMainConnectionID");
		int (*find)(int, int, int, int, CGPoint *, CGPoint *, unsigned *, int *) = dlsym(RTLD_DEFAULT, "SLSFindWindowAndOwner");
		unsigned hit;
		int owner;
		CGPoint local;

		if (argc != 2 && argc != 3)
			return 2;
		fullscreen = argc == 3 && !strcmp(argv[2], "fullscreen");
		if (argc == 3 && !fullscreen && !freopen(argv[2], "w", stdout))
			return 2;
		expected = strtod(argv[1], NULL);
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:fullscreen ?
		    NSApplicationActivationPolicyAccessory :
		    NSApplicationActivationPolicyRegular];
		[NSApp finishLaunching];
		front = NSWorkspace.sharedWorkspace.frontmostApplication;
		event = CGEventCreate(NULL);
		pointer = CGEventGetLocation(event);
		CFRelease(event);
		primary = NSMaxY(NSScreen.screens.firstObject.frame);
		window = [[NSWindow alloc] initWithContentRect:
		    NSMakeRect(400, primary - 360, 360, 180)
		    styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable
		    backing:NSBackingStoreBuffered defer:NO];
		window.title = @"mak4 window-boundary probe";
		window.releasedWhenClosed = NO;
		[window makeKeyAndOrderFront:nil];
		[NSApp activateIgnoringOtherApps:YES];
		pump(0.3);
		if (argc == 3 && !fullscreen) {
			pump(4);
			[window setFrameTopLeftPoint:NSMakePoint(400, primary - expected)];
			pump(1);
		}
		printf("Probe Space type %d (0 desktop, 4 fullscreen)\n", spacetype());
		if (spacetype() != (fullscreen ? 4 : 0)) {
			[window close];
			[front activateWithOptions:0];
			fputs("Unexpected Space type; no drag performed\n", stderr);
			return 2;
		}
		frame = window.frame;
		if (argc != 3 || fullscreen) {
			start = CGPointMake(NSMinX(frame) + 120,
			    primary - NSMaxY(frame) + 11);
			mouse(kCGEventMouseMoved, start);
			mouse(kCGEventLeftMouseDown, start);
			for (i = 1; i <= 20; i++) {
				end = CGPointMake(start.x, start.y + (5 - start.y) * i / 20);
				mouse(kCGEventLeftMouseDragged, end);
			}
			mouse(kCGEventLeftMouseUp, end);
			pump(0.2);
		}
		top = primary - NSMaxY(window.frame);
		ok = top >= expected && top < expected + 3;
		printf("%s: window top %.1f pt; expected %.1f..%.1f\n",
		    ok ? "PASS" : "FAIL", top, expected, expected + 3);
		frame = window.frame;
		for (i = 2; argc == 3 && !fullscreen && i <= 18; i += 8) {
			start = CGPointMake(NSMinX(frame) + 150,
			    primary - NSMaxY(frame) + i);
			hit = 0;
			if (!find || !connection || find(connection(), 0, 1, 0,
			    &start, &local, &hit, &owner))
				ok = 0;
			ok &= hit == (unsigned)window.windowNumber;
			printf("%s: title-bar input at %d pt below its top\n",
			    hit == (unsigned)window.windowNumber ? "PASS" : "FAIL", i);
		}
		[window close];
		mouse(kCGEventMouseMoved, pointer);
		[front activateWithOptions:0];
		return !ok;
	}
}
