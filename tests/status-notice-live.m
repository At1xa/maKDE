#import <AppKit/AppKit.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/panel/status-notice.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); } } while (0)

static void
drain(void)
{
	NSDate *end = [NSDate dateWithTimeIntervalSinceNow:0.25];

	while (end.timeIntervalSinceNow > 0)
		[NSRunLoop.currentRunLoop runMode:NSDefaultRunLoopMode
		    beforeDate:end];
}

int
main(void)
{
	@autoreleasepool {
		struct mak4_status_notice *notice;
		NSStatusItem *item;
		NSWindow *window;
		__block unsigned calls = 0;
		unsigned before, ordinary, added, removed;

		CHECK(getenv("MAK4_PANEL_CHANNEL"));
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
		notice = mak4_status_notice_start(^{ ++calls; });
		CHECK(notice);
		drain();
		before = calls;
		window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 20, 20)
		    styleMask:NSWindowStyleMaskBorderless
		    backing:NSBackingStoreBuffered defer:NO];
		window.releasedWhenClosed = NO;
		[window close];
		drain();
		ordinary = calls - before;
		@autoreleasepool {
			item = [NSStatusBar.systemStatusBar statusItemWithLength:22];
			item.button.title = @"N";
			drain();
			added = calls - before - ordinary;
			[NSStatusBar.systemStatusBar removeStatusItem:item];
			item = nil;
		}
		drain();
		removed = calls - before - ordinary - added;
		mak4_status_notice_stop(notice);
		printf("ordinary=%u added=%u removed=%u\n", ordinary, added,
		    removed);
		CHECK(!ordinary && added && removed);
		puts("PASS: native status registration and removal notices");
	}
	return 0;
}
