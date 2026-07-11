// A hosted source's event shape: a tagged, undrawn window (research/tools/windowserver input-on) with
// SLSSetWindowEventShape over its right half takes clicks there and passes clicks on its
// left half to the window below, as a menu source does for its leading padding. An opaque
// catcher window of this process sits underneath. Posts two clicks (needs Accessibility)
// and puts the cursor back. Usage: hidden-shape-input-probe
#import <AppKit/AppKit.h>
#include <initializer_list>
extern "C" int SLSMainConnectionID(void);
extern "C" int SLSSetWindowTags(int, int, uint64_t *, int);
extern "C" int SLSSetWindowEventShape(int, int, void *);
extern "C" int CGSNewRegionWithRect(const CGRect *, void **);
extern "C" int CGSReleaseRegion(void *);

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
			fputs("hidden-shape-input-probe: no permission to post events\n", stderr);
			return 3;
		}
		NSRect screen = NSScreen.mainScreen.frame, r = NSMakeRect(NSMidX(screen) - 60, NSMidY(screen) - 20, 120, 40);
		CGEventRef now = CGEventCreate(nullptr);
		CGPoint cursor = CGEventGetLocation(now);
		CFRelease(now);
		Counter *catcher, *probe;
		NSWindow *c = window(r, NSStatusWindowLevel + 1, &catcher), *w = window(r, NSStatusWindowLevel + 2, &probe);
		uint64_t tags[2] = {1ull << 61, 0};
		SLSSetWindowTags(SLSMainConnectionID(), (int)w.windowNumber, tags, 64);
		CGRect half = CGRectMake(60, 0, 60, 40); // window-local
		void *region = nullptr;
		CGSNewRegionWithRect(&half, &region);
		int error = SLSSetWindowEventShape(SLSMainConnectionID(), (int)w.windowNumber, region);
		CGSReleaseRegion(region);
		pump(0.3);
		int status = 0;
		struct Case { const char *name; double x; bool source; } cases[] = {{"left half (outside shape)", 20, false}, {"right half (inside shape)", 100, true}};
		for (Case k : cases) {
			probe.downs = catcher.downs = 0;
			click(CGPointMake(NSMinX(r) + k.x, NSHeight(screen) - NSMidY(r)));
			pump(0.4);
			bool ok = (probe.downs == 1) == k.source && probe.downs + catcher.downs == 1;
			printf("%-4s %s: source %d, below %d\n", ok ? "ok" : "FAIL", k.name, probe.downs, catcher.downs);
			status |= !ok;
		}
		printf("     event shape error %d\n", error);
		[w close];
		[c close];
		CGEventRef back = CGEventCreateMouseEvent(nullptr, kCGEventMouseMoved, cursor, kCGMouseButtonLeft);
		CGEventPost(kCGHIDEventTap, back);
		CFRelease(back);
		return status;
	}
}
