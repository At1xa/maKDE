#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#include <stdio.h>

static NSWindow *fixture;
static NSRunningApplication *previous;
static CGPoint cursor;
static FILE *report;
static int awaiting_desktop, reported_desktop;
static void (*register_companion)(id, SEL, unsigned, double);

static void
registration(id space, SEL selector, unsigned window, double offset)
{
	fprintf(report, "registration window=%u offset=%.1f\n", window, offset);
	register_companion(space, selector, window, offset);
}

static NSString *
panelinfo(void)
{
	CFMessagePortRef port;
	CFDataRef reply = NULL;
	NSString *text;

	port = CFMessagePortCreateRemote(NULL, CFSTR("org.mak4.panel.host"));
	if (!port)
		return @"unavailable";
	CFMessagePortSendRequest(port, 1, NULL, .1, .1,
	    kCFRunLoopDefaultMode, &reply);
	CFRelease(port);
	if (!reply)
		return @"unavailable";
	text = [[NSString alloc] initWithData:(__bridge NSData *)reply
	    encoding:NSUTF8StringEncoding];
	CFRelease(reply);
	return text;
}

static void
screeninfo(void)
{
	NSScreen *screen = fixture.screen;
	SEL has = sel_registerName("_hasMenuBar:");
	SEL height = sel_registerName("_revealedMenuBarHeight");
	Method hm = class_getInstanceMethod(NSScreen.class, has);
	Method rm = class_getInstanceMethod(NSScreen.class, height);
	BOOL auxiliary = NO;
	BOOL present;
	double revealed;

	if (!hm || !rm || strcmp(method_getTypeEncoding(hm), "B24@0:8^B16") ||
	    strcmp(method_getTypeEncoding(rm), "d16@0:8"))
		abort();
	present = ((BOOL (*)(id, SEL, BOOL *))method_getImplementation(hm))
	    (screen, has, &auxiliary);
	revealed = ((double (*)(id, SEL))method_getImplementation(rm))
	    (screen, height);
	fprintf(report, "screen hasMenuBar=%d auxiliary=%d revealedHeight=%.1f\n",
	    present, auxiliary, revealed);
}

@interface PanelTransitionProbe : NSObject
- (void)enter:(NSTimer *)timer;
- (void)reveal:(NSTimer *)timer;
- (void)sample:(NSTimer *)timer;
- (void)leave:(NSTimer *)timer;
- (void)poll:(NSTimer *)timer;
@end

@implementation PanelTransitionProbe
- (void)enter:(NSTimer *)timer
{
	CGEventRef event;
	CGRect display;

	(void)timer;
	screeninfo();
	fprintf(report, "before-fullscreen %s\n", panelinfo().UTF8String);
	display = CGDisplayBounds(CGMainDisplayID());
	event = CGEventCreateMouseEvent(NULL, kCGEventMouseMoved,
	    CGPointMake(CGRectGetMidX(display), CGRectGetMidY(display)),
	    kCGMouseButtonLeft);
	CGEventPost(kCGHIDEventTap, event);
	CFRelease(event);
	[fixture toggleFullScreen:nil];
}
- (void)reveal:(NSTimer *)timer
{
	CGEventRef event;
	CGRect display;

	(void)timer;
	display = CGDisplayBounds(CGMainDisplayID());
	event = CGEventCreateMouseEvent(NULL, kCGEventMouseMoved,
	    CGPointMake(CGRectGetMidX(display), 0), kCGMouseButtonLeft);
	CGEventPost(kCGHIDEventTap, event);
	CFRelease(event);
}
- (void)sample:(NSTimer *)timer
{
	(void)timer;
	screeninfo();
	fprintf(report, "fullscreen=%d\n",
	    (fixture.styleMask & NSWindowStyleMaskFullScreen) != 0);
	fprintf(report, "sample-panel %s\n", panelinfo().UTF8String);
	for (NSWindow *window in NSApp.windows) {
		NSRect rect = window.frame;
		NSArray *records = CFBridgingRelease(CGWindowListCopyWindowInfo(
		    kCGWindowListOptionIncludingWindow, (CGWindowID)window.windowNumber));
		CGRect bounds = CGRectZero;
		if (records.count)
			CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)
			    records[0][(__bridge NSString *)kCGWindowBounds], &bounds);
		fprintf(report, "window=%ld class=%s visible=%d "
		    "frame=%.0f,%.0f,%.0f,%.0f\n", (long)window.windowNumber,
		    NSStringFromClass(window.class).UTF8String, window.visible,
		    rect.origin.x, rect.origin.y, rect.size.width, rect.size.height);
		fprintf(report, "  serverBounds=%.0f,%.0f,%.0f,%.0f\n",
		    bounds.origin.x, bounds.origin.y, bounds.size.width, bounds.size.height);
	}
	fflush(report);
}
- (void)leave:(NSTimer *)timer
{
	(void)timer;
	if (fixture.styleMask & NSWindowStyleMaskFullScreen)
		[fixture toggleFullScreen:nil];
	awaiting_desktop = 1;
}
- (void)poll:(NSTimer *)timer
{
	NSString *text;

	(void)timer;
	if (!awaiting_desktop || reported_desktop)
		return;
	text = panelinfo();
	if ([text containsString:@"visible=1 onSpace=1 fullscreen=0"]) {
		fprintf(report, "first-desktop-panel %s\n", text.UTF8String);
		reported_desktop = 1;
	}
}
@end

