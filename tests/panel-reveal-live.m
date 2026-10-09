#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#include <dlfcn.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/panel/space-reveal.h"

static void
pump(double seconds)
{
	NSDate *end;
	NSEvent *event;

	end = [NSDate dateWithTimeIntervalSinceNow:seconds];
	while (end.timeIntervalSinceNow > 0) {
		event = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:end
		    inMode:NSDefaultRunLoopMode dequeue:YES];
		if (event)
			[NSApp sendEvent:event];
	}
	[NSApp updateWindows];
}

static NSString *
request(int message)
{
	CFMessagePortRef host;
	CFDataRef reply = NULL;
	NSString *text = nil;

	host = CFMessagePortCreateRemote(NULL, CFSTR("org.mak4.panel.host"));
	if (!host)
		return nil;
	if (CFMessagePortSendRequest(host, message, NULL, .2, .2,
	    kCFRunLoopDefaultMode, &reply) == kCFMessagePortSuccess && reply)
		text = [[NSString alloc] initWithData:(__bridge NSData *)reply
		    encoding:NSUTF8StringEncoding];
	if (reply)
		CFRelease(reply);
	CFRelease(host);
	return text;
}

static void
move(CGPoint point)
{
	CGEventRef event, previous;
	CGPoint old;

	previous = CGEventCreate(NULL);
	old = CGEventGetLocation(previous);
	CFRelease(previous);
	event = CGEventCreateMouseEvent(NULL, kCGEventMouseMoved, point,
	    kCGMouseButtonLeft);
	CGEventSetIntegerValueField(event, kCGMouseEventDeltaX,
	    (int64_t)(point.x - old.x));
	CGEventSetIntegerValueField(event, kCGMouseEventDeltaY,
	    point.y == 0 ? -1 : (int64_t)(point.y - old.y));
	CGEventPost(kCGHIDEventTap, event);
	CFRelease(event);
}

static NSRunningApplication *
fullscreenApp(CGPoint *toolbar, pid_t owner)
{
	CFTypeRef windows, focused, value, button, position, size;
	AXUIElementRef app;
	CGPoint point;
	CGSize extent;
	BOOL fullscreen, located;
	NSMutableArray *candidates;
	NSRunningApplication *front;
	NSMutableArray *ordered;

	front = NSWorkspace.sharedWorkspace.frontmostApplication;
	candidates = [NSWorkspace.sharedWorkspace.runningApplications mutableCopy];
	if (front) {
		[candidates removeObject:front];
		[candidates insertObject:front atIndex:0];
	}
	for (NSRunningApplication *candidate in candidates) {
		if (owner && candidate.processIdentifier != owner)
			continue;
		app = AXUIElementCreateApplication(candidate.processIdentifier);
		windows = NULL;
		AXUIElementCopyAttributeValue(app, kAXWindowsAttribute, &windows);
		focused = NULL;
		AXUIElementCopyAttributeValue(app, kAXFocusedWindowAttribute, &focused);
		CFRelease(app);
		ordered = [(__bridge NSArray *)windows mutableCopy] ?: [NSMutableArray new];
		if (focused) {
			[ordered removeObject:(__bridge id)focused];
			[ordered insertObject:(__bridge id)focused atIndex:0];
			CFRelease(focused);
		}
		for (id entry in ordered) {
			AXUIElementRef window = (__bridge AXUIElementRef)entry;

			value = button = position = size = NULL;
			AXUIElementCopyAttributeValue(window, CFSTR("AXFullScreen"), &value);
			fullscreen = value && CFEqual(value, kCFBooleanTrue);
			if (value)
				CFRelease(value);
			if (!fullscreen)
				continue;
			AXUIElementCopyAttributeValue(window, kAXCloseButtonAttribute, &button);
			if (button) {
				AXUIElementCopyAttributeValue((AXUIElementRef)button, kAXPositionAttribute, &position);
				AXUIElementCopyAttributeValue((AXUIElementRef)button, kAXSizeAttribute, &size);
				CFRelease(button);
			}
			located = position && size &&
			    AXValueGetValue((AXValueRef)position, kAXValueCGPointType, &point) &&
			    AXValueGetValue((AXValueRef)size, kAXValueCGSizeType, &extent);
			if (position)
				CFRelease(position);
			if (size)
				CFRelease(size);
			if (located || !owner) {
				if (located)
					*toolbar = CGPointMake(point.x + extent.width / 2,
					    point.y + extent.height / 2);
				CFRelease(windows);
				return candidate;
			}
		}
		if (windows)
			CFRelease(windows);
	}
	return nil;
}

