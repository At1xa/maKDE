#import <AppKit/AppKit.h>
#include <dlfcn.h>
#include <limits.h>
#include <mach-o/dyld.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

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

static int
injected(void)
{
	uint32_t i;

	for (i = 0; i < _dyld_image_count(); ++i)
		if (strstr(_dyld_get_image_name(i), "menubar-bar") ||
		    strstr(_dyld_get_image_name(i), "menubar-status"))
			return 1;
	return 0;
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
		NSRunningApplication *original;
		NSWindow *fixture;
		NSMenu *menu;
		NSMenuItem *application;
		NSView *buttons;
		NSRect toolbar;
		CGEventRef event;
		CGPoint pointer, away, edge;
		CGRect display;
		NSString *status;
		NSString *directory = nil, *root;
		void *library = NULL;
		const char *(*call)(const char *, const char *) = NULL;
		NSData *configuration;
		NSDate *deadline;
		unsigned window = 0, candidate, i, intermediate = 0;
		unsigned long long space = 0, parent;
		unsigned long before = 0, after = 0;
		unsigned long height, publications = 0;
		double y = 0;
		int shown = 0, hidden = 0, held = 0, result = 1;
		int expected = argc == 3 && !strcmp(argv[1], "--runtime");

		if (!CGPreflightPostEventAccess() || !request(1)) {
			fputs("Installed panel and event-posting access required\n", stderr);
			return 2;
		}
		height = number(request(1), @"nativeMenuHeight=");
		original = NSWorkspace.sharedWorkspace.frontmostApplication;
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
		[NSApp finishLaunching];
		menu = [[NSMenu alloc] initWithTitle:@"Main"];
		application = [menu addItemWithTitle:@"Application" action:nil keyEquivalent:@""];
		application.submenu = [[NSMenu alloc] initWithTitle:@"Application"];
		[application.submenu addItemWithTitle:@"Quit" action:@selector(terminate:) keyEquivalent:@"q"];
		NSApp.mainMenu = menu;
		event = CGEventCreate(NULL);
		pointer = CGEventGetLocation(event);
		CFRelease(event);
		display = CGDisplayBounds(CGMainDisplayID());
		away = CGPointMake(CGRectGetMidX(display), CGRectGetMidY(display));
		edge = CGPointMake(CGRectGetMidX(display), CGRectGetMinY(display));
		fixture = [[NSWindow alloc] initWithContentRect:NSMakeRect(100, 100, 600, 400)
		    styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
		    NSWindowStyleMaskResizable backing:NSBackingStoreBuffered defer:NO];
		fixture.releasedWhenClosed = NO;
		fixture.title = @"mak4 fullscreen reveal test";
		fixture.toolbar = [[NSToolbar alloc] initWithIdentifier:@"mak4.reveal.test"];
		fixture.collectionBehavior = NSWindowCollectionBehaviorFullScreenPrimary;
		@try {
			move(away);
			[fixture makeKeyAndOrderFront:nil];
			[NSApp activateIgnoringOtherApps:YES];
			pump(.5);
			if (expected) {
				root = @(argv[2]);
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
			}
			[fixture toggleFullScreen:nil];
			deadline = [NSDate dateWithTimeIntervalSinceNow:8];
			while (deadline.timeIntervalSinceNow > 0 && !space) {
				pump(.1);
				status = request(1);
				for (NSString *line in [status componentsSeparatedByString:@"\n"])
					if ([line containsString:@"onSpace=1 fullscreen=1"])
						sscanf(line.UTF8String, " display=%*u space=%llu", &space);
			}
			if (!space)
				@throw [NSException exceptionWithName:@"test" reason:@"No panel on the new fullscreen Space" userInfo:nil];
			pump(.5);
			for (NSString *line in [request(3) componentsSeparatedByString:@"\n"])
				if (sscanf(line.UTF8String, "%u %llu", &candidate, &parent) == 2 && parent == space && !window)
					window = candidate;
			printf("fixture=%d window=%u injected=%d expected=%d\n", getpid(), window, injected(), expected);
			if (!window || injected() != expected)
				@throw [NSException exceptionWithName:@"test" reason:@"Fixture runtime or panel window is unavailable" userInfo:nil];
			pump(1);
			before = number(request(1), @"serverReveals=");
			move(edge);
			for (i = 0; i < 200; ++i) {
				pump(.01);
				if (sample(window, &y)) {
					if (y < 0 && y > -80)
						++intermediate;
					if (y == 0)
						shown = 1;
				}
			}
			buttons = [fixture standardWindowButton:NSWindowCloseButton].superview;
			toolbar = [buttons.window convertRectToScreen:
			    [buttons convertRect:buttons.bounds toView:nil]];
			printf("titlebar=%s contentLayout=%s\n", NSStringFromRect(toolbar).UTF8String,
			    NSStringFromRect(fixture.contentLayoutRect).UTF8String);
			if (shown && buttons.window && NSHeight(toolbar) > 0) {
				move(CGPointMake(NSMidX(toolbar),
				    NSMaxY(NSScreen.screens.firstObject.frame) - NSMinY(toolbar) - 1));
				held = 1;
				for (i = 0; i < 100; ++i) {
					pump(.01);
					if (!sample(window, &y) || y != 0)
						held = 0;
				}
			}
			move(away);
			for (i = 0; i < 250; ++i) {
				pump(.01);
				if (!sample(window, &y))
					hidden = 1;
			}
			status = request(1);
			after = number(status, @"serverReveals=");
			printf("window=%u space=%llu shown=%d hidden=%d toolbarHeld=%d intermediate=%u serverWakes=%lu uninjected=%d\n",
			    window, space, shown, hidden, held, intermediate, after - before, !injected());
			printf("nativeMenuHeight=%lu unchanged=%d\n", height,
			    height > 0 && height != ULONG_MAX &&
			    height == number(status, @"nativeMenuHeight="));
			if (expected) {
				const char *report = call("verify", "");
				NSString *text = report ? @(report) : nil;

				publications = number(text, @"retiredTitlePublications=");
				printf("retiredTitlePublications=%lu\n", publications);
				if (number(text, @"nativeTitlesRetired=") != 1 ||
				    number(text, @"nativeTitleWindows=") != 0)
					publications = 0;
			}
			result = shown && hidden && held && after > before &&
			    height > 0 && height != ULONG_MAX &&
			    height == number(status, @"nativeMenuHeight=") &&
			    injected() == expected && (!expected || publications > 0) ? 0 : 1;
		} @catch (NSException *exception) {
			fprintf(stderr, "%s\n", exception.reason.UTF8String);
		} @finally {
			if (call)
				call("restore", "");
			if (fixture.styleMask & NSWindowStyleMaskFullScreen) {
				[fixture toggleFullScreen:nil];
				pump(2);
			}
			[fixture close];
			if (library)
				dlclose(library);
			if (directory)
				[NSFileManager.defaultManager removeItemAtPath:directory error:nil];
			move(pointer);
			[original activateWithOptions:0];
			pump(.5);
		}
		return result;
	}
}