int
main(int argc, char **argv)
{
	@autoreleasepool {
		PanelTransitionProbe *probe;
		CGEventRef event;
		NSDate *end;
		Method registration_method;

		if ((argc != 2 && argc != 3) || !(report = fopen(argv[1], "w")))
			return 2;
		[NSApplication sharedApplication];
		registration_method = class_getInstanceMethod(
		    NSClassFromString(@"NSCGSSpace"),
		    sel_registerName("setMenuBarCompanionWindow:offset:"));
		if (!registration_method || strcmp(method_getTypeEncoding(
		    registration_method), "v28@0:8I16d20"))
			abort();
		register_companion = (void (*)(id, SEL, unsigned, double))
		    method_setImplementation(registration_method, (IMP)registration);
		[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
		[NSApp finishLaunching];
		previous = NSWorkspace.sharedWorkspace.frontmostApplication;
		event = CGEventCreate(NULL);
		cursor = CGEventGetLocation(event);
		CFRelease(event);
		fixture = [[NSWindow alloc] initWithContentRect:
		    NSMakeRect(120, argc == 3 ? 490 : 120, 600, 360)
		    styleMask:NSWindowStyleMaskTitled |
		    NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable |
		    NSWindowStyleMaskResizable backing:NSBackingStoreBuffered defer:NO];
		fixture.releasedWhenClosed = NO;
		fixture.collectionBehavior = NSWindowCollectionBehaviorFullScreenPrimary;
		fixture.title = @"Panel transition probe";
		[fixture makeKeyAndOrderFront:nil];
		[NSApp activateIgnoringOtherApps:YES];
		probe = [PanelTransitionProbe new];
		[NSTimer scheduledTimerWithTimeInterval:3 target:probe
		    selector:@selector(enter:) userInfo:nil repeats:NO];
		[NSTimer scheduledTimerWithTimeInterval:6 target:probe
		    selector:@selector(reveal:) userInfo:nil repeats:NO];
		[NSTimer scheduledTimerWithTimeInterval:8 target:probe
		    selector:@selector(sample:) userInfo:nil repeats:NO];
		[NSTimer scheduledTimerWithTimeInterval:9 target:probe
		    selector:@selector(leave:) userInfo:nil repeats:NO];
		[NSTimer scheduledTimerWithTimeInterval:.02 target:probe
		    selector:@selector(poll:) userInfo:nil repeats:YES];
		end = [NSDate dateWithTimeIntervalSinceNow:12];
		while (end.timeIntervalSinceNow > 0) {
			NSEvent *next = [NSApp nextEventMatchingMask:NSEventMaskAny
			    untilDate:[NSDate dateWithTimeIntervalSinceNow:.02]
			    inMode:NSDefaultRunLoopMode dequeue:YES];
			if (next)
				[NSApp sendEvent:next];
		}
		fprintf(report, "final-panel %s\n", panelinfo().UTF8String);
		fprintf(report, "restored-fixture=%s\n",
		    NSStringFromRect(fixture.frame).UTF8String);
		[fixture close];
		event = CGEventCreateMouseEvent(NULL, kCGEventMouseMoved, cursor,
		    kCGMouseButtonLeft);
		CGEventPost(kCGHIDEventTap, event);
		CFRelease(event);
		[previous activateWithOptions:0];
		fclose(report);
	}
	return 0;
}
