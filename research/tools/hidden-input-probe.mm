// Does WindowServer route a click to a window whose alpha is 0, untagged and with the
// hosted tag (bit 61, server-input.hpp, research/tools/windowserver input-on)? A source window placed at its
// panel slot then takes input natively while the panel shows it through its
// hosted context. An opaque catcher window of this process sits under the probe window,
// so the click lands on one of the two whatever the answer. Posts one click (needs
// Accessibility) and puts the cursor back. Usage: hidden-input-probe
#import <AppKit/AppKit.h>
#include <initializer_list>
extern "C" int SLSMainConnectionID(void);
extern "C" int SLSSetWindowTags(int, int, uint64_t *, int);

@interface Counter : NSView
@property int downs;
@end
@implementation Counter
- (BOOL)acceptsFirstMouse:(NSEvent *)event { return YES; }
- (void)mouseDown:(NSEvent *)event { self.downs++; }
@end

static NSWindow *window(NSRect frame, NSInteger level, Counter **counter)
{
	NSWindow *w = [[NSWindow alloc] initWithContentRect:frame styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
	w.releasedWhenClosed = NO;
	w.level = level;
	w.backgroundColor = NSColor.grayColor;
	*counter = [Counter new];
	w.contentView = *counter;
	[w orderFrontRegardless];
	return w;
}

static void pump(double seconds)
{
	NSDate *until = [NSDate dateWithTimeIntervalSinceNow:seconds];
	while ([until timeIntervalSinceNow] > 0) {
		NSEvent *e = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:until inMode:NSDefaultRunLoopMode dequeue:YES];
		if (e)
			[NSApp sendEvent:e];
	}
}

static void click(CGPoint p)
{
	for (CGEventType type : {kCGEventLeftMouseDown, kCGEventLeftMouseUp}) {
		CGEventRef e = CGEventCreateMouseEvent(nullptr, type, p, kCGMouseButtonLeft);
		CGEventPost(kCGHIDEventTap, e);
		CFRelease(e);
		usleep(30000);
	}
}

int main()
{
	@autoreleasepool {
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
		if (!CGPreflightPostEventAccess()) {
			fputs("hidden-input-probe: no permission to post events\n", stderr);
			return 3;
		}
		NSRect screen = NSScreen.mainScreen.frame, r = NSMakeRect(NSMidX(screen) - 60, NSMidY(screen) - 20, 120, 40);
		CGPoint p = CGPointMake(NSMidX(r), NSHeight(screen) - NSMidY(r));
		CGEventRef now = CGEventCreate(nullptr);
		CGPoint cursor = CGEventGetLocation(now);
		CFRelease(now);
		int status = 0;
		struct Case { double alpha; bool tagged; int want; } cases[] = {{1, false, 1}, {0, false, 0}, {0, true, 1}};
		for (Case k : cases) {
			Counter *catcher, *probe;
			NSWindow *c = window(r, NSStatusWindowLevel + 1, &catcher), *w = window(r, NSStatusWindowLevel + 2, &probe);
			w.alphaValue = k.alpha;
			if (k.tagged) {
				uint64_t tags[2] = {1ull << 61, 0};
				SLSSetWindowTags(SLSMainConnectionID(), (int)w.windowNumber, tags, 64);
			}
			pump(0.3);
			__block NSInteger target = 0;
			id monitor = [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskLeftMouseDown handler:^NSEvent *(NSEvent *e) { target = e.windowNumber; return e; }];
			click(p);
			pump(0.4);
			[NSEvent removeMonitor:monitor];
			printf("     event window %ld (probe %ld, catcher %ld)\n", (long)target, (long)w.windowNumber, (long)c.windowNumber);
			printf("%-4s alpha %.0f%s: probe window %d click(s), catcher %d\n", probe.downs == k.want ? "ok" : "FAIL", k.alpha, k.tagged ? " tagged" : "", probe.downs, catcher.downs);
			if (probe.downs + catcher.downs != 1 || probe.downs != k.want)
				status = 1;
			[w close];
			[c close];
		}
		CGEventRef back = CGEventCreateMouseEvent(nullptr, kCGEventMouseMoved, cursor, kCGMouseButtonLeft);
		CGEventPost(kCGHIDEventTap, back);
		CFRelease(back);
		return status;
	}
}
