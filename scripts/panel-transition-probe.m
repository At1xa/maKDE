#import <AppKit/AppKit.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <stdio.h>

static NSWindow *fixture;
static NSRunningApplication *previous;
static CGPoint cursor;
static FILE *report;
static double started;
static double expected_height;
static int32_t original_height;
static int stage, docked, failed;
static id delegate;
static uint32_t connection, watched;
static int (*request_windows)(uint32_t, const uint32_t *, uint32_t);
static int (*read_height)(uint32_t, int32_t *);
static int (*remove_notice)(uint32_t,
    void (*)(uint32_t, void *, uint32_t, void *), uint32_t, void *);

static void advance(CFRunLoopObserverRef, CFRunLoopActivity, void *);

static double
panelheight(void)
{
	CFMessagePortRef host;
	CFDataRef reply = NULL;
	NSString *status = nil;
	NSRange field;
	double height = 0;

	host = CFMessagePortCreateRemote(NULL, CFSTR("org.mak4.panel.host"));
	if (!host)
		return 0;
	if (CFMessagePortSendRequest(host, 1, NULL, .2, .2,
	    kCFRunLoopDefaultMode, &reply) == kCFMessagePortSuccess && reply)
		status = [[NSString alloc] initWithData:(__bridge NSData *)reply
		    encoding:NSUTF8StringEncoding];
	if (reply)
		CFRelease(reply);
	CFRelease(host);
	if (!status)
		return 0;
	field = [status rangeOfString:@"panelHeight="];
	if (field.location != NSNotFound)
		height = [[status substringFromIndex:NSMaxRange(field)] doubleValue];
	return height;
}

static void
notice(uint32_t type, void *bytes, uint32_t size, void *context)
{
	(void)type;
	(void)bytes;
	(void)size;
	(void)context;
	dispatch_async(dispatch_get_main_queue(), ^{ advance(NULL, 0, NULL); });
}

static int
admitted(void *symbol)
{
	static const unsigned char uuid[16] = {
		0x99, 0x5b, 0xcb, 0xdd, 0x56, 0x56, 0x3d, 0x16,
		0xbf, 0xa1, 0x0a, 0xb3, 0x57, 0xc2, 0xa1, 0x3e
	};
	Dl_info info;
	const struct mach_header_64 *header;
	const struct load_command *command;
	const char *cursor, *end;
	uint32_t i;

	if (!symbol || !dladdr(symbol, &info))
		return 0;
	header = info.dli_fbase;
	if (header->magic != MH_MAGIC_64)
		return 0;
	cursor = (const char *)(header + 1);
	end = cursor + header->sizeofcmds;
	for (i = 0; i < header->ncmds && cursor + sizeof(*command) <= end; i++) {
		command = (const struct load_command *)cursor;
		if (command->cmdsize < sizeof(*command) ||
		    command->cmdsize > (size_t)(end - cursor))
			return 0;
		if (command->cmd == LC_UUID &&
		    command->cmdsize >= sizeof(struct uuid_command))
			return !memcmp(((const struct uuid_command *)command)->uuid,
			    uuid, sizeof(uuid));
		cursor += command->cmdsize;
	}
	return 0;
}

static void
move(CGPoint point)
{
	CGEventRef event;

	event = CGEventCreateMouseEvent(NULL, kCGEventMouseMoved, point,
	    kCGMouseButtonLeft);
	CGEventPost(kCGHIDEventTap, event);
	CFRelease(event);
}

static void
finish(int failure)
{
	failed = failure;
	fprintf(report, "finished time=%.3f failure=%d\n",
	    NSDate.timeIntervalSinceReferenceDate - started, failure);
	[NSApp stop:nil];
	[NSApp postEvent:[NSEvent otherEventWithType:NSEventTypeApplicationDefined
	    location:NSZeroPoint modifierFlags:0 timestamp:0 windowNumber:0
	    context:nil subtype:0 data1:0 data2:0] atStart:NO];
}

