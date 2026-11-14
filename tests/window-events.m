#import <AppKit/AppKit.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/panel/window-events.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

static void
pump(double seconds, unsigned *counter, unsigned before)
{
	NSDate *end = [NSDate dateWithTimeIntervalSinceNow:seconds];
	NSEvent *event;

	while (end.timeIntervalSinceNow > 0 && (!counter || *counter == before)) {
		event = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:[NSDate dateWithTimeIntervalSinceNow:.01]
		    inMode:NSDefaultRunLoopMode dequeue:YES];
		if (event)
			[NSApp sendEvent:event];
		[NSApp updateWindows];
	}
}

int
main(void)
{
	@autoreleasepool {
		NSPanel *window;
		struct mak4_window_events *events = NULL;
		uint32_t identifier;
		__block unsigned moves = 0;
		unsigned before;
		CGFloat outside = 0;

		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
		[NSApp finishLaunching];
		for (NSScreen *screen in NSScreen.screens)
			if (NSMaxX(screen.frame) > outside)
				outside = NSMaxX(screen.frame);
		outside += 100;
		window = [[NSPanel alloc] initWithContentRect:NSMakeRect(outside, 0, 1, 1)
		    styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
		window.releasedWhenClosed = NO;
		window.ignoresMouseEvents = YES;
		[window orderFrontRegardless];
		identifier = (uint32_t)window.windowNumber;
		@try {
			events = mak4_window_events_start(^(uint32_t type, uint32_t id){
				if (type == 0x326 && id == identifier)
					++moves;
			});
			CHECK(events);
			CHECK(mak4_window_events_watch(events, &identifier, 1) == 1);
			[window setFrameOrigin:NSMakePoint(outside + 10, 0)];
			pump(.5, &moves, 0);
			CHECK(moves > 0);
			CHECK(mak4_window_events_watch(events, NULL, 0) == 1);
			pump(.15, NULL, 0);
			before = moves;
			[window setFrameOrigin:NSMakePoint(outside + 20, 0)];
			pump(.15, NULL, 0);
			CHECK(moves == before);
			mak4_window_events_stop(events);
			events = mak4_window_events_start(^(uint32_t type, uint32_t id){
				if (type == 0x326 && id == identifier)
					++moves;
			});
			CHECK(events);
			CHECK(mak4_window_events_watch(events, &identifier, 1) == 1);
			[window setFrameOrigin:NSMakePoint(outside + 30, 0)];
			pump(.5, &moves, before);
			CHECK(moves > before);
			puts("PASS: own-window movement, withdrawal and restart without native menu windows");
		} @finally {
			mak4_window_events_stop(events);
			[window close];
		}
	}
	return 0;
}
