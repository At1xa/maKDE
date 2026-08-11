#import <AppKit/AppKit.h>
#include <stdint.h>
#include <stdio.h>
#include "../src/panel/input-region.h"

static unsigned hits, passed;
@interface InputProbe : NSView
@property BOOL backing;
@end
@implementation InputProbe
- (void)mouseDown:(NSEvent *)event
{
	(void)event;
	if (self.backing)
		passed++;
	else
		hits++;
}
@end

static void
pump(void)
{
	NSDate *end = [NSDate dateWithTimeIntervalSinceNow:0.15];
	NSEvent *event;

	while (end.timeIntervalSinceNow > 0) {
		event = [NSApp nextEventMatchingMask:NSEventMaskAny
		    untilDate:[NSDate dateWithTimeIntervalSinceNow:0.01]
		    inMode:NSDefaultRunLoopMode dequeue:YES];
		if (event)
			[NSApp sendEvent:event];
	}
}

int
main(void)
{
	@autoreleasepool {
		NSWindow *window, *back;
		InputProbe *view;
		NSRunningApplication *front;
		CGEventRef event;
		CGPoint pointer, point;
		double top;
		int i, ok;

		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
		front = NSWorkspace.sharedWorkspace.frontmostApplication;
		event = CGEventCreate(NULL);
		pointer = CGEventGetLocation(event);
		CFRelease(event);
		back = [[NSWindow alloc] initWithContentRect:NSMakeRect(400, 400, 200, 100)
		    styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
		back.releasedWhenClosed = NO;
		view = [[InputProbe alloc] initWithFrame:NSMakeRect(0, 0, 200, 100)];
		view.backing = YES;
		back.contentView = view;
		[back orderFront:nil];
		window = [[NSWindow alloc] initWithContentRect:NSMakeRect(400, 400, 200, 100)
		    styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
		window.releasedWhenClosed = NO;
		window.contentView = [[InputProbe alloc] initWithFrame:NSMakeRect(0, 0, 200, 100)];
		[window makeKeyAndOrderFront:nil];
		[NSApp activateIgnoringOtherApps:YES];
		pump();
		top = NSMaxY(NSScreen.screens.firstObject.frame) - NSMaxY(window.frame);
		ok = !mak4_panel_input_region((uint32_t)window.windowNumber, CGRectMake(0, 0, 200, 50));
		pump();
		for (i = 0; i < 2; i++) {
			point = CGPointMake(450, top + (i ? 75 : 25));
			event = CGEventCreateMouseEvent(NULL, kCGEventLeftMouseDown, point, 0);
			CGEventPost(kCGHIDEventTap, event);
			CFRelease(event);
			event = CGEventCreateMouseEvent(NULL, kCGEventLeftMouseUp, point, 0);
			CGEventPost(kCGHIDEventTap, event);
			CFRelease(event);
			pump();
			ok &= hits == 1;
		}
		ok &= passed == 1;
		[window close];
		[back close];
		event = CGEventCreateMouseEvent(NULL, kCGEventMouseMoved, pointer, 0);
		CGEventPost(kCGHIDEventTap, event);
		CFRelease(event);
		[front activateWithOptions:0];
		printf("%s: only the top-left event region accepts clicks\n", ok ? "PASS" : "FAIL");
		return !ok;
	}
}
