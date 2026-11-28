#define TEST_APPKIT
#include "helpers.h"
#include <stdint.h>
#include "../src/panel/window-events.h"

int main(void) {
	@autoreleasepool {
		NSPanel *window;
		struct mak4_window_events *events = NULL;
		uint32_t identifier;
		__block unsigned moves = 0;
		unsigned before;
		CGFloat outside = 0;

		test_app_init(1);
		for (NSScreen *screen in NSScreen.screens)
			if (NSMaxX(screen.frame) > outside) outside = NSMaxX(screen.frame);
		outside += 100;
		window = [[NSPanel alloc] initWithContentRect:NSMakeRect(outside, 0, 1, 1)
		    styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
		window.releasedWhenClosed = NO; window.ignoresMouseEvents = YES;
		[window orderFrontRegardless];
		identifier = (uint32_t)window.windowNumber;
		@try {
			void (^cb)(uint32_t, uint32_t) = ^(uint32_t type, uint32_t id) { if (type == 0x326 && id == identifier) ++moves; };
			events = mak4_window_events_start(cb);
			CHECK(events && mak4_window_events_watch(events, &identifier, 1) == 1);
			[window setFrameOrigin:NSMakePoint(outside + 10, 0)];
			test_pump_app_until(^BOOL { return moves > 0; }, .5);
			CHECK(moves > 0 && mak4_window_events_watch(events, NULL, 0) == 1);
			test_pump_app_for(.15);
			before = moves;
			[window setFrameOrigin:NSMakePoint(outside + 20, 0)];
			test_pump_app_for(.15);
			CHECK(moves == before);
			mak4_window_events_stop(events);
			events = mak4_window_events_start(cb);
			CHECK(events && mak4_window_events_watch(events, &identifier, 1) == 1);
			[window setFrameOrigin:NSMakePoint(outside + 30, 0)];
			test_pump_app_until(^BOOL { return moves > before; }, .5);
			CHECK(moves > before);
			puts("PASS: own-window movement, withdrawal and restart without native menu windows");
		} @finally {
			mak4_window_events_stop(events);
			[window close];
		}
	}
	return 0;
}
