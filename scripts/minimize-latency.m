#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static NSWindow *window;
static NSRunningApplication *front;
static double started, due;
static unsigned cycle, phase;
static int failed;
static const char *gatepath;
static int readywritten;

static int
onscreen(void)
{
	NSArray *rows = CFBridgingRelease(CGWindowListCopyWindowInfo(
	    kCGWindowListOptionIncludingWindow, (CGWindowID)window.windowNumber));

	return [rows.firstObject[(id)kCGWindowIsOnscreen] boolValue];
}

@interface MinimizeLatency : NSObject
- (void)tick:(NSTimer *)timer;
@end

@implementation MinimizeLatency
- (void)tick:(NSTimer *)timer
{
	double now = CACurrentMediaTime();

	if (now < due)
		return;
	if (!cycle && gatepath && access(gatepath, F_OK)) {
		if (!readywritten) {
			char ready[4096];
			FILE *file;
			snprintf(ready, sizeof(ready), "%s.ready", gatepath);
			if ((file = fopen(ready, "w")))
				fclose(file);
			readywritten = 1;
		}
		if (now < due + 5)
			return;
		fputs("FAIL: fixture gate timeout\n", stdout);
		failed = 1;
		cycle = 6;
	}
	if (phase == 0 && cycle < 6) {
		cycle++;
		started = now;
		[window miniaturize:nil];
		printf("cycle=%u call_ms=%.2f miniaturized=%d\n", cycle,
		    (CACurrentMediaTime() - started) * 1000, window.miniaturized);
		phase = 1;
	} else if (phase == 1 && window.miniaturized && !onscreen()) {
		printf("cycle=%u hidden_ms=%.2f\n", cycle, (now - started) * 1000);
		phase = 2;
		due = now + 0.2;
	} else if (phase == 2) {
		started = now;
		[window deminiaturize:nil];
		phase = 3;
	} else if (phase == 3 && !window.miniaturized && onscreen()) {
		printf("cycle=%u restored_ms=%.2f\n", cycle, (now - started) * 1000);
		phase = 0;
		due = now + 0.2;
	} else if ((phase == 1 || phase == 3) && now - started > 5) {
		printf("FAIL: phase=%u miniaturized=%d onscreen=%d\n", phase,
		    window.miniaturized, onscreen());
		failed = 1;
		cycle = 6;
		phase = 0;
	}
	fflush(stdout);
	if (phase == 0 && cycle == 6) {
		[timer invalidate];
		[window deminiaturize:nil];
		[window close];
		[front activateWithOptions:0];
		[NSApp stop:nil];
		[NSApp postEvent:[NSEvent otherEventWithType:NSEventTypeApplicationDefined
		    location:NSZeroPoint modifierFlags:0 timestamp:0 windowNumber:0
		    context:nil subtype:0 data1:0 data2:0] atStart:NO];
	}
}
@end

int
main(int argc, char **argv)
{
	@autoreleasepool {
		MinimizeLatency *fixture;

		if (argc > 1 && !freopen(argv[1], "w", stdout))
			return 2;
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
		[NSApp finishLaunching];
		front = NSWorkspace.sharedWorkspace.frontmostApplication;
		if (argc > 2)
			front = [NSRunningApplication runningApplicationWithProcessIdentifier:atoi(argv[2])];
		window = [[NSWindow alloc] initWithContentRect:NSMakeRect(160, 180, 360, 180)
		    styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskMiniaturizable
		    backing:NSBackingStoreBuffered defer:NO];
		window.releasedWhenClosed = NO;
		window.title = @"Minimize latency fixture";
		[window makeKeyAndOrderFront:nil];
		[NSApp activate];
		if (argc > 3) {
			gatepath = argv[3];
		}
		fixture = [MinimizeLatency new];
		due = CACurrentMediaTime() + 1;
		[NSTimer scheduledTimerWithTimeInterval:0.005 target:fixture
		    selector:@selector(tick:) userInfo:nil repeats:YES];
		[NSApp run];
	}
	return failed;
}