static int
sample(unsigned window, double *y)
{
	NSArray *windows;
	CGRect bounds;

	windows = CFBridgingRelease(CGWindowListCopyWindowInfo(
	    kCGWindowListOptionIncludingWindow, window));
	for (NSDictionary *entry in windows) {
		if ([entry[(id)kCGWindowNumber] unsignedIntValue] != window)
			continue;
		if (!CGRectMakeWithDictionaryRepresentation(
		    (__bridge CFDictionaryRef)entry[(id)kCGWindowBounds], &bounds))
			return 0;
		*y = bounds.origin.y;
		return [entry[(id)kCGWindowIsOnscreen] boolValue];
	}
	return 0;
}

static unsigned long
number(NSString *status, NSString *name)
{
	NSRange range;

	if (!status)
		return 0;
	range = [status rangeOfString:name];
	return range.location == NSNotFound ? 0 :
	    strtoul(status.UTF8String + range.location + range.length, NULL, 10);
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		NSRunningApplication *original, *existing;
		NSWindow *fixture = nil;
		NSMenu *menu;
		NSMenuItem *application;
		NSView *buttons;
		NSRect toolbar;
		CGEventRef event;
		CGPoint pointer, away, edge, toolbarPoint;
		CGRect display;
		NSString *status;
		NSString *directory = nil, *root;
		void *library = NULL;
		const char *(*call)(const char *, const char *) = NULL;
		NSData *configuration;
		NSDate *deadline;
		unsigned window = 0, candidate, i;
		unsigned long long space = 0, parent, wall = 0;
		unsigned long height, publications = 0;
		double y = 0, hold = 1;
		char *end;
		int shown = 0, hidden = 0, held = 0, result = 1;
		int new_space;
		__block BOOL entered = NO;
		id entering = nil;

		new_space = argc > 2 && !strcmp(argv[argc - 1], "--new-space");
		if (new_space)
			argc--;
		if (argc == 3)
			hold = strtod(argv[2], &end);
		if ((argc != 2 && argc != 3) || (argc == 3 &&
		    (!*argv[2] || *end || !isfinite(hold) || hold < 1 || hold > 30))) {
			fputs("usage: panel-reveal-live-test INSTALLED_ROOT "
			    "[HOLD_SECONDS] [--new-space]\n", stderr);
			return 2;
		}
		root = @(argv[1]);
		status = request(1);
		if (!CGPreflightPostEventAccess() || !status) {
			fputs("Installed panel and event-posting access required\n", stderr);
			return 2;
		}
		if (number(status, @"pid=") == (unsigned long)getpid()) {
			fputs("Reveal host must be a separate process\n", stderr);
			return 2;
		}
		printf("panelHost=%lu fixture=%d\n", number(status, @"pid="),
		    getpid());
		height = number(status, @"nativeMenuHeight=");
		original = NSWorkspace.sharedWorkspace.frontmostApplication;
		existing = new_space ? nil : fullscreenApp(&toolbarPoint, 0);
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:existing ? NSApplicationActivationPolicyProhibited : NSApplicationActivationPolicyRegular];
		[NSApp finishLaunching];
		if (!existing) {
		menu = [[NSMenu alloc] initWithTitle:@"Main"];
		application = [menu addItemWithTitle:@"Application" action:nil keyEquivalent:@""];
		application.submenu = [[NSMenu alloc] initWithTitle:@"Application"];
		[application.submenu addItemWithTitle:@"Quit" action:@selector(terminate:) keyEquivalent:@"q"];
		NSApp.mainMenu = menu;
		}
		event = CGEventCreate(NULL);
		pointer = CGEventGetLocation(event);
		CFRelease(event);
		display = CGDisplayBounds(CGMainDisplayID());
		away = CGPointMake(CGRectGetMidX(display), CGRectGetMidY(display));
		edge = CGPointMake(CGRectGetMidX(display), CGRectGetMinY(display));
		if (!existing) {
		fixture = [[NSWindow alloc] initWithContentRect:NSMakeRect(100, 100, 600, 400)
		    styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
		    NSWindowStyleMaskResizable backing:NSBackingStoreBuffered defer:NO];
		fixture.releasedWhenClosed = NO;
		fixture.title = @"mak4 fullscreen reveal test";
		fixture.toolbar = [[NSToolbar alloc] initWithIdentifier:@"mak4.reveal.test"];
		fixture.collectionBehavior = NSWindowCollectionBehaviorFullScreenPrimary;
		}
		@try {
			move(away);
			if (existing) {
				printf("Reusing fullscreen app pid=%d\n", existing.processIdentifier);
				[existing activateWithOptions:0];
				deadline = [NSDate dateWithTimeIntervalSinceNow:2];
				while (NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier !=
				    existing.processIdentifier && deadline.timeIntervalSinceNow > 0)
					pump(.01);
				entered = YES;
			} else {
			[fixture makeKeyAndOrderFront:nil];
			[NSApp activateIgnoringOtherApps:YES];
			deadline = [NSDate dateWithTimeIntervalSinceNow:2];
			while ((!NSApp.active || !fixture.keyWindow || !fixture.onActiveSpace) && deadline.timeIntervalSinceNow > 0)
				pump(.01);
			if (!NSApp.active || !fixture.keyWindow || !fixture.onActiveSpace)
				@throw [NSException exceptionWithName:@"test" reason:@"Fixture did not become active" userInfo:nil];
				directory = [NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
				[NSFileManager.defaultManager createDirectoryAtPath:directory
				    withIntermediateDirectories:YES attributes:nil error:nil];
				configuration = [NSData dataWithContentsOfFile:
				    [root stringByAppendingPathComponent:@"config/panel.json"]];
				if (![configuration writeToFile:[directory stringByAppendingPathComponent:@"bar.json"] atomically:YES])
					@throw [NSException exceptionWithName:@"test" reason:@"Cannot prepare installed configuration" userInfo:nil];
				library = dlopen([root stringByAppendingPathComponent:@"build/menubar-bar.dylib"].fileSystemRepresentation, RTLD_NOW | RTLD_LOCAL);
				call = library ? dlsym(library, "mak4_menubar_bar_call") : NULL;
				if (!call || strncmp(call("set", directory.UTF8String), "PASS:", 5))
					@throw [NSException exceptionWithName:@"test" reason:@"Cannot load installed menu runtime" userInfo:nil];
			entering = [NSNotificationCenter.defaultCenter
			    addObserverForName:NSWindowDidEnterFullScreenNotification
			    object:fixture queue:nil usingBlock:^(NSNotification *note) {
				(void)note;
				entered = YES;
			    }];
			[fixture toggleFullScreen:nil];
			}
			deadline = [NSDate dateWithTimeIntervalSinceNow:8];
			while (deadline.timeIntervalSinceNow > 0 && (!entered || !space)) {
				if (!entered) {
					pump(.01);
					continue;
				}
				status = request(1);
				for (NSString *line in [status componentsSeparatedByString:@"\n"])
					if ([line containsString:@"onSpace=1 fullscreen=1"])
						sscanf(line.UTF8String, " display=%*u space=%llu", &space);
				if (!space)
					pump(.01);
			}
			if (!space)
				@throw [NSException exceptionWithName:@"test" reason:@"No panel on the new fullscreen Space" userInfo:nil];
			for (NSString *line in [request(1) componentsSeparatedByString:@"\n"])
				if ([line containsString:@"onSpace=1 fullscreen=1"]) {
					NSRange field = [line rangeOfString:@"wall="];
					if (field.location != NSNotFound)
						wall = strtoull(line.UTF8String + field.location +
						    field.length, NULL, 10);
				}
			deadline = [NSDate dateWithTimeIntervalSinceNow:2];
			while (!window && deadline.timeIntervalSinceNow > 0) {
				for (NSString *line in [request(3) componentsSeparatedByString:@"\n"])
					if (sscanf(line.UTF8String, "%u %llu", &candidate, &parent) == 2 && parent == space && !window)
						window = candidate;
				if (!window)
					pump(.01);
			}
			printf("owner=%d window=%u reused=%d\n",
			    existing ? existing.processIdentifier : getpid(), window, existing != nil);
			if (!window)
				@throw [NSException exceptionWithName:@"test" reason:@"Fixture runtime or panel window is unavailable" userInfo:nil];
			deadline = [NSDate dateWithTimeIntervalSinceNow:2];
			while (sample(window, &y) && deadline.timeIntervalSinceNow > 0)
				pump(.01);
			if (sample(window, &y))
				@throw [NSException exceptionWithName:@"test" reason:@"Panel did not initially hide away from the edge" userInfo:nil];
			move(edge);
			for (i = 0; i < 200 && !shown; ++i) {
				pump(.01);
				if (sample(window, &y)) {
					if (y == 0)
						shown = 1;
				}
			}
			if (shown) {
				if (existing) {
					CGPoint previous = CGPointMake(NAN, NAN);
					unsigned stable = 0;

					deadline = [NSDate dateWithTimeIntervalSinceNow:2];
					while (stable < 10 && deadline.timeIntervalSinceNow > 0) {
						if (!fullscreenApp(&toolbarPoint,
						    existing.processIdentifier))
							break;
					stable = CGRectContainsPoint(display, toolbarPoint) &&
					    CGPointEqualToPoint(previous, toolbarPoint) ?
						    stable + 1 : 0;
						previous = toolbarPoint;
						pump(.01);
					}
					if (stable < 10)
						@throw [NSException exceptionWithName:@"test" reason:@"Cannot locate existing fullscreen toolbar" userInfo:nil];
				} else {
					buttons = [fixture standardWindowButton:NSWindowCloseButton].superview;
					toolbar = [buttons.window convertRectToScreen:
					    [buttons convertRect:buttons.bounds toView:nil]];
					toolbarPoint = CGPointMake(NSMidX(toolbar),
					    NSMaxY(NSScreen.screens.firstObject.frame) - NSMinY(toolbar) - 1);
				}
				move(toolbarPoint);
				printf("toolbarRevealStart=%.6f wall=%llu\n",
				    mak4_space_reveal_read(wall), wall);
				printf("toolbarPoint={%.3f,%.3f}\n", toolbarPoint.x,
				    toolbarPoint.y);
				held = 1;
				deadline = [NSDate dateWithTimeIntervalSinceNow:hold];
				while (deadline.timeIntervalSinceNow > 0) {
					pump(.01);
					if (!sample(window, &y) || y != 0) {
						if (held)
							printf("toolbarHoldLost y=%.3f remaining=%.3f "
							    "nativeReveal=%.6f\n", y,
							    deadline.timeIntervalSinceNow,
							    mak4_space_reveal_read(wall));
						held = 0;
					}
				}
				printf("toolbarHoldSeconds=%.3f held=%d\n", hold, held);
			}
			move(away);
			for (i = 0; i < 250 && !hidden; ++i) {
				pump(.01);
				if (!sample(window, &y))
					hidden = 1;
			}
			status = request(1);
			printf("window=%u space=%llu shown=%d hidden=%d toolbarHeld=%d\n",
			    window, space, shown, hidden, held);
			printf("nativeMenuHeight=%lu unchanged=%d\n", height,
			    height > 0 && height != ULONG_MAX &&
			    height == number(status, @"nativeMenuHeight="));
			{
				NSString *text;

				if (existing) {
					NSTask *task = [[NSTask alloc] init];
					NSPipe *pipe = [NSPipe pipe];

					task.executableURL = [NSURL fileURLWithPath:
					    [root stringByAppendingPathComponent:@"build/menubar-bar"]];
					task.arguments = @[root, @"status", @"--pid",
					    [NSString stringWithFormat:@"%d", existing.processIdentifier]];
					task.standardOutput = pipe;
					if (![task launchAndReturnError:nil])
						@throw [NSException exceptionWithName:@"test" reason:@"Cannot query existing fullscreen runtime" userInfo:nil];
					text = [[NSString alloc] initWithData:
					    [pipe.fileHandleForReading readDataToEndOfFile] encoding:NSUTF8StringEncoding];
					[task waitUntilExit];
					if (task.terminationStatus)
						@throw [NSException exceptionWithName:@"test" reason:@"Existing fullscreen runtime query failed" userInfo:nil];
				} else {
					const char *report = call("verify", "");

					text = report ? @(report) : nil;
				}

				publications = number(text, @"retiredTitlePublications=");
				printf("retiredTitlePublications=%lu\n", publications);
				if (number(text, @"nativeTitlesRetired=") != 1 ||
				    number(text, @"nativeTitleWindows=") != 0)
					publications = 0;
			}
			result = shown && hidden && held &&
			    height > 0 && height != ULONG_MAX &&
			    height == number(status, @"nativeMenuHeight=") &&
			    publications > 0 ? 0 : 1;
		} @catch (NSException *exception) {
			fprintf(stderr, "%s\n", exception.reason.UTF8String);
		} @finally {
			if (entering)
				[NSNotificationCenter.defaultCenter removeObserver:entering];
			if (call)
				call("restore", "");
			if (fixture.styleMask & NSWindowStyleMaskFullScreen) {
				__block BOOL exited = NO;
				id observer = [NSNotificationCenter.defaultCenter
				    addObserverForName:NSWindowDidExitFullScreenNotification
				    object:fixture queue:nil usingBlock:^(NSNotification *note) {
					(void)note;
					exited = YES;
				    }];

				[fixture toggleFullScreen:nil];
				deadline = [NSDate dateWithTimeIntervalSinceNow:5];
				while (!exited && deadline.timeIntervalSinceNow > 0)
					pump(.01);
				[NSNotificationCenter.defaultCenter removeObserver:observer];
				if (!exited) {
					fputs("Fixture did not exit fullscreen\n", stderr);
					result = 1;
				}
			}
			[fixture close];
			if (library)
				dlclose(library);
			if (directory)
				[NSFileManager.defaultManager removeItemAtPath:directory error:nil];
			move(pointer);
			[original activateWithOptions:0];
			deadline = [NSDate dateWithTimeIntervalSinceNow:2];
			while (NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier !=
			    original.processIdentifier && deadline.timeIntervalSinceNow > 0)
				pump(.01);
		}
		return result;
	}
}