@interface ProbeDelegate : NSObject<NSWindowDelegate>
@end
@implementation ProbeDelegate
- (void)windowDidFailToEnterFullScreen:(NSWindow *)window
{
	(void)window;
	fputs("AppKit rejected fullscreen entry\n", report);
	finish(1);
}
@end

static void
closebutton(void)
{
	NSButton *button = [fixture standardWindowButton:NSWindowCloseButton];

	fprintf(report, "close-button action=%s time=%.3f\n",
	    NSStringFromSelector(button.action).UTF8String,
	    NSDate.timeIntervalSinceReferenceDate - started);
	if (!button || !button.enabled) {
		finish(1);
		return;
	}
	[button performClick:nil];
}

static void
advance(CFRunLoopObserverRef observer, CFRunLoopActivity activity, void *context)
{
	CGRect display, bounds;
	NSArray *records;
	double height;
	int32_t native_height;

	(void)observer;
	(void)activity;
	(void)context;
	if (!stage && NSApp.active && fixture.keyWindow) {
		stage = 1;
		[NSApp updateWindows];
		[fixture displayIfNeeded];
		if (read_height(CGMainDisplayID(), &native_height) ||
		    native_height <= 0) {
			finish(1);
			return;
		}
		expected_height = panelheight();
		if (expected_height <= 0) {
			fputs("Installed panel height unavailable\n", report);
			finish(1);
			return;
		}
		expected_height = MAX(expected_height, native_height);
		original_height = native_height;
		fprintf(report, "enter time=%.3f expected=%.0f native=%d\n",
		    NSDate.timeIntervalSinceReferenceDate - started, expected_height,
		    native_height);
		display = CGDisplayBounds(CGMainDisplayID());
		move(CGPointMake(CGRectGetMidX(display), CGRectGetMidY(display)));
		[fixture toggleFullScreen:nil];
	} else if (stage == 2) {
		for (NSWindow *window in NSApp.windows) {
			if (![NSStringFromClass(window.class)
			    isEqualToString:@"NSToolbarFullScreenWindow"])
				continue;
			if (watched != (uint32_t)window.windowNumber) {
				watched = (uint32_t)window.windowNumber;
				if (request_windows(connection, &watched, 1)) {
					finish(1);
					return;
				}
			}
			records = CFBridgingRelease(CGWindowListCopyWindowInfo(
			    kCGWindowListOptionIncludingWindow, (CGWindowID)window.windowNumber));
			if (!records.count || !CGRectMakeWithDictionaryRepresentation(
			    (__bridge CFDictionaryRef)records[0][(__bridge NSString *)
			    kCGWindowBounds], &bounds))
				continue;
			height = expected_height;
			if (bounds.origin.y != height)
				continue;
			fprintf(report, "revealed y=%.0f height=%.0f time=%.3f\n",
			    bounds.origin.y, bounds.size.height,
			    NSDate.timeIntervalSinceReferenceDate - started);
			stage = 3;
			if (docked)
				[fixture toggleFullScreen:nil];
			else
				closebutton();
			break;
		}
	}
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		CGEventRef event;
		CFRunLoopObserverRef observer;
		CFRunLoopObserverContext context = {0};
		CFRunLoopTimerRef deadline;
		int (*add)(uint32_t,
		    void (*)(uint32_t, void *, uint32_t, void *), uint32_t, void *);
		uint32_t (*main_connection)(void);

		if ((argc != 2 && argc != 3) || !(report = fopen(argv[1], "w")))
			return 2;
		docked = argc == 3 && !strcmp(argv[2], "docked");
		started = NSDate.timeIntervalSinceReferenceDate;
		[NSApplication sharedApplication];
		add = dlsym(RTLD_DEFAULT, "SLSRegisterConnectionNotifyProc");
		remove_notice = dlsym(RTLD_DEFAULT, "SLSRemoveConnectionNotifyProc");
		request_windows = dlsym(RTLD_DEFAULT, "SLSRequestNotificationsForWindows");
		main_connection = dlsym(RTLD_DEFAULT, "SLSMainConnectionID");
		read_height = dlsym(RTLD_DEFAULT, "SLSGetDisplayMenubarHeight");
		if (!admitted((void *)add) || !admitted((void *)remove_notice) ||
		    !admitted((void *)request_windows) ||
		    !admitted((void *)main_connection) || !admitted((void *)read_height))
			return 2;
		connection = main_connection();
		if (add(connection, notice, 0x326, NULL) ||
		    add(connection, notice, 0x32b, NULL))
			return 2;
		[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
		[NSApp finishLaunching];
		previous = NSWorkspace.sharedWorkspace.frontmostApplication;
		event = CGEventCreate(NULL);
		cursor = CGEventGetLocation(event);
		CFRelease(event);
		fixture = [[NSWindow alloc] initWithContentRect:
		    NSMakeRect(120, docked ? 490 : 120, 600, 360)
		    styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
		    NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable
		    backing:NSBackingStoreBuffered defer:NO];
		fixture.releasedWhenClosed = NO;
		delegate = [ProbeDelegate new];
		fixture.delegate = delegate;
		fixture.collectionBehavior = NSWindowCollectionBehaviorFullScreenPrimary;
		fixture.title = @"Panel transition probe";
		fixture.toolbar = [[NSToolbar alloc]
		    initWithIdentifier:@"mak4.transition.test"];
		[NSNotificationCenter.defaultCenter addObserverForName:
		    NSWindowDidEnterFullScreenNotification object:fixture queue:nil
		    usingBlock:^(NSNotification *note) {
			CGRect display = CGDisplayBounds(CGMainDisplayID());
			(void)note;
			stage = 2;
			fprintf(report, "entered time=%.3f\n",
			    NSDate.timeIntervalSinceReferenceDate - started);
			move(CGPointMake(CGRectGetMidX(display), display.origin.y));
		}];
		[NSNotificationCenter.defaultCenter addObserverForName:
		    NSWindowDidExitFullScreenNotification object:fixture queue:nil
		    usingBlock:^(NSNotification *note) {
			int32_t height = 0;

			(void)note;
			fprintf(report, "exited time=%.3f\n",
			    NSDate.timeIntervalSinceReferenceDate - started);
			if (read_height(CGMainDisplayID(), &height) ||
			    height != original_height) {
				fputs("Published native height changed\n", report);
				finish(1);
				return;
			}
			if (docked)
				closebutton();
			finish(0);
		}];
		[NSNotificationCenter.defaultCenter addObserverForName:
		    NSWindowWillCloseNotification object:fixture queue:nil
		    usingBlock:^(NSNotification *note) {
			(void)note;
			fprintf(report, "closed time=%.3f\n",
			    NSDate.timeIntervalSinceReferenceDate - started);
		}];
		observer = CFRunLoopObserverCreate(NULL, kCFRunLoopBeforeWaiting,
		    true, 0, advance, &context);
		CFRunLoopAddObserver(CFRunLoopGetMain(), observer, kCFRunLoopCommonModes);
		/* Failure deadline only; successful transitions end on their event. */
		deadline = CFRunLoopTimerCreateWithHandler(NULL,
		    CFAbsoluteTimeGetCurrent() + 5, 0, 0, 0,
		    ^(CFRunLoopTimerRef timer) { (void)timer; finish(1); });
		CFRunLoopAddTimer(CFRunLoopGetMain(), deadline, kCFRunLoopCommonModes);
		[fixture makeKeyAndOrderFront:nil];
		[NSApp activateIgnoringOtherApps:YES];
		[NSApp run];
		CFRunLoopObserverInvalidate(observer);
		CFRelease(observer);
		CFRunLoopTimerInvalidate(deadline);
		CFRelease(deadline);
		request_windows(connection, NULL, 0);
		remove_notice(connection, notice, 0x326, NULL);
		remove_notice(connection, notice, 0x32b, NULL);
		[fixture close];
		move(cursor);
		[previous activateWithOptions:0];
		fclose(report);
	}
	return failed;
}
