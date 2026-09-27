#import <AppKit/AppKit.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "../src/panel/window-query.h"

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
                exit(1); \
        } \
} while (0)

int
main(void)
{
	@autoreleasepool {
		NSWindow *a, *b;
		NSArray *list;
		NSDictionary *info;
		NSNumber *first, *second;

		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
		a = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 40, 40)
		    styleMask:NSWindowStyleMaskBorderless
		    backing:NSBackingStoreBuffered defer:NO];
		b = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 40, 40)
		    styleMask:NSWindowStyleMaskBorderless
		    backing:NSBackingStoreBuffered defer:NO];
		a.releasedWhenClosed = b.releasedWhenClosed = NO;
		first = @(a.windowNumber);
		second = @(b.windowNumber);
		list = CFBridgingRelease(mak4_window_descriptions(
		    (__bridge CFArrayRef)@[first]));
		CHECK(list.count == 1);
		info = list.firstObject;
		CHECK([info[(id)kCGWindowNumber] isEqual:first]);
		CHECK([info[(id)kCGWindowOwnerPID] intValue] == getpid());
		CHECK(![info[(id)kCGWindowIsOnscreen] boolValue]);
		list = CFBridgingRelease(mak4_window_descriptions(
		    (__bridge CFArrayRef)@[first, second]));
		CHECK(list.count == 2);
		list = CFBridgingRelease(mak4_window_descriptions(
		    (__bridge CFArrayRef)@[]));
		CHECK(list && list.count == 0);
		CHECK(!mak4_window_descriptions((__bridge CFArrayRef)@[@0]));
		CHECK(!mak4_window_descriptions(
		    (__bridge CFArrayRef)@[@(UINT64_C(1) << 32)]));
		[a close];
		[b close];
	}
	puts("PASS: exact native window IDs, off-screen ownership, "
	    "unrelated-window exclusion and invalid IDs");
	return 0;
}
