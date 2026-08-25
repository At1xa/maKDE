/*
 * Records the SkyLight window notifications an own fullscreen round trip
 * produces for the process's own windows, including AppKit's transition
 * window: each notice type, window id and time, and when each window leaves
 * the on-screen list. Usage: window-notice-probe REPORT
 */
#import <AppKit/AppKit.h>
#include <dlfcn.h>
#include <stdio.h>
#include <unistd.h>

#define FIRST 0x300
#define LAST 0x3ff

typedef void (*Notice)(uint32_t, void *, uint32_t, void *);

static FILE *report;
static NSWindow *fixture;
static double started;
static uint32_t connection, watched[64];
static unsigned int nwatched;
static int failed;
static int (*request)(uint32_t, const uint32_t *, uint32_t);
static NSMutableSet *onscreen;

static double
now(void)
{
	return NSDate.timeIntervalSinceReferenceDate - started;
}

static void
notice(uint32_t type, void *bytes, uint32_t size, void *context)
{
	uint32_t wid = 0;

	(void)context;
	if (bytes && size >= sizeof(wid))
		memcpy(&wid, bytes, sizeof(wid));
	fprintf(report, "notice %#x window=%u size=%u time=%.3f\n", type, wid,
	    size, now());
	fflush(report);
}

/* Watches every own window and reports those leaving the screen. */
static void
scan(CFRunLoopObserverRef observer, CFRunLoopActivity activity, void *info)
{
	NSArray *list;
	NSMutableSet *current;
	CGRect bounds;
	uint32_t wid;
	unsigned int i;
	int known;

	(void)observer, (void)activity, (void)info;
	list = CFBridgingRelease(CGWindowListCopyWindowInfo(
	    kCGWindowListOptionAll, kCGNullWindowID));
	current = [NSMutableSet new];
	for (NSDictionary *window in list) {
		if ([window[(id)kCGWindowOwnerPID] intValue] != getpid())
			continue;
		wid = [window[(id)kCGWindowNumber] unsignedIntValue];
		for (known = 0, i = 0; i < nwatched; i++)
			known |= watched[i] == wid;
		if (!known && nwatched < 64) {
			watched[nwatched++] = wid;
			request(connection, watched, nwatched);
			CGRectMakeWithDictionaryRepresentation((__bridge
			    CFDictionaryRef)window[(id)kCGWindowBounds], &bounds);
			fprintf(report, "watch window=%u layer=%d %gx%g "
			    "time=%.3f\n", wid,
			    [window[(id)kCGWindowLayer] intValue],
			    bounds.size.width, bounds.size.height, now());
		}
		if ([window[(id)kCGWindowIsOnscreen] boolValue])
			[current addObject:@(wid)];
	}
	for (NSNumber *gone in onscreen)
		if (![current containsObject:gone])
			fprintf(report, "offscreen window=%u time=%.3f\n",
			    gone.unsignedIntValue, now());
	onscreen = current;
	fflush(report);
}

static void
finish(int failure)
{
	failed = failure;
	fprintf(report, "finished time=%.3f failure=%d\n", now(), failure);
	[NSApp stop:nil];
	[NSApp postEvent:[NSEvent otherEventWithType:
	    NSEventTypeApplicationDefined location:NSZeroPoint modifierFlags:0
	    timestamp:0 windowNumber:0 context:nil subtype:0 data1:0 data2:0]
	    atStart:NO];
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		int (*add)(uint32_t, Notice, uint32_t, void *);
		int (*removenotice)(uint32_t, Notice, uint32_t, void *);
		uint32_t (*mainconnection)(void);
		CFRunLoopObserverRef observer;
		uint32_t type;

		if (argc != 2 || !(report = fopen(argv[1], "w")))
			return 2;
		started = NSDate.timeIntervalSinceReferenceDate;
		[NSApplication sharedApplication];
		add = dlsym(RTLD_DEFAULT, "SLSRegisterConnectionNotifyProc");
		removenotice = dlsym(RTLD_DEFAULT,
		    "SLSRemoveConnectionNotifyProc");
		request = dlsym(RTLD_DEFAULT,
		    "SLSRequestNotificationsForWindows");
		mainconnection = dlsym(RTLD_DEFAULT, "SLSMainConnectionID");
		if (!add || !removenotice || !request || !mainconnection)
			return 2;
		connection = mainconnection();
		for (type = FIRST; type <= LAST; type++)
			add(connection, notice, type, NULL);
		[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
		[NSApp finishLaunching];
		fixture = [[NSWindow alloc] initWithContentRect:NSMakeRect(120,
		    300, 400, 240) styleMask:NSWindowStyleMaskTitled |
		    NSWindowStyleMaskResizable backing:NSBackingStoreBuffered
		    defer:NO];
		fixture.releasedWhenClosed = NO;
		fixture.collectionBehavior =
		    NSWindowCollectionBehaviorFullScreenPrimary;
		[NSNotificationCenter.defaultCenter addObserverForName:
		    NSWindowDidEnterFullScreenNotification object:fixture
		    queue:nil usingBlock:^(NSNotification *note) {
			(void)note;
			fprintf(report, "entered time=%.3f\n", now());
			dispatch_after(dispatch_time(DISPATCH_TIME_NOW,
			    NSEC_PER_SEC), dispatch_get_main_queue(), ^{
				fprintf(report, "leave time=%.3f\n", now());
				[fixture toggleFullScreen:nil];
			});
		}];
		[NSNotificationCenter.defaultCenter addObserverForName:
		    NSWindowDidExitFullScreenNotification object:fixture
		    queue:nil usingBlock:^(NSNotification *note) {
			(void)note;
			fprintf(report, "exited time=%.3f\n", now());
			dispatch_after(dispatch_time(DISPATCH_TIME_NOW,
			    NSEC_PER_SEC), dispatch_get_main_queue(), ^{
				finish(0);
			});
		}];
		observer = CFRunLoopObserverCreate(NULL,
		    kCFRunLoopBeforeWaiting, true, 0, scan, NULL);
		CFRunLoopAddObserver(CFRunLoopGetMain(), observer,
		    kCFRunLoopCommonModes);
		[fixture makeKeyAndOrderFront:nil];
		[NSApp activateIgnoringOtherApps:YES];
		dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC / 2),
		    dispatch_get_main_queue(), ^{
			fprintf(report, "enter time=%.3f\n", now());
			[fixture toggleFullScreen:nil];
		});
		dispatch_after(dispatch_time(DISPATCH_TIME_NOW,
		    10 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
			finish(1);
		});
		[NSApp run];
		CFRunLoopObserverInvalidate(observer);
		CFRelease(observer);
		request(connection, NULL, 0);
		for (type = FIRST; type <= LAST; type++)
			removenotice(connection, notice, type, NULL);
		[fixture close];
		fclose(report);
	}
	return failed;
}
