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
pump(void)
{
	NSDate *end = [NSDate dateWithTimeIntervalSinceNow:.15];
	NSEvent *event;

	while (end.timeIntervalSinceNow > 0) {
		event = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:end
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

		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
		[NSApp finishLaunching];
		window = [[NSPanel alloc] initWithContentRect:NSMakeRect(100, 100, 1, 1)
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
			[window setFrameOrigin:NSMakePoint(110, 100)];
			pump();
			CHECK(moves > 0);
			CHECK(mak4_window_events_watch(events, NULL, 0) == 1);
			pump();
			before = moves;
			[window setFrameOrigin:NSMakePoint(120, 100)];
			pump();
			CHECK(moves == before);
			mak4_window_events_stop(events);
			events = mak4_window_events_start(^(uint32_t type, uint32_t id){
				if (type == 0x326 && id == identifier)
					++moves;
			});
			CHECK(events);
			CHECK(mak4_window_events_watch(events, &identifier, 1) == 1);
			[window setFrameOrigin:NSMakePoint(130, 100)];
			pump();
			CHECK(moves > before);
			puts("PASS: own-window movement, withdrawal and restart without native menu windows");
		} @finally {
			mak4_window_events_stop(events);
			[window close];
		}
	}
	return 0;
}
